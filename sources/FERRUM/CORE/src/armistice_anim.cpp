/*
 * ARMISTICE ANIM -- Implementation
 * Solve et Coagula: old form morphs + dissolves, new form materializes.
 */

#include "armistice/armistice_anim.h"
#include "armistice/armistice_motion.h"
#include <QPropertyAnimation>
#include <QParallelAnimationGroup>
#include <QEasingCurve>
#include <QLabel>
#include <QApplication>
#include <QScreen>
#include <QTimer>
#include <QWindow>
#include <QPointer>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

namespace ArmisticeAnim {

static constexpr int MINIMIZE_DURATION = 220;
static constexpr int RESTORE_DURATION  = 280;
static constexpr int MAXIMIZE_DURATION = 200;

// ── State stored on the window via dynamic properties ──

static QLabel* ensurePhantom(QMainWindow* win) {
    auto* phantom = win->findChild<QLabel*>("_armistice_phantom");
    if (!phantom) {
        /* Parent to `win` so QObject::findChild can retrieve this phantom
           on subsequent animation cycles; without the parent pointer the
           lookup above ALWAYS misses and each minimize/maximize/unmaximize
           call leaks a fresh top-level QLabel. Qt::Tool + Frameless flags
           keep the visual behavior (independent top-level window that
           doesn't steal focus) while the parent pointer binds ownership
           for cleanup. */
        phantom = new QLabel(win);
        phantom->setObjectName("_armistice_phantom");
        phantom->setWindowFlags(
            Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool
        );
        phantom->setAttribute(Qt::WA_TranslucentBackground);
        phantom->setAttribute(Qt::WA_ShowWithoutActivating);
        // Clicks must pass through to the real window behind. Without
        // this, a phantom stuck visible (animation finished() missed)
        // eats every click and the UI reads as locked up.
        phantom->setAttribute(Qt::WA_TransparentForMouseEvents);
        phantom->setScaledContents(true);
        // Pre-warm HWND
        phantom->setGeometry(0, 0, 1, 1);
        phantom->setWindowOpacity(0.0);
        phantom->show();
        phantom->hide();
    }
    return phantom;
}

static void suppressOsAnimation(QMainWindow* win, bool suppress);

static quint64 animationEpoch(const QMainWindow* win) {
    return win->property("_armistice_animation_epoch").toULongLong();
}

static bool isCurrent(const QPointer<QMainWindow>& win, quint64 epoch) {
    return win && animationEpoch(win) == epoch;
}

static quint64 cancelInflight(QMainWindow* win) {
    const quint64 epoch = animationEpoch(win) + 1;
    win->setProperty("_armistice_animation_epoch", QVariant::fromValue(epoch));
    if (auto* timer = win->findChild<QTimer*>("windowAnimationWatchdog"))
        timer->stop();
    // Tear down ANY in-flight crossfade. The maximize/unmaximize fade is a
    // bare QPropertyAnimation named "_solve_group" (parented to win so it is
    // findable here); the legacy form was a QParallelAnimationGroup of the
    // same name. The old code searched ONLY for the group type, so the
    // property-animation crossfade was never actually stopped -- it ran to
    // completion and its late finished() handler then fired against the NEXT
    // toggle's phantom, hiding it mid-fade (the user-seen "click expand,
    // nothing updates"). Stop both forms. stop() on a DeleteWhenStopped
    // animation does NOT emit finished(), so the stale restoreAfterAnimation
    // never runs -- the flag clears + phantom hides happen right here instead.
    for (auto* anim : win->findChildren<QAbstractAnimation*>()) {
        const auto name = anim->objectName();
        if (name == QStringLiteral("_solve_group")
            || name == QStringLiteral("_minimize_fade")
            || name == QStringLiteral("_close_fade")) {
            anim->stop();
            anim->deleteLater();
        }
    }
    suppressOsAnimation(win, false);
    win->setWindowOpacity(1.0);
    win->setProperty("_maximizing", false);
    win->setProperty("_unmaximizing", false);
    win->setProperty("_minimizing", false);
    win->setProperty("_closing", false);

    auto* phantom = win->findChild<QLabel*>("_armistice_phantom");
    if (phantom) phantom->hide();
    return epoch;
}

// ═══════════════════════════════════════════════════════════════════════
//  MINIMIZE -- Fade out + vertical squeeze, then actual minimize
// ═══════════════════════════════════════════════════════════════════════

// Suppress Windows' built-in minimize/restore animation for a window
static void suppressOsAnimation(QMainWindow* win, bool suppress) {
#ifdef Q_OS_WIN
    // Offscreen tests have synthetic WIds, not HWNDs. Never hand one to DWM.
    if (QApplication::platformName() != QStringLiteral("windows")) return;
    if (auto* handle = win->windowHandle()) {
        HWND hwnd = reinterpret_cast<HWND>(handle->winId());
        // DWMWA_TRANSITIONS_FORCEDISABLED = 3
        BOOL disable = suppress ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd, 3, &disable, sizeof(disable));
    }
#else
    Q_UNUSED(win); Q_UNUSED(suppress);
#endif
}

void minimize(QMainWindow* win) {
    if (win->property("_minimizing").toBool()) return;
    const quint64 epoch = cancelInflight(win);
    if (Armistice::prefersReducedMotion()) {
        win->showMinimized();
        return;
    }
    /* Retarget: a mid-flight maximize/unmaximize phantom would restore
       windowOpacity to 1.0 over our fade when it finishes -- clear any
       in-flight crossfade before starting the minimize. */
    win->setProperty("_minimizing", true);

    // Disable Windows' own minimize animation so ours is the only one
    suppressOsAnimation(win, true);

    // Smooth opacity fade on the real window
    auto* fadeOut = new QPropertyAnimation(win, "windowOpacity", win);
    fadeOut->setObjectName("_minimize_fade");
    fadeOut->setDuration(MINIMIZE_DURATION);
    fadeOut->setStartValue(1.0);
    fadeOut->setEndValue(0.0);
    fadeOut->setEasingCurve(QEasingCurve::InQuad);

    QPointer<QMainWindow> guard(win);
    QObject::connect(fadeOut, &QPropertyAnimation::finished, win, [guard, epoch]() {
        if (!isCurrent(guard, epoch)) return;
        guard->showMinimized();
        if (!isCurrent(guard, epoch)) return;
        guard->setWindowOpacity(1.0);
        guard->setProperty("_minimizing", false);
        // Re-enable OS animation for restore (clicking taskbar)
        suppressOsAnimation(guard, false);
    });

    fadeOut->start(QAbstractAnimation::DeleteWhenStopped);
}

// ═══════════════════════════════════════════════════════════════════════
//  CLOSE -- Fade to void, then the real close
// ═══════════════════════════════════════════════════════════════════════

void closeFade(QMainWindow* win, std::function<void()> onClosed) {
    if (win->property("_closing").toBool()) return;
    const quint64 epoch = cancelInflight(win);
    if (Armistice::prefersReducedMotion()) {
        if (onClosed) onClosed();
        else win->close();
        return;
    }
    win->setProperty("_closing", true);

    suppressOsAnimation(win, true);

    auto* fadeOut = new QPropertyAnimation(win, "windowOpacity", win);
    fadeOut->setObjectName("_close_fade");
    fadeOut->setDuration(MINIMIZE_DURATION);
    fadeOut->setStartValue(1.0);
    fadeOut->setEndValue(0.0);
    fadeOut->setEasingCurve(QEasingCurve::InQuad);

    QPointer<QMainWindow> guard(win);
    QObject::connect(fadeOut, &QPropertyAnimation::finished, win, [guard, epoch, onClosed]() {
        if (!isCurrent(guard, epoch)) return;
        guard->setProperty("_closing", false);
        if (onClosed) onClosed();
        else guard->close();
        /* A closeEvent may ignore() the close (unsaved-work guard). Don't
           leave a live window stranded invisible at opacity 0. */
        if (isCurrent(guard, epoch) && guard->isVisible()) {
            guard->setWindowOpacity(1.0);
            suppressOsAnimation(guard, false);
        }
    });

    fadeOut->start(QAbstractAnimation::DeleteWhenStopped);
}

// ═══════════════════════════════════════════════════════════════════════
//  MAXIMIZE -- Solve et Coagula crossfade
//
// Old form fades out (phantom QLabel), new form fades in (real window
// opacity 0 -> 1). Failure mode this code defends against: if the
// animation group's finished() never fires (event reentrancy, DWM
// race), the phantom used to stay on top catching clicks while the
// real window sat invisible at opacity 0 -- UI read as "locked up."
// Two guards:
//   1) Phantom carries WA_TransparentForMouseEvents so even if it
//      lingers, clicks still reach the real window behind it.
//   2) A safety timer at ~3x the animation duration force-cleans the
//      phantom + opacity + property flags in case finished() drops.
// ═══════════════════════════════════════════════════════════════════════

// Belt-and-suspenders cleanup. Always hides phantom, restores opacity,
// and clears the state-flag property. Safe to call multiple times.
static void restoreAfterAnimation(const QPointer<QMainWindow>& win,
                                  const QPointer<QLabel>& phantom,
                                  const char* flagProp, quint64 epoch)
{
    if (!isCurrent(win, epoch)) return;
    if (auto* timer = win->findChild<QTimer*>("windowAnimationWatchdog"))
        timer->stop();
    if (phantom) phantom->hide();
    if (isCurrent(win, epoch)) {
        win->setWindowOpacity(1.0);
        win->setProperty(flagProp, false);
    }
}

static void armWatchdog(QMainWindow* win, const std::function<void()>& cleanup) {
    auto* timer = win->findChild<QTimer*>("windowAnimationWatchdog");
    if (!timer) {
        timer = new QTimer(win);
        timer->setObjectName("windowAnimationWatchdog");
        timer->setSingleShot(true);
    }
    timer->stop();
    QObject::disconnect(timer, nullptr, win, nullptr);
    QObject::connect(timer, &QTimer::timeout, win, cleanup);
    timer->start(MAXIMIZE_DURATION * 4);
}

void maximize(QMainWindow* win) {
    // Gate on the AUTHORITATIVE window state, not the "_maximizing" flag.
    // The flag was a re-entrancy marker; if it ever failed to clear (an
    // interrupted fade, a dropped finished()), every later click bailed
    // here and the window silently stopped responding. isMaximized() can
    // never get stuck. cancelInflight() below clears any leftover flag.
    if (win->isMaximized()) return;
    const quint64 epoch = cancelInflight(win);
    QPointer<QMainWindow> guard(win);
    win->setProperty("_pre_max_geo", win->geometry());
    if (Armistice::prefersReducedMotion()) {
        win->showMaximized();
        return;
    }
    win->setProperty("_maximizing", true);

    QPixmap pixmap = win->grab();
    QRect oldGeo = win->geometry();

    // Phantom carries the "old form" as a snapshot, sitting on top of
    // the real window. We fade the phantom out from 1.0 -> 0.0; the
    // real window stays at full opacity underneath the whole time. The
    // earlier version set the real window's opacity to 0 during the
    // transition -- that interacted badly with frameless + Windows +
    // OpenGL (the GL context resize during the state change combined
    // with an invisible window produced a stuck paint loop). Leaving
    // the real window alone keeps the DWM path happy.
    QPointer<QLabel> phantom = ensurePhantom(win);
    phantom->setPixmap(pixmap);
    phantom->setGeometry(oldGeo);
    phantom->setWindowOpacity(1.0);
    phantom->show();
    phantom->raise();
    QApplication::processEvents();
    if (!isCurrent(guard, epoch) || !phantom) return;

    win->showMaximized();
    if (!isCurrent(guard, epoch) || !phantom) return;

    auto* fadeOut = new QPropertyAnimation(phantom.data(), "windowOpacity", win);
    fadeOut->setObjectName("_solve_group");  // cancelInflight finds it
    fadeOut->setDuration(MAXIMIZE_DURATION);
    fadeOut->setStartValue(1.0);
    fadeOut->setEndValue(0.0);
    fadeOut->setEasingCurve(QEasingCurve::OutCubic);

    const auto cleanup = [guard, phantom, epoch]() {
        restoreAfterAnimation(guard, phantom, "_maximizing", epoch);
    };
    QObject::connect(fadeOut, &QPropertyAnimation::finished, win, cleanup);

    // Safety net: if finished() never lands, wall-clock timer force-
    // cleans state so the phantom can't linger on top forever.
    armWatchdog(win, cleanup);

    fadeOut->start(QAbstractAnimation::DeleteWhenStopped);
}

// ═══════════════════════════════════════════════════════════════════════
//  UNMAXIMIZE -- Solve et Coagula reverse
// ═══════════════════════════════════════════════════════════════════════

void unmaximize(QMainWindow* win) {
    // Authoritative gate (see maximize): only un-maximize a window that is
    // actually maximized; never depend on a flag that could stick.
    if (!win->isMaximized()) return;
    const quint64 epoch = cancelInflight(win);
    QPointer<QMainWindow> guard(win);
    win->setProperty("_unmaximizing", true);

    // Resolve target geometry: saved property > Qt's normalGeometry > sensible default
    QRect target = win->property("_pre_max_geo").toRect();
    if (target.isNull() || target.isEmpty())
        target = win->normalGeometry();
    if (target.isNull() || target.isEmpty() || target == win->geometry()) {
        // Last resort: center at 900x650 on current screen
        QScreen* scr = win->screen();
        if (!scr) scr = QApplication::primaryScreen();
        QRect avail = scr->availableGeometry();
        target = QRect(avail.x() + (avail.width() - 900) / 2,
                       avail.y() + (avail.height() - 650) / 2, 900, 650);
    }
    if (Armistice::prefersReducedMotion()) {
        win->setProperty("_unmaximizing", false);
        win->showNormal();
        if (!isCurrent(guard, epoch)) return;
        if (!target.isNull()) win->setGeometry(target);
        if (!isCurrent(guard, epoch)) return;
        win->setProperty("_pre_max_geo", QRect());
        return;
    }

    QPixmap pixmap = win->grab();
    QRect oldGeo = win->geometry();

    // Phantom as overlay only -- see notes in maximize(). Real window
    // keeps opacity 1.0 through the transition to dodge the frameless
    // + OpenGL + DWM interaction that caused mid-state freezes.
    QPointer<QLabel> phantom = ensurePhantom(win);
    phantom->setPixmap(pixmap);
    phantom->setGeometry(oldGeo);
    phantom->setWindowOpacity(1.0);
    phantom->show();
    phantom->raise();
    QApplication::processEvents();
    if (!isCurrent(guard, epoch) || !phantom) return;

    win->showNormal();
    if (!isCurrent(guard, epoch) || !phantom) return;
    if (!target.isNull())
        win->setGeometry(target);
    if (!isCurrent(guard, epoch) || !phantom) return;

    auto* fadeOut = new QPropertyAnimation(phantom.data(), "windowOpacity", win);
    fadeOut->setObjectName("_solve_group");
    fadeOut->setDuration(MAXIMIZE_DURATION);
    fadeOut->setStartValue(1.0);
    fadeOut->setEndValue(0.0);
    fadeOut->setEasingCurve(QEasingCurve::OutCubic);

    const auto cleanup = [guard, phantom, epoch]() {
        if (!isCurrent(guard, epoch)) return;
        restoreAfterAnimation(guard, phantom, "_unmaximizing", epoch);
        if (isCurrent(guard, epoch)) guard->setProperty("_pre_max_geo", QRect());
    };
    QObject::connect(fadeOut, &QPropertyAnimation::finished, win, cleanup);
    armWatchdog(win, cleanup);

    fadeOut->start(QAbstractAnimation::DeleteWhenStopped);
}

}  // namespace ArmisticeAnim
