/*
 * ARMISTICE MOTION -- Interactive-state motion primitives
 * Hover/press interpolation, reduced-motion respect, smooth wheel scroll.
 * Sister module to armistice_anim (window-state animations); this file
 * owns WIDGET-state motion. NB: Qt stylesheets have no `transition`
 * property -- state interpolation must happen widget-side, which is
 * exactly what lives here.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Motor Primus
 */

#ifndef ARMISTICE_MOTION_H
#define ARMISTICE_MOTION_H

#include <QObject>
#include <QColor>
#include <functional>
#include <memory>

class QWidget;
class QVariantAnimation;
class QAbstractScrollArea;

namespace Armistice {

/* True when the OS asks for reduced motion (Windows: Settings >
 * Accessibility > Visual effects > Animation effects OFF). Queried
 * live -- SystemParametersInfo is cheap -- so a settings change
 * applies without an app restart. Every CORE animation spawn site
 * branches on this and snaps to its end state instead. */
bool prefersReducedMotion();

/* Decorative animation eligibility, independent of the caller's busy/operation
 * intent. Hidden ancestors and minimized windows suspend work; inactive but
 * visible windows remain animated. No polling timer is used. */
bool widgetAnimationAllowed(const QWidget* owner);

/* Observe visibility, reparenting, window state, and live motion preferences.
 * Keep the returned handle as the owner's LAST declared member so it detaches
 * before derived fields die (QWidget teardown can itself send Hide events).
 * Registration does not invoke refresh; call your initial sync explicitly. */
std::unique_ptr<QObject> observeWidgetAnimationState(
    QWidget* owner, std::function<void()> refresh);

/* Linear RGBA blend for paintEvent interpolation; t clamped to [0,1]. */
QColor lerpColor(const QColor& a, const QColor& b, qreal t);

/* HoverProgress -- drives 0..1 hover and press progress with short
 * OutQuad glides, retargetable mid-flight (a leave during enter
 * reverses from the current value, no jump). The owner widget blends
 * its rest and hover/press paints with hover()/press() in paintEvent;
 * this helper calls owner->update() on every step. Press runs at half
 * duration -- a press must read as a mechanical event, not a fade.
 * Under reduced motion both axes snap instantly. */
class HoverProgress : public QObject {
public:
    explicit HoverProgress(QWidget* owner, int durationMs = 140);
    void setDuration(int durationMs);
    void setHovered(bool on);
    void setPressed(bool on);
    qreal hover() const { return m_hover; }
    qreal press() const { return m_press; }
private:
    void glideTo(QVariantAnimation*& anim, qreal& field, qreal target,
                 int durationMs);
    QWidget* m_owner;
    int m_duration;
    qreal m_hover = 0.0;
    qreal m_press = 0.0;
    QVariantAnimation* m_hoverAnim = nullptr;
    QVariantAnimation* m_pressAnim = nullptr;
};

/* Smooth wheel scrolling for any QAbstractScrollArea: notch-wheel input
 * glides ~150ms OutCubic and successive ticks retarget (accumulate)
 * instead of restarting. Pixel-precision touchpad deltas, modifier-
 * wheel (zoom idioms), and horizontal-dominant deltas pass through to
 * native handling untouched. Idempotent per area; lifetime parented. */
void installSmoothScroll(QAbstractScrollArea* area);

}  // namespace Armistice

#endif
