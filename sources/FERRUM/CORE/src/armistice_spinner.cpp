/*
 * ARMISTICE SPINNER -- CosmoGlyphSpinner Implementation
 * Build-spin-recede animation cycle.
 * AUTHOR: Star Seeker
 */

#define _USE_MATH_DEFINES
#include <cmath>

#include "armistice/armistice_spinner.h"
#include "armistice/armistice_motion.h"
#include "armistice/armistice_runtime.h"
#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QSaveFile>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#  include <qt_windows.h>
#endif

namespace Armistice {

namespace {

class CosmoBusyCursorController final : public QAbstractNativeEventFilter {
public:
    void start()
    {
        if (!QApplication::instance()) return;
        if (++m_depth > 1) return;

#ifdef Q_OS_WIN
        const bool nativeWindows = QApplication::platformName() == QStringLiteral("windows");
        if (nativeWindows && !m_cursor) m_cursor = loadCursor();
        if (nativeWindows && m_cursor) {
            if (!m_filterInstalled && QCoreApplication::instance()) {
                QCoreApplication::instance()->installNativeEventFilter(this);
                m_filterInstalled = true;
            }
            m_nativeActive = true;
            QApplication::setOverrideCursor(Qt::BlankCursor);
            ::SetCursor(m_cursor);
            return;
        }
#endif
        QApplication::setOverrideCursor(Qt::WaitCursor);
    }

    void stop()
    {
        if (m_depth <= 0 || --m_depth > 0) return;
#ifdef Q_OS_WIN
        m_nativeActive = false;
#endif
        if (QApplication::instance()) QApplication::restoreOverrideCursor();
    }

    bool nativeEventFilter(const QByteArray&, void* message, qintptr* result) override
    {
#ifdef Q_OS_WIN
        if (!m_nativeActive || !m_cursor || !message) return false;
        const auto* msg = static_cast<MSG*>(message);
        if (msg->message == WM_SETCURSOR && LOWORD(msg->lParam) == HTCLIENT) {
            ::SetCursor(m_cursor);
            if (result) *result = TRUE;
            return true;
        }
#else
        Q_UNUSED(message);
        Q_UNUSED(result);
#endif
        return false;
    }

private:
#ifdef Q_OS_WIN
    static HCURSOR loadCursor()
    {
        QFile resource(":/armistice/cursors/cosmo_busy.ani");
        if (!resource.open(QIODevice::ReadOnly)) return nullptr;
        const QByteArray payload = resource.readAll();

        const QString cacheDir = Runtime::isPortable()
            ? Runtime::portableDirectory(QStringLiteral("cache/cursors"))
            : QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/armistice";
        if (cacheDir.isEmpty() || !QDir().mkpath(cacheDir)) return nullptr;
        const QString cursorPath = cacheDir + "/cosmo_busy.ani";

        QFile existing(cursorPath);
        const bool current = existing.open(QIODevice::ReadOnly)
            && existing.readAll() == payload;
        existing.close();
        if (!current) {
            QSaveFile output(cursorPath);
            if (!output.open(QIODevice::WriteOnly)
                || output.write(payload) != payload.size()
                || !output.commit()) {
                return nullptr;
            }
        }

        const QString nativePath = QDir::toNativeSeparators(cursorPath);
        return ::LoadCursorFromFileW(
            reinterpret_cast<LPCWSTR>(nativePath.utf16()));
    }

    HCURSOR m_cursor = nullptr;
    bool m_filterInstalled = false;
    bool m_nativeActive = false;
#endif
    int m_depth = 0;
};

CosmoBusyCursorController& busyCursorController()
{
    static CosmoBusyCursorController controller;
    return controller;
}

} // namespace

void startCosmoBusyCursor()
{
    busyCursorController().start();
}

void stopCosmoBusyCursor()
{
    busyCursorController().stop();
}

static const QColor EIGENGRAU(22, 22, 29);

// Smooth easing functions
static double easeOutCubic(double t)  { double f = 1.0 - t; return 1.0 - f*f*f; }
static double easeInCubic(double t)   { return t*t*t; }

static QPainterPath superellipse(double cx, double cy, double rx, double ry,
                                  double exp_, double rotDeg)
{
    double rotRad = rotDeg * M_PI / 180.0;
    QPainterPath path;
    constexpr int steps = 72;
    for (int i = 0; i <= steps; ++i) {
        double t = i * 2.0 * M_PI / steps;
        double ct = std::cos(t), st = std::sin(t);
        double ac = std::copysign(std::pow(std::abs(ct), exp_), ct);
        double as = std::copysign(std::pow(std::abs(st), exp_), st);
        double px = rx * ac, py = ry * as;
        double rpx = px * std::cos(rotRad) - py * std::sin(rotRad);
        double rpy = px * std::sin(rotRad) + py * std::cos(rotRad);
        if (i == 0) path.moveTo(cx + rpx, cy + rpy);
        else path.lineTo(cx + rpx, cy + rpy);
    }
    path.closeSubpath();
    return path;
}

CosmoGlyphSpinner::CosmoGlyphSpinner(int size, const QColor& c1, const QColor& c2,
                                       QWidget* parent)
    : QWidget(parent), m_size(size), m_c1(c1), m_c2(c2), m_timer(this)
{
    setFixedSize(size, size);
    setAttribute(Qt::WA_TranslucentBackground);
    connect(&m_timer, &QTimer::timeout, this, &CosmoGlyphSpinner::tick);
    m_timer.setObjectName(QStringLiteral("cosmoGlyphSpinnerTimer"));
    m_timer.setInterval(16);
    m_animationObserver = observeWidgetAnimationState(
        this, [this]() { syncAnimationState(); });
}

void CosmoGlyphSpinner::start()  {
    // Busy intent must survive hidden/reduced-motion states: the submit
    // glyph's callers also use isSpinning() to select cancel semantics.
    if (!m_active) {
        m_phase = EMERGE;
        m_frame = 0;
        m_phaseT = 0;
        m_spinAngle = 0;
        m_sqDrift = 0;
    }
    m_active = true;
    syncAnimationState();
    update(rect());
}

void CosmoGlyphSpinner::syncAnimationState()
{
    const bool run = m_active && widgetAnimationAllowed(this);
    if (run == m_timer.isActive()) return;
    if (run) m_timer.start();
    else m_timer.stop();
    // A suspended spinner paints the static, fully formed rest glyph.
    update(rect());
}

void CosmoGlyphSpinner::stop() {
    /* Bug history: prior stop() implementations called update() (async,
     * coalesce-prone) and later repaint() + state reset (still observed
     * stuck). The remaining hypothesis is that with WA_TranslucentBackground
     * set, Qt skips the auto-erase for this widget and any leftover
     * pixels from mid-spin trail-ghosts can persist visually until a
     * full-rect dirty-region paint happens. Fix: do a hard reset of all
     * animation state, schedule an EXPLICIT full-widget update (not a
     * smaller dirty-region update that the event loop might coalesce
     * against pending paint events), then force a synchronous repaint
     * so the rest-state pixels are on screen by the time stop() returns.
     *
     * Order matters:
     *  1. Stop the timer so no late tick can re-fire animation logic.
     *  2. Set m_active=false so any in-flight paint sees the rest branch.
     *  3. Reset phase/frame/angle so the !m_active branch in paintEvent
     *     can't accidentally use stale m_spinAngle if a code path slips.
     *  4. update(rect()) — explicitly mark the FULL widget rectangle as
     *     dirty so the event loop can't drop or shrink the paint region.
     *  5. repaint() — synchronous immediate paint as the final guarantee. */
    m_timer.stop();
    m_active = false;
    m_phase     = EMERGE;
    m_frame     = 0;
    m_phaseT    = 0;
    m_spinAngle = 0;
    m_sqDrift   = 0;
    update(rect());
    repaint();
}

void CosmoGlyphSpinner::setColors(const QColor& c1, const QColor& c2) {
    m_c1 = c1; m_c2 = c2; update();
}

void CosmoGlyphSpinner::setClickable(bool clickable) {
    m_clickable = clickable;
    setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setAttribute(Qt::WA_Hover, clickable);
}

void CosmoGlyphSpinner::mousePressEvent(QMouseEvent* event) {
    if (m_clickable && event->button() == Qt::LeftButton) {
        emit clicked();
        return;
    }
    QWidget::mousePressEvent(event);
}

void CosmoGlyphSpinner::tick()
{
    // A queued timeout cannot revive a stopped or newly hidden operation.
    if (!m_active || !widgetAnimationAllowed(this)) {
        syncAnimationState();
        return;
    }
    m_frame++;
    m_sqDrift = std::fmod(m_sqDrift + 0.15, 360.0);

    int phaseDuration = EMERGE_FRAMES;   // sane fallback silences MSVC's
                                         // "may be uninitialized" warning
                                         // for any future enumerator add
    switch (m_phase) {
    case EMERGE: phaseDuration = EMERGE_FRAMES; break;
    case SPIN:   phaseDuration = SPIN_FRAMES;   break;
    case RECEDE: phaseDuration = RECEDE_FRAMES; break;
    case PAUSE:  phaseDuration = PAUSE_FRAMES;  break;
    }

    m_phaseT = (double)m_frame / phaseDuration;

    if (m_phaseT >= 1.0) {
        // Advance to next phase
        m_frame = 0;
        m_phaseT = 0;
        switch (m_phase) {
        case EMERGE: m_phase = SPIN; m_spinAngle = 0; break;
        case SPIN:   m_phase = RECEDE; break;
        case RECEDE: m_phase = PAUSE; break;
        case PAUSE:  m_phase = EMERGE; break;
        }
    }

    // During SPIN: accumulate rotation (one full 360 over the phase)
    if (m_phase == SPIN) {
        // Ease in-out for natural acceleration/deceleration
        double speed = 360.0 / SPIN_FRAMES;
        // Accelerate first half, decelerate second half
        double accel = (m_phaseT < 0.5)
            ? 2.0 * m_phaseT  // ramp up
            : 2.0 * (1.0 - m_phaseT);  // ramp down
        m_spinAngle += speed * (0.5 + accel * 1.5);
    }

    update();
}

void CosmoGlyphSpinner::drawGlowPath(QPainter& p, const QPainterPath& path,
                                       const QColor& color, double baseWidth, int layers)
{
    for (int i = layers; i > 0; --i) {
        int alpha = 40 / i;
        double w = baseWidth + i * baseWidth * 0.8;
        QColor gc = color; gc.setAlpha(alpha);
        p.setPen(QPen(gc, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    }
    p.setPen(QPen(color, baseWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
}

void CosmoGlyphSpinner::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    double s = m_size, cx = s / 2.0, cy = s / 2.0;

    // Compute element scales based on phase
    double binduScale = 1.0, astScale = 1.0, sqScale = 1.0;
    double astRot = 45.0;

    const bool animate = m_active && m_timer.isActive();
    if (!animate) {
        // Static rest state -- fully visible, no rotation
    } else switch (m_phase) {
    case EMERGE: {
        double t = easeOutCubic(m_phaseT);
        // Staggered emergence: bindu first (0-0.3), astroid (0.2-0.7), squircle (0.5-1.0)
        binduScale = std::min(1.0, t / 0.3);
        astScale   = std::clamp((t - 0.2) / 0.5, 0.0, 1.0);
        sqScale    = std::clamp((t - 0.5) / 0.5, 0.0, 1.0);
        astRot = 45.0;
        break;
    }
    case SPIN: {
        binduScale = 1.0;
        astScale = 1.0;
        sqScale = 1.0;
        astRot = 45.0 + m_spinAngle;
        break;
    }
    case RECEDE: {
        double t = easeInCubic(m_phaseT);
        // Staggered collapse: squircle first, astroid second, bindu last
        sqScale    = std::max(0.0, 1.0 - t / 0.5);
        astScale   = std::clamp(1.0 - (t - 0.3) / 0.5, 0.0, 1.0);
        binduScale = std::max(0.0, 1.0 - (t - 0.5) / 0.5);
        astRot = 45.0 + m_spinAngle;  // hold final spin angle
        break;
    }
    case PAUSE: {
        // Tiny bindu pulse breathing
        binduScale = 0.3 + 0.2 * std::sin(m_phaseT * M_PI);
        astScale = 0;
        sqScale = 0;
        break;
    }
    }

    // ── Background disc (SERAPH black) ──
    static const QColor SERAPH(0x11, 0x0C, 0x11);
    double discR = DISC_R * s;
    QRadialGradient bg(cx, cy, discR);
    bg.setColorAt(0.0, SERAPH.lighter(115));
    bg.setColorAt(0.7, SERAPH);
    bg.setColorAt(1.0, SERAPH.darker(120));
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawEllipse(QPointF(cx, cy), discR, discR);

    // ── Squircle (outer ring, scales with sqScale) ──
    if (sqScale > 0.01) {
        double sqR = SQ_R * s * sqScale;
        auto sqPath = superellipse(cx, cy, sqR, sqR, 0.5,
                                   animate ? m_sqDrift : 0.0);
        QColor sqC = m_c1;
        sqC.setAlpha((int)(255 * sqScale));
        p.setBrush(Qt::NoBrush);
        drawGlowPath(p, sqPath, sqC, s * 0.018 * sqScale, 3);
    }

    // ── Astroid (inner star, scales with astScale) ──
    if (astScale > 0.01) {
        double astR = AST_R * s * astScale;

        // Motion trail ghosts (only during ACTIVE SPIN phase). Without
        // the m_active gate, calling stop() mid-spin freezes m_phase=SPIN
        // and the rest-state paint redraws the ghost smear over the
        // static glyph -- looks like the spinner is still spinning even
        // though the timer is dead.
        if (animate && m_phase == SPIN && m_phaseT > 0.05) {
            for (int t = TRAIL_COUNT; t > 0; --t) {
                double trailAngle = astRot - t * TRAIL_SPREAD;
                double trailFade = 1.0 - (double)t / (TRAIL_COUNT + 1);
                int trailAlpha = (int)(140 * trailFade * astScale);
                /* Floor at a tiny positive width — at TRAIL_COUNT >= 10
                   the (1 - t*0.1) factor crosses zero and Qt would
                   render an inverted/zero-width pen, painting nothing
                   or a hairline glitch on the ghost trail. */
                double trailWidth = std::max(0.25, s * 0.010 * (1.0 - t * 0.1));
                auto tp = superellipse(cx, cy, astR, astR, 3.0, trailAngle);
                QColor tc = m_c2; tc.setAlpha(trailAlpha);
                p.setPen(QPen(tc, trailWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPath(tp);
            }
        }

        // Core astroid
        auto astPath = superellipse(cx, cy, astR, astR, 3.0, astRot);
        QColor astC = m_c2;
        astC.setAlpha((int)(255 * astScale));
        drawGlowPath(p, astPath, astC, s * 0.014 * astScale, 2);
    }

    // ── Bindu (center ignition point, scales with binduScale) ──
    if (binduScale > 0.01) {
        double bR = BINDU_R * s * (1.0 + 2.0 * binduScale);
        double glowR = bR * 4.0;

        // Hot glow halo
        QRadialGradient hotGrad(cx, cy, glowR);
        int glowAlpha = (int)(180 * binduScale);
        hotGrad.setColorAt(0.0, QColor(255, 255, 255, glowAlpha));
        hotGrad.setColorAt(0.3, QColor(m_c1.red(), m_c1.green(), m_c1.blue(), glowAlpha / 2));
        hotGrad.setColorAt(1.0, QColor(m_c1.red(), m_c1.green(), m_c1.blue(), 0));
        p.setPen(Qt::NoPen);
        p.setBrush(hotGrad);
        p.drawEllipse(QPointF(cx, cy), glowR, glowR);

        // Core dot
        p.setBrush(QColor(255, 255, 255, (int)(220 * binduScale)));
        p.drawEllipse(QPointF(cx, cy), bR, bR);
    }
}

}  // namespace Armistice
