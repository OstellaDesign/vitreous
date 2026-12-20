/*
 * ARMISTICE THEME -- Palette, Theme, and Color Utilities
 * Canonical color system matching armistice_bootstrap.py
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#ifndef ARMISTICE_THEME_H
#define ARMISTICE_THEME_H

#include <QColor>
#include <QString>
#include <QMap>
#include <QPixmap>
#include <QIcon>

class QWidget;

namespace Armistice {

// -- Canonical Palette (matches _FALLBACK_PALETTE in armistice_bootstrap.py) --
struct Palette {
    static QColor STYGIAN;       // #050404
    static QColor EIGENGRAU;     // #16161D
    static QColor SERAPH;        // #110C11
    static QColor ASPHODEL;      // #C9BCC9
    static QColor PRUINA;        // #D1C4D1
    static QColor CINIS;         // #888088 -- AA dim text on common dark surfaces
    static QColor ARGENT;        // #D8DDE6
    static QColor VENENUM;       // #5AE67E
    static QColor SULFUR;        // #7EE65A
    static QColor FORNAX;        // #E67E5A
    static QColor VISCERA;       // #E65A7E
    static QColor ARCANUM;       // #7E5AE6
    static QColor FULMEN;        // #5A7EE6
    static QColor SERUM;         // #9CF0B1
    static QColor RESINA;        // #B1F09C
    static QColor ARGILLA;       // #F0B19C
    static QColor CARO;          // #F09CB1
    static QColor AETHER;        // #B19CF0
    static QColor STASIS;        // #9CB1F0
    static QColor OPHANIM;       // #E6C25A
    static QColor LUMEN;         // #FCFDBF
    static QColor HALCYON;       // #7EF7FB  derived: HSL(OPHANIM.H + 360°/φ², LUMEN.S, √(OPHANIM.L · LUMEN.L))
    static QColor RUBEDO;        // #FF1106
    static QColor ACHERON;       // #2D3F73
    static QColor LETHE;         // #2D733F
    static QColor NYX;           // #3F2D73
    static QColor OBOLUS;        // #464B50
    static QColor COCYTUS;       // #06051A

    static const QMap<QString, QColor>& map();
};

// -- Semantic Theme (matches _FALLBACK_THEME) --
struct Theme {
    static QColor BG_VOID;       // #050404 (VOID conflicts with windows.h)
    static QColor PAPER;         // #110C11
    static QColor TEXT;          // #D1C4D1
    static QColor DIM;           // #888088
    static QColor BORDER;        // #333333
    static QColor HI;            // #FFFFFF
    static QColor INFO;          // #888088
    static QColor ALERT;         // #FF1106
    static QColor ACCENT;        // #5A7EE6
    static QColor ACCENT_2;      // #E65A7E
};

// -- EXPANSION Palette (45 computed colors) --
// Built from canonical parents via linear blending.
// Port of armistice_theme.py _build_expansion().
struct Expansion {
    static const QMap<QString, QColor>& map();
    static QColor get(const QString& name);
    // Convenience accessors for the most-used colors
    static QColor VELUM();        // subtle surface over STYGIAN
    static QColor ABYSSUS();      // card/panel background
    static QColor UMBRA();        // hover background
    static QColor PROFUNDUS();    // pressed background
    static QColor FILUM();        // dim border
    static QColor NERVUS();       // medium border
    static QColor CORTEX();       // warm wood surface
    static QColor LIGNUM();       // warm wood highlight
    static QColor MUSCA();        // green organic border
    static QColor LICHEN();       // green organic hover
    static QColor CALAMUS();      // muted text
    static QColor AURUM_DIM();    // dim gold accent
    static QColor FERRUM();       // quit/danger hover
    static QColor CALX_RUBEDO();  // quit/danger pressed
};

// -- Color Utilities --
int luminance(const QColor& c);
QColor blend(const QColor& a, const QColor& b, double t);
QString toHex(const QColor& c);
void loadBundledFonts();   // register qrc-embedded Inter weights; call once at startup
double relativeLuminance(const QColor& c);
QString ensureContrast(const QColor& fg, const QColor& bg, double minRatio = 3.0);
bool prefersHighContrast();  // live Windows High Contrast/system-palette query

// Identity patina: derive organic tinted triad from C1
struct Patina { QColor mid, light, dim; };
Patina identityPatina(const QColor& c1);

// -- Typography --
// Current primary families: Cinzel (ceremonial), Inter (body/control),
// JetBrains Mono (data). These are open-licensed families. Neutraface and
// Arepo were retired from public UI use; the aliases below retain source
// compatibility, not their former proprietary faces or style availability.
struct Fonts {
    // ── Family names (as Qt registers them) ──
    static constexpr const char* TITLE          = "Cinzel";
    static constexpr const char* ALCHEMICAL     = "Cinzel";   // was Arepo (print-only)
    static constexpr const char* DISPLAY        = "Inter";    // was Inter
    static constexpr const char* BODY           = "Inter";    // was Inter
    static constexpr const char* BODY_TF        = "Inter";    // was Inter (small-caps)
    static constexpr const char* MONO           = "JetBrains Mono";

    // ── Style names (QFont::setStyleName) — Inter/Cinzel use standard weight
    //    names, so the old Inter/Cinzel style names map to plain weights.
    //    Kept as constants for source compatibility with existing call sites. ──
    static constexpr const char* ALCH_BOLD      = "Bold";
    static constexpr const char* ALCH_ITALIC    = "Italic";
    static constexpr const char* ALCH_SWASH     = "Italic";    // Cinzel swash -> Inter italic
    static constexpr const char* DISP_TITLING   = "Bold";
    static constexpr const char* DISP_BOLD      = "Bold";
    static constexpr const char* DISP_MEDIUM    = "Medium";
    static constexpr const char* DISP_LIGHT     = "Light";
    static constexpr const char* DISP_THIN      = "Thin";
    static constexpr const char* DISP_NUM       = "Regular";
    static constexpr const char* BODY_BOOK      = "Regular";   // Inter Book -> Inter Regular
    static constexpr const char* BODY_DEMI      = "Medium";    // Demi -> Medium
    static constexpr const char* BODY_BOLD_S    = "Bold";
    static constexpr const char* BODY_LIGHT_S   = "Light";
    static constexpr const char* BODY_BOOK_IT   = "Italic";
    static constexpr const char* BODY_DEMI_IT   = "Medium Italic";

    // ── CSS font-family chains (for QSS stylesheets) ──
    // Use just the family name; Qt picks the default weight.
    // For weight control in CSS: font-weight: 300/400/500/600/700
    // no-tofu fallback tail: symbols -> math -> emoji -> CJK -> syllabics.
    // Proven 447/447 corpus glyph coverage; all stock Windows 11 fonts.
#define ARM_FF "'Segoe UI Symbol', 'Cambria Math', 'Segoe UI Emoji', 'Microsoft YaHei', 'Gadugi'"
    static constexpr const char* TITLE_CHAIN    = "'Cinzel', 'Georgia', " ARM_FF ", serif";
    static constexpr const char* ALCH_CHAIN     = "'Cinzel', 'Georgia', " ARM_FF ", serif";   // was Cinzel (Arepo, print-only)
    static constexpr const char* DISPLAY_CHAIN  = "'Inter', 'Segoe UI', " ARM_FF ", sans-serif";
    static constexpr const char* BODY_CHAIN     = "'Inter', 'Segoe UI', " ARM_FF ", sans-serif";
    static constexpr const char* LIGHT_CHAIN    = "'Inter', 'Segoe UI Light', " ARM_FF ", sans-serif";
    static constexpr const char* SC_CHAIN       = "'Inter', 'Segoe UI', " ARM_FF ", sans-serif";
    static constexpr const char* NUM_CHAIN      = "'Inter', " ARM_FF ", sans-serif";
    static constexpr const char* MONO_CHAIN     = "'JetBrains Mono', 'Consolas', " ARM_FF ", monospace";
#undef ARM_FF
};

// -- Tensor Symbol (1x0 glyph) --
// SVG-rendered circle + rotated cross. Pixel-perfect at any size.
// filled=false: outline only (open tensor)
// filled=true: filled circle with cross knocked out (solid tensor)
QPixmap tensorSymbol(int size, const QColor& color, bool filled = false);

// -- Alchemical Glyphs (Magnum Opus stages, hand-painted via QPainter) --
// Curated subset of the alchemical Unicode block, drawn as QPainterPath
// primitives so they render identically across font fallbacks. Use for
// semantic action labels (refresh / reset / clear / export).
//
// Authority: Liber Alchymiae (ANIMA/TOOLS/SKOPEIN/liber_alchymiae.py)
//   Separation   -- the filter that splits the impure from the pure
//   Calcination  -- fire reduces all matter to its base ash
//   Dissolution  -- water dissolves the fixed into the volatile
//   Coagulation  -- the final stage; ash + spirit fixed into gold (Sol)
enum class AlchemicalSymbol {
    Distill,      // 🝠 alembic -- flask with curved condenser spout (refresh / refine)
    Crucible,     // 🝥 ceramic vessel -- the cup the Work returns to (reset / start over)
    Nigredo,      // 🜏 the Blackening -- solid filled descent (clear / void)
    Lapis,        // 🝒 squared circle -- Lapis Philosophorum (output / completed Work)
};
QPixmap alchemicalGlyph(AlchemicalSymbol sym, int size, const QColor& color);

// Raw SVG string for the open tensor (for embedding in other contexts)
const char* tensorSvg();

// Pre-rendered QIcon with standard .ico sizes (16, 24, 32, 48, 64, 128, 256)
// for use as window icon, tray icon, etc. Cached after first call.
QIcon tensorIcon(const QColor& color);

// Named desktop icon: explicit ARMISTICE_ICON, executable basename, argentum.
// Call after QApplication construction; an optional window gets the same icon.
QString applicationIconPath();
void applyApplicationIcon(QWidget* window = nullptr);

// -- Stylesheet Generators --
QString hudCss(const QColor& accent);
QString legendCss(const QColor& accent);
QString mainWindowCss();
QString scrollBarCss();    /* living wood scrollbar -- all apps */
/* Primary action: neutral brushed metal inspired by PANOPTICON cards.
 * Cached deterministic texture, restrained identity edge, one-pixel states. */
QString buttonCss(const QColor& accent, const QString& selector = "QPushButton");

/* The canonical fleet QSlider stylesheet — one polished accent-tinted slider
 * for every app (4px rounded groove, 14px dark-core handle with a 2px accent
 * ring, sheened filled track). Apps must use this instead of hand-rolling
 * QSlider::* CSS so the fleet's sliders stay consistent. accent = identity. */
QString sliderCss(const QColor& accent);

enum class LabelRole { Body, MonoStat, Caption };
QString labelCss(LabelRole role, const QColor& color, int pixels = 11,
                 int weight = 700, double tracking = 2.0);

enum class SegmentStyle { Outline, Tinted };
QString segmentedButtonCss(const QColor& accent, const QString& focus, bool primary,
                           SegmentStyle style = SegmentStyle::Outline);


/* Canonical fleet QLineEdit. inputCss = transparent underlined param-value input
 * (value shown in the identity accent; pairs with sliderCss rows). textFieldCss
 * = boxed text field (SERAPH ground, accent focus border). Use these instead of
 * hand-rolled QLineEdit CSS so inputs match fleet-wide. accent = identity. */
QString inputCss(const QColor& accent);
QString textFieldCss(const QColor& accent);

/* MEDIUM-WEIGHT action button — the third tier of the canonical button
 * hierarchy. Sits between the brushed-metal buttonCss and the flat
 * chipCss selector. Modeled on Aranea's "SPIN SILK" / "SECURE PNG"
 * pattern: solid SERAPH ground (no gradient), 1-px EIGENGRAU border,
 * accent-colored hover that shifts both the bg AND the label, ~7×14 px
 * padding. Reads as "this is an action, but not the primary action."
 *
 * Three-tier hierarchy:
 *   buttonCss          — PRIMARY action, brushed metal, restrained depth
 *                        (LOAD MODELS, RESET TO SACRED, RE-INDEX VAULT)
 *   secondaryButtonCss — SECONDARY action, flat solid bg, color-shift
 *                        hover (SPIN SILK, SECURE PNG, REGEN, EDIT)
 *   chipCss            — SELECTOR / FILTER / MODE, flat checkable
 *                        (FLEET/GRID/STAR, FERRUM/ANIMA, pillar filters)
 *
 * Pick by VERB:
 *   buttonCss          — "SUBMIT", "EXPORT", "BACK", "OPEN", "RE-INDEX"
 *   secondaryButtonCss — secondary actions in panes / cards / footers
 *   chipCss            — toggles, filters, mode pickers (checkable=true) */
QString secondaryButtonCss(const QColor& accent, const QString& selector = "QPushButton");
/* GHOST tertiary action -- bleeding-edge minimal chrome. Borderless flat
 * rest state (text-only); on hover an accent-tinted background fades in
 * and the label brightens. Use for stacked-secondary action lists where
 * even secondaryButtonCss's borders read as too much chrome (Oracle's
 * REFRESH/RESET/CLEAR/EXPORT footer is the canonical case). Combine
 * with QPushButton::setIcon(alchemicalGlyph(...)) for semantic glyph
 * iconography. Each instance carries its OWN accent so the four buttons
 * in a list can each light up a different color on hover -- the
 * label's intent is conveyed by the color reveal, not by sustained
 * visual noise. */
QString ghostButtonCss(const QColor& accent, const QString& selector = "QPushButton");
/* FLAT OUTLINE action — the UTILIS flat-mode button. Strokes-only, non-
 * dimensional: transparent rest, a 1px accent-at-35% hairline border and
 * accent label; hover fills accent-at-10% and firms the border; pressed
 * deepens the tint. Carries its OWN accent so a flat panel can pair an
 * argent RESCAN with a VENENUM LAUNCH and a VISCERA STOP — the semantic
 * color IS the button's meaning, on an otherwise colorless chrome. */
QString flatButtonCss(const QColor& accent, const QString& selector = "QPushButton");
/* Canonical SELECTOR / FILTER / MODE chip — the compact checkable style
 * used in Asterion's sidebar (MODE: FLEET/GRID/STAR, PILLAR filters) and
 * tab bars (FERRUM/ANIMA). Flatter than buttonCss's brushed-metal action
 * treatment: STYGIAN ground, ASPHODEL label, EIGENGRAU border, accent
 * :checked state. */
QString chipCss(const QColor& accent, const QString& selector = "QPushButton");
/* GHOST CHIP — the marriage of ghostButtonCss + chipCss. Reads as a clean
 * Oracle-style ghost at rest (no border, transparent bg, dim CINIS label),
 * lights up like a ghost on hover (low-alpha accent tint + brighter label),
 * but commits to a checkable selector affordance: :checked draws a 1.5-px
 * accent border RING + accent label, with the bg still transparent (no
 * fill-inversion). Use this for vertically-stacked filter / mode / pillar
 * selectors where chipCss's heavy fill-inversion reads as too noisy.
 * Centered text by default (selector vibe); pair with setIcon for an
 * optional left-leading glyph. */
QString ghostChipCss(const QColor& accent, const QString& selector = "QPushButton");
/* TIGHT chip — denser variant of chipCss for stacked rows of small
 * actions (Oracle's REFRESH/RESET/CLEAR/EXPORT footer, future
 * sidebar action strips). Tighter padding, smaller font, mono family.
 * Use when 3-5 short labels need to share a row inside a 320-340px
 * sidebar without the stretched-bar feel of full-width buttonCss. */
QString narrowChipCss(const QColor& accent, const QString& selector = "QPushButton");
QString mundaneCss();      /* global scrollbar, tooltip, slider, line edit, combobox */

/* GRAVE MARKUP (2026-06-12): render backtick code in chat bubbles.
 * Input is RAW model/user text; the WHOLE string is HTML-escaped first
 * (the twins' bubbles were PlainText precisely to dodge injection —
 * this keeps that guarantee), then ```fenced blocks``` become styled
 * <pre> panels (optional language tag shown as a dim caption) and
 * inline `spans` become <code> chips. Newlines outside <pre> become
 * <br>. Returns rich text for QLabel{Qt::RichText}. Call only when
 * the text actually contains a backtick; stream plain, finalize rich. */
QString graveMarkup(const QString& rawText, const QColor& accent);

}  // namespace Armistice

#endif // ARMISTICE_THEME_H
