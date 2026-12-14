/*
 * ARMISTICE SPINNER -- CosmoGlyphSpinner
 * Build-spin-recede cycle: bindu → astroid → squircle → spin → collapse.
 *
 * Phases:
 *   EMERGE  — bindu ignites, astroid scales up, squircle blooms outward
 *   SPIN    — astroid does one rapid 360 with motion trail ghosts
 *   RECEDE  — squircle collapses, astroid shrinks, bindu fades
 *   PAUSE   — brief hold at bindu point before repeating
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_SPINNER_H
#define ARMISTICE_SPINNER_H

#include <QWidget>
#include <QTimer>
#include <QColor>
#include <memory>

namespace Armistice {

/** Install the cursor-scale native Cosmo glyph for deliberate busy work.
 *  The Windows ANI is OS-animated, so it keeps moving even while the GUI
 *  thread is occupied. Calls are nesting-safe. */
void startCosmoBusyCursor();
void stopCosmoBusyCursor();

class CosmoGlyphSpinner : public QWidget {
    Q_OBJECT
public:
    explicit CosmoGlyphSpinner(int size = 64, const QColor& c1 = QColor("#E6C25A"),
                                const QColor& c2 = QColor("#A68A33"),
                                QWidget* parent = nullptr);
    void start();
    void stop();
    bool isSpinning() const { return m_active; }
    void setColors(const QColor& c1, const QColor& c2);

    /** Make the glyph behave as a clickable affordance. Cursor flips to
     *  pointing-hand, mousePressEvent emits clicked(). Use to fold the
     *  "submit + spinner + cancel" trio into a single live glyph that
     *  is the action button. */
    void setClickable(bool clickable);
    bool isClickable() const { return m_clickable; }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private slots:
    void tick();

private:
    void syncAnimationState();
    void drawGlowPath(QPainter& p, const QPainterPath& path,
                      const QColor& color, double baseWidth, int glowLayers = 3);

    int    m_size;
    QColor m_c1, m_c2;
    QTimer m_timer;
    bool   m_active = false;  // busy intent, independent of visible motion
    bool   m_clickable = false;

    // Phase state machine
    enum Phase { EMERGE, SPIN, RECEDE, PAUSE };
    Phase  m_phase = EMERGE;
    double m_phaseT = 0.0;    // 0.0 - 1.0 progress within current phase

    // Phase durations (in frames at 60fps)
    static constexpr int EMERGE_FRAMES = 45;   // ~0.75s build out
    static constexpr int SPIN_FRAMES   = 30;   // ~0.5s one rapid rotation
    static constexpr int RECEDE_FRAMES = 35;   // ~0.58s collapse in
    static constexpr int PAUSE_FRAMES  = 20;   // ~0.33s hold at bindu

    int    m_frame = 0;
    double m_spinAngle = 0;   // astroid rotation during SPIN phase
    double m_sqDrift = 0;     // slow squircle drift (always ticking)

    // Geometry ratios (relative to size)
    static constexpr double DISC_R  = 0.449;
    static constexpr double SQ_R    = 0.352;
    static constexpr double AST_R   = 0.289;
    static constexpr double BINDU_R = 0.016;
    static constexpr int TRAIL_COUNT = 5;
    static constexpr double TRAIL_SPREAD = 12.0;  // degrees between ghosts

    // Disconnect callbacks before timer/animation fields are destroyed.
    std::unique_ptr<QObject> m_animationObserver;
};

}  // namespace Armistice

#endif
