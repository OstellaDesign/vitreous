/*
 * ARMISTICE CHROME -- Frameless window frame + custom title bar
 * Ebony oak grain with moss-vine accents and alchemical element buttons.
 * Exact port of armistice_chrome.py ArmisticeTitleBar.
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef ARMISTICE_CHROME_H
#define ARMISTICE_CHROME_H

#include <QWidget>
#include <QLabel>
#include <QToolButton>
#include <QHBoxLayout>
#include <QMainWindow>
#include <QPixmap>
#include <random>

// ── Cosmopoiesis Glyph (squircle + astroid) ─────────────────────────

class CosmoGlyph : public QWidget {
    Q_OBJECT
public:
    explicit CosmoGlyph(int size = 35, QWidget* parent = nullptr);
    void setColor(const QColor& c);
    void setBackground(const QColor& c);  // opaque fill behind the glyph (e.g. title-bar EBONY) so a strokes-only child isn't a black box on an opaque parent
protected:
    void paintEvent(QPaintEvent*) override;
private:
    /* Declaration order must match the constructor's initializer list
       order (m_size first, then m_color in armistice_chrome.cpp:58)
       to silence -Wreorder under strict warning settings. */
    int m_size;
    QColor m_color;
    QColor m_bg = QColor(Qt::transparent);  // default: nothing painted behind (transparent child); set opaque to match an opaque parent's base
};

// ── Alchemical Element Button ───────────────────────────────────────

namespace Armistice { class HoverProgress; }

class AlchemicalButton : public QToolButton {
    Q_OBJECT
public:
    enum Element { WATER, FIRE, EARTH, AIR };

    enum class Backdrop { Button, Parent };
    explicit AlchemicalButton(Element elem, QWidget* parent = nullptr,
                              Backdrop backdrop = Backdrop::Button);
    QColor interactionBackground() const;
    void setIdentity(const QColor& c1);

    /* UTILIS flat mode: pin the glyph to pure neutral argent, bypassing the
       identity-patina saturation clamp (which would otherwise render a
       near-neutral input as a tinted grey). Call AFTER setIdentity. */
    void setFlat(bool on);

    /* Compositor-sensitive windows (notably native WebEngine surfaces)
       can snap control state instead of issuing a burst of intermediate
       raster repaints into the same top-level window. */
    void setInteractiveMotionEnabled(bool enabled);

    /* Non-client drive (armistice_native): once WM_NCHITTEST claims this
       button as HTMAXBUTTON for Snap Layouts, Qt mouse events stop
       arriving here -- the native filter steers the visuals instead. */
    void ncSetHovered(bool on);
    void ncSetPressed(bool on);
    void ncClick();

    Element element;

protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void focusInEvent(QFocusEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void mousePressEvent(QMouseEvent*) override;

private:
    // Identity-derived patina (resting state)
    QColor m_patina;
    // Per-element colors
    QColor m_hoverColor;
    QColor m_pressColor;
    bool m_parentBackdrop = false;
    QColor m_bgHover;
    QColor m_bgPress;
    bool m_hovered = false;
    bool m_pressed = false;
    bool m_flat = false;
    bool m_showFocusIndicator = false;
    // Interpolated hover/press progress -- paintEvent blends by these
    // instead of branching on the booleans (see armistice_motion.h).
    Armistice::HoverProgress* m_motion = nullptr;
    static constexpr int BTN_SIZE = 35;
};

// ── Title Bar ───────────────────────────────────────────────────────

class ArmisticeTitleBar : public QWidget {
    Q_OBJECT
public:
    /* flat: UTILIS flat-mode chrome — render the cosmo glyph + alchemical
       window controls in argent monochrome instead of the GRADUS identity
       color. Default false keeps every studio/full app unchanged. */
    static constexpr int BAR_HEIGHT = 35;
    static constexpr int TOP_GRIP_HEIGHT = 4;
    // Custom leaves that one signal for the host. Direct skips the animation.
    enum class Actions { Standard, CustomMaximize, CustomClose, DirectMaximize, DirectClose };

    explicit ArmisticeTitleBar(QMainWindow* parent, const QString& title,
                               const QString& identityLat, bool flat = false,
                               Actions actions = Actions::Standard);
    void setTitle(const QString& text);
    void setInteractiveMotionEnabled(bool enabled);

    /* armistice_native integration: the max button's rect in
       QMainWindow-local logical coords (empty when hidden), plus direct
       access so the native filter can drive its visuals from WM_NC*. */
    QRect maxButtonRectInWindow() const;
    AlchemicalButton* maxButton() const { return m_btnMax; }

signals:
    void minimizeClicked();
    void maximizeClicked();
    void closeClicked();

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    bool eventFilter(QObject* obj, QEvent* event) override;

    /* Release policy seams keep edge classification/maximize routing
       independently testable without a live desktop or monitor. */
    static bool isTopReleasePoint(const QPoint& cursor,
                                  const QRect& workArea);
    static QPoint topSnapWindowOrigin(const QRect& windowRect,
                                      const QRect& workArea);
    virtual bool shouldMaximizeOnRelease(const QPointF& logicalCursor) const;
    virtual void applyTopEdgeMaximize(const QPoint& releaseCursorPx,
                                      bool releaseCursorPxValid);

private:
    void syncMaximizeButton();
    void renderGrain(int width, int height = 35);
    void captureDragAnchors(const QPointF& logicalCursor);
    void moveDraggedWindow(const QPointF& logicalCursor);
    void finishRestoredDrag(int epoch);
    void resetDragState();

    QMainWindow* m_window;
    QLabel* m_titleLabel;
    AlchemicalButton* m_btnMin;
    AlchemicalButton* m_btnMax;
    AlchemicalButton* m_btnClose;

    // Identity
    QColor m_c1, m_c2;
    QColor m_patina, m_patinaLight, m_patinaDim;
    int m_rngSeed = 0;
    bool m_flat = false;   // UTILIS flat mode: no wood grain, argent glyphs

    // Grain cache
    QPixmap m_grainCache;
    int m_cacheWidth = 0;

    /* Logical fallback uses fixed press/window anchors, never rounded
       per-event deltas. Windows uses physical cursor/window coordinates so
       fractional-DPI screen islands cannot discard motion or drift. */
    QPointF m_dragPos;
    QPointF m_dragCurrentPos;
    QPoint m_dragWindowPos;
    QPoint m_nativeCursorOffset;
    QPoint m_releaseCursorPx;
    QSize m_restoreDragSize;
    quintptr m_nativeDragWindowId = 0;
    int m_dragEpoch = 0;
    int m_restoreAttempts = 0;
    qreal m_restoreAnchorX = 0.5;
    qreal m_restoreAnchorY = 0.3;
    bool m_dragging = false;
    bool m_manualDrag = false;
    bool m_nativeDrag = false;
    bool m_restoreOnDrag = false;
    bool m_restorePending = false;
    bool m_releasePending = false;
    bool m_releaseCursorPxValid = false;
    bool m_releaseTopMaximize = false;

};

// ── Divider ────────────────────────────────────────────────────────
// Ornamental section separator -- gradient line with central glyph.

class ArmisticeDivider : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeDivider(const QString& glyph = "\u2297",
                               const QColor& accent = QColor(),
                               QWidget* parent = nullptr);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QString m_glyph;
    QColor  m_accent;
};

// ── Wood Grain Suite (library API) ─────────────────────────────────
// Canonical ceremonial-surface texture. Used by dialog chrome today
// (ebony variant, via the back-compat alias at the bottom of this
// block) and held in reserve for future reading-surface / card-export
// work that wants identity-flavored living-wood panels.
//
// DESIGN RULE: wood is for CONTEMPLATIVE surfaces -- dialog announcements,
// exported cards, long-form reading pages, splash moments. It is NOT
// for working surfaces (sidebars, pickers, metric panels, studios).
// We experimented with sidebar + launcher backdrops and the texture
// competed with the content -- reverted. Keep the suite in the
// toolbox; pull from it when the surface justifies it.

namespace Wood {
    enum Variant {
        EBONY,       // deep black + red-brown streaks -- occult default
        WALNUT,      // chocolate brown, warm amber streaks -- scholar's desk
        OAK,         // honey-amber + visible medulla rays -- druidic
        MAHOGANY,    // deep red-brown + darker streaks -- ceremonial
        SANDALWOOD,  // warm red-orange + saffron streaks -- ritual
        ASH,         // pale cool gray-brown + silver streaks -- clinical
        ROSEWOOD,    // purple-plum + violet streaks -- esoteric
        MAPLE,       // creamy gold + subtle grain -- luminous
        MESQUITE,    // fire-warm red-brown + dark mineral streaks -- desert
    };

    struct Palette {
        QColor fill;
        int    streakR, streakG, streakB;
        int    rShiftLo, rShiftHi;
        int    gShiftLo, gShiftHi;
        double opacityLo, opacityHi;
    };

    Palette paletteFor(Variant v);
    const char* nameFor(Variant v);

    // Canonical identity -> wood pairing. Grouped by identity character
    // (scholars, ceremonial, argent, luminous, fire, etc.) so a
    // contemplative surface showing an identity can carry the
    // identity's wood if it chooses to. Unknown identities -> EBONY.
    Variant variantForIdentity(const QString& identityLat);
    QStringList identitiesForVariant(Variant v);
}

// Render a wood-grain QPixmap. `patina*` colors the moss-vine trim at
// the bottom (usually the identity patina so the identity signature
// survives regardless of wood choice).
QPixmap renderWoodGrain(int width, int height, int rngSeed,
                        Wood::Variant variant,
                        const QColor& patina,
                        const QColor& patinaLight,
                        const QColor& patinaDim);

// Chisel a text label onto an already-rendered wood pixmap: dark
// interior + rim highlight. Reserved for cases where the wood is the
// focal element (nameplate cards, section banners).
void engraveWoodLabel(QPixmap& wood, const QString& text,
                      int pointSize = 22);

// Back-compat alias: EBONY variant. Dialog title bars call this today.
inline QPixmap renderEbonyGrain(int width, int height, int rngSeed,
                                const QColor& patina,
                                const QColor& patinaLight,
                                const QColor& patinaDim)
{
    return renderWoodGrain(width, height, rngSeed, Wood::EBONY,
                           patina, patinaLight, patinaDim);
}

// ── Sidebar ────────────────────────────────────────────────────────
// Fixed-width sidebar panel with identity-colored right border.
// Internally wraps content in a QScrollArea so vertical overflow at small
// window heights produces a canonical wood-grain scrollbar instead of
// clipping the sigil at the top or the action buttons at the bottom.

class ArmisticeSidebar : public QFrame {
    Q_OBJECT
public:
    // Canonical fleet sidebar. width defaults to the ARMISTICE standard (320);
    // content margins (28,24,28,20) + spacing 10 are set in the .cpp ctor.
    // These are defaults, not a mandatory app layout. Choose inspector width,
    // grouping and density for the workflow; retain the app's identity palette,
    // typography and meaningful custom visuals. Readers, canvases and utilities
    // can use different navigation and control arrangements.
    explicit ArmisticeSidebar(const QString& identityLat = "INTERPRES",
                               int width = 320, QWidget* parent = nullptr);
    void updateAccent(const QColor& accent);
    QVBoxLayout* contentLayout() { return m_layout; }

private:
    QVBoxLayout* m_layout = nullptr;
    QColor m_accent;
};

// ── Responsive panel collapser ─────────────────────────────────────
// Hides `target` when `host`'s width drops below `widthThreshold`; shows
// it again when wider. Installs a resize event filter on `host` and
// auto-deletes with it (the helper is a child QObject of host).
//
// Usage (right-rail evidence/metric panel that should yield to the main
// content at narrow widths):
//
//     Armistice::responsiveCollapse(m_evidenceFrame, this, 1100);
//
// One call per target. Multiple calls stack additional filters (correct
// behavior, just wasteful) -- attach during widget construction only.
namespace Armistice {
void responsiveCollapse(QWidget* target, QWidget* host, int widthThreshold);
}

// ── Frame Container ────────────────────────────────────────────────
// Main content area with identity-colored thin border.

class ArmisticeFrameContainer : public QWidget {
    Q_OBJECT
public:
    explicit ArmisticeFrameContainer(const QString& identityLat = "INTERPRES",
                                      QWidget* parent = nullptr);
    QVBoxLayout* contentLayout() { return m_layout; }
    void setFullscreen(bool fs);
private:
    QVBoxLayout* m_layout = nullptr;
    QColor m_patinaDim;
    bool m_fullscreen = false;
};

// ── Edge Grip ──────────────────────────────────────────────────────
// Invisible resize handle at window edge. 8 instances per frameless window.

class EdgeGrip : public QWidget {
    Q_OBJECT
public:
    enum Edge { Top, Bottom, Left, Right, TopLeft, TopRight, BottomLeft, BottomRight };
    explicit EdgeGrip(Edge edge, QMainWindow* window, QWidget* parent = nullptr);
    Edge edge() const { return m_edge; }
    static constexpr int GRIP_SIZE = 6;

protected:
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
private:
    Edge m_edge;
    QMainWindow* m_window;
    QPoint m_origin;
    QRect  m_geom;
    bool   m_dragging = false;
};

// Only handle keys that reach the main window. A studio with contextual
// Escape (cancel, back, dismiss) owns Escape. Closing with X is opt-in.
enum class WindowKey : unsigned {
    Manual = 0, MaximizeF = 1, MaximizeF11 = 2, Escape = 4, CloseX = 8,
    Maximize = MaximizeF | MaximizeF11, Standard = Maximize | Escape
};
Q_DECLARE_FLAGS(WindowKeys, WindowKey)
Q_DECLARE_OPERATORS_FOR_FLAGS(WindowKeys)
void armisticeFramelessSetup(QMainWindow* window, WindowKeys keys = WindowKey::Standard);

// Center a fresh standalone window in the launch monitor's available area.
// Also honors the explicit QA screen override.
void armisticePlaceStartupWindow(QMainWindow* window);

// Position edge grips around window (call from resizeEvent)
void positionGrips(QMainWindow* window, const QVector<EdgeGrip*>& grips);

// ── Window-size presets ────────────────────────────────────────────
// Canonical window sizing by app flavor. Each preset reads the user's
// available screen geometry and sizes the window proportionally, with
// sensible floors so small screens don't starve the UI.
//
//   Hub      — fleet-level dashboards. First launch is maximized.
//   Canvas   — visualizers and renderers. First launch is maximized; the
//              normal size is 78% of the work area, with a 1280×860 floor.
//   Standard — chat / search / sidebar-with-canvas. 62% of screen,
//              floor 1080x740.
//   Compact  — utility / single-purpose tools. 50% of screen,
//              floor 960x680.
//
// Apply the preset in the constructor before any explicit geometry restore.
// Shared chrome applies startup placement after the final constructor sizing.
enum class WindowPreset {
    Hub,
    Canvas,
    Standard,
    Compact,
};

QSize suggestedWindowSize(WindowPreset preset);
void  applyWindowPreset(QMainWindow* window, WindowPreset preset);

#endif
