/*
 * ARMISTICE MOTION -- Implementation
 * Widget-state motion: hover/press glides, reduced-motion query,
 * smooth wheel scroll. See header for the doctrine.
 */

#ifdef _WIN32
#define NOMINMAX
#endif

#include "armistice/armistice_motion.h"
#include <QWidget>
#include <QVariantAnimation>
#include <QEasingCurve>
#include <QAbstractScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QApplication>
#include <QAbstractNativeEventFilter>
#include <QPointer>
#include <QThread>
#include "armistice/armistice_theme.h"
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#endif

namespace Armistice {

static bool readReducedMotion() {
    /* Dedicated positive-only test seam. Production callers still follow the
       live OS preference; the isolated accessibility target can force the
       snap path without mutating the user's Windows setting. */
    if (qEnvironmentVariableIntValue("ARMISTICE_TEST_REDUCED_MOTION") == 1)
        return true;
#ifdef _WIN32
    BOOL animEnabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animEnabled, 0))
        return !animEnabled;
    return false;
#else
    return false;
#endif
}

static bool readHighContrast() {
    /* Dedicated deterministic seam for the isolated accessibility target.
       It only forces the safe system-palette branch; it never disables an
       OS-requested High Contrast mode. */
    if (qEnvironmentVariableIntValue("ARMISTICE_TEST_HIGH_CONTRAST") == 1)
        return true;
#ifdef _WIN32
    HIGHCONTRASTW highContrast{};
    highContrast.cbSize = sizeof(highContrast);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(highContrast),
                              &highContrast, 0)) {
        return (highContrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
#endif
    return false;
}

// Register the OFL faces before constructing launcher or studio labels.
namespace {
struct Preferences {
    bool reduced = readReducedMotion();
    bool highContrast = readHighContrast();
};
Preferences preferences();
}

bool prefersReducedMotion() { return preferences().reduced; }
bool prefersHighContrast() { return preferences().highContrast; }

bool widgetAnimationAllowed(const QWidget* owner) {
    return owner && owner->isVisible() && !owner->window()->isMinimized()
        && !prefersReducedMotion();
}

namespace {

class WidgetAnimationObserver final : public QObject {
public:
    WidgetAnimationObserver(QWidget* owner, std::function<void()> refresh)
        : QObject(owner), m_owner(owner), m_refresh(std::move(refresh)) {}

    bool belongsTo(QObject* watched) const {
        auto* widget = qobject_cast<QWidget*>(watched);
        return m_owner && widget
            && (widget == m_owner || widget->isAncestorOf(m_owner));
    }

    void refresh() {
        if (!m_owner) return;
        if (m_refreshing) {
            queueRefresh();
            return;
        }
        m_refreshing = true;
        QPointer<WidgetAnimationObserver> guard(this);
        const auto callback = m_refresh; // safe even if callback destroys owner
        callback();
        if (guard) m_refreshing = false;
    }

    void queueRefresh() {
        if (m_queued) return;
        m_queued = true;
        QTimer::singleShot(0, this, [this]() {
            m_queued = false;
            refresh();
        });
    }

private:
    QPointer<QWidget> m_owner;
    std::function<void()> m_refresh;
    bool m_refreshing = false;
    bool m_queued = false;
};

// One lightweight app/native filter for all observers. Ordinary paint, pointer,
// and timer events return before iterating; dormant widgets create no wakeups.
class AnimationStateHub final : public QObject, public QAbstractNativeEventFilter {
public:
    explicit AnimationStateHub(QApplication* app) : QObject(app) {
        app->installEventFilter(this);
        if (QApplication::platformName() == QStringLiteral("windows")) {
            app->installNativeEventFilter(this);
            m_nativeInstalled = true;
        }
    }

    ~AnimationStateHub() override {
        if (auto* app = QCoreApplication::instance()) {
            app->removeEventFilter(this);
            if (m_nativeInstalled) app->removeNativeEventFilter(this);
        }
    }

    void add(WidgetAnimationObserver* observer) {
        prune();
        m_observers.append(observer);
    }

    Preferences cached;
    bool eventFilter(QObject* watched, QEvent* event) override {
        bool global = false;
        switch (event->type()) {
        case QEvent::ThemeChange:
        case QEvent::ApplicationPaletteChange:
            if (watched == QCoreApplication::instance()) cached = Preferences{};
            [[fallthrough]];
        case QEvent::ApplicationStateChange:
            global = true;
            break;
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::ShowToParent:
        case QEvent::HideToParent:
        case QEvent::ParentChange:
        case QEvent::WindowStateChange:
        case QEvent::StyleChange:
            global = watched == QCoreApplication::instance();
            break;
        default:
            return false;
        }
        // Callbacks can destroy other widgets or register new observers.
        QPointer<QObject> watchedGuard(watched);
        const auto snapshot = m_observers;
        for (const auto& observer : snapshot) {
            if (observer && (global || observer->belongsTo(watched)))
                observer->refresh();
            // Do not inspect or deliver an event to a receiver a callback deleted.
            if (!watchedGuard) return true;
        }
        prune();
        return false;
    }

    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
#ifdef _WIN32
        const auto* msg = static_cast<const MSG*>(message);
        if (msg && msg->message == WM_SETTINGCHANGE) {
            cached = Preferences{};
            const auto snapshot = m_observers;
            for (const auto& observer : snapshot)
                if (observer) observer->queueRefresh();
            prune();
        }
#else
        Q_UNUSED(message);
#endif
        return false;
    }

private:
    void prune() {
        m_observers.removeIf([](const auto& observer) { return observer.isNull(); });
    }
    QList<QPointer<WidgetAnimationObserver>> m_observers;
    bool m_nativeInstalled = false;
};

AnimationStateHub* animationHub(QApplication* app) {
    static QPointer<AnimationStateHub> hub;
    if (!hub) hub = new AnimationStateHub(app);
    return hub;
}

Preferences preferences() {
    auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (!app || QThread::currentThread() != app->thread() || QCoreApplication::closingDown())
        return Preferences{};
    return animationHub(app)->cached;
}

} // namespace

std::unique_ptr<QObject> observeWidgetAnimationState(
    QWidget* owner, std::function<void()> refresh) {
    auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
    if (!owner || !app || !refresh) return {};
    auto* hub = animationHub(app);
    auto observer = std::make_unique<WidgetAnimationObserver>(owner, std::move(refresh));
    hub->add(observer.get());
    return observer;
}

QColor lerpColor(const QColor& a, const QColor& b, qreal t) {
    t = qBound<qreal>(0.0, t, 1.0);
    return QColor(
        int(a.red()   + (b.red()   - a.red())   * t),
        int(a.green() + (b.green() - a.green()) * t),
        int(a.blue()  + (b.blue()  - a.blue())  * t),
        int(a.alpha() + (b.alpha() - a.alpha()) * t));
}

// ── HoverProgress ────────────────────────────────────────────────────────

HoverProgress::HoverProgress(QWidget* owner, int durationMs)
    : QObject(owner), m_owner(owner), m_duration(durationMs) {}

void HoverProgress::setDuration(int durationMs) {
    m_duration = qMax(0, durationMs);
    if (m_duration == 0) {
        if (m_hoverAnim) m_hoverAnim->stop();
        if (m_pressAnim) m_pressAnim->stop();
    }
}

void HoverProgress::setHovered(bool on) {
    glideTo(m_hoverAnim, m_hover, on ? 1.0 : 0.0, m_duration);
}

void HoverProgress::setPressed(bool on) {
    glideTo(m_pressAnim, m_press, on ? 1.0 : 0.0, m_duration / 2);
}

void HoverProgress::glideTo(QVariantAnimation*& anim, qreal& field,
                            qreal target, int durationMs) {
    if (prefersReducedMotion() || durationMs <= 0) {
        if (anim) anim->stop();
        field = target;
        if (m_owner) m_owner->update();
        return;
    }
    if (!anim) {
        /* One persistent animation per axis, parented here -- retarget
           by stop + restart-from-current, never reallocate per event. */
        anim = new QVariantAnimation(this);
        anim->setEasingCurve(QEasingCurve::OutQuad);
        QObject::connect(anim, &QVariantAnimation::valueChanged, this,
                         [this, &field](const QVariant& v) {
                             field = v.toReal();
                             if (m_owner) m_owner->update();
                         });
    }
    anim->stop();
    anim->setStartValue(field);
    anim->setEndValue(target);
    anim->setDuration(durationMs);
    anim->start();
}

// ── Smooth wheel scroll ──────────────────────────────────────────────────

namespace {

class SmoothScroller : public QObject {
public:
    explicit SmoothScroller(QAbstractScrollArea* area)
        : QObject(area), m_area(area)
    {
        m_anim = new QVariantAnimation(this);
        m_anim->setDuration(150);
        m_anim->setEasingCurve(QEasingCurve::OutCubic);
        QObject::connect(m_anim, &QVariantAnimation::valueChanged, this,
                         [this](const QVariant& v) {
                             m_area->verticalScrollBar()->setValue(v.toInt());
                         });
        m_area->viewport()->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject*, QEvent* ev) override {
        if (ev->type() != QEvent::Wheel) return false;
        auto* we = static_cast<QWheelEvent*>(ev);
        /* Yield to native handling for everything that isn't a plain
           vertical notch-wheel scroll: touchpad pixel deltas already
           glide, modifier-wheel is a zoom idiom in several apps, and
           horizontal-dominant deltas belong to the horizontal bar. */
        if (!we->pixelDelta().isNull()) return false;
        if (we->modifiers() != Qt::NoModifier) return false;
        if (qAbs(we->angleDelta().y()) <= qAbs(we->angleDelta().x())) return false;
        if (prefersReducedMotion()) return false;

        auto* bar = m_area->verticalScrollBar();
        if (bar->maximum() <= bar->minimum()) return false;

        const qreal notches = we->angleDelta().y() / 120.0;
        const int delta =
            int(notches * QApplication::wheelScrollLines() * bar->singleStep());

        /* Accumulate onto the in-flight target so rapid ticks build
           one continuous glide instead of restarting at each notch. */
        const int base = (m_anim->state() == QAbstractAnimation::Running)
                             ? m_target : bar->value();
        m_target = qBound(bar->minimum(), base - delta, bar->maximum());
        m_anim->stop();
        m_anim->setStartValue(bar->value());
        m_anim->setEndValue(m_target);
        m_anim->start();
        return true;
    }

private:
    QAbstractScrollArea* m_area;
    QVariantAnimation* m_anim;
    int m_target = 0;
};

}  // namespace

void installSmoothScroll(QAbstractScrollArea* area) {
    if (!area || area->property("_armistice_smooth_scroll").toBool()) return;
    area->setProperty("_armistice_smooth_scroll", true);
    new SmoothScroller(area);  // parented to the area
}

}  // namespace Armistice
