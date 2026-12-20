/*
 * ARMISTICE THEME -- Implementation
 */

#include "armistice/armistice_startup_trace.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_paths.h"
#include <QImage>
#include <QDir>
#include <QApplication>
#include <QFileInfo>
#include <QWidget>
#include <QHash>
#include <QRegularExpression>
#include <QIcon>
#include <QMutex>
#include <QMutexLocker>
#include <QStringList>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QPixmap>
#include <QSvgRenderer>
#include <QFontDatabase>
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Armistice {

QString applicationIconPath() {
    const QString overridePath = QString::fromUtf8(qgetenv("ARMISTICE_ICON"));
    if (!overridePath.isEmpty() && QFileInfo(overridePath).isFile())
        return overridePath;

    const QString directory = Paths::projectPath(QStringLiteral("FERRUM/CORE/ico"));
    if (directory.isEmpty()) return {};
    const QDir icons(directory);
    const QString name = QFileInfo(QCoreApplication::applicationFilePath()).completeBaseName().toLower();
    const QString named = icons.filePath(name + QStringLiteral(".ico"));
    if (QFileInfo(named).isFile()) return named;
    const QString fallback = icons.filePath(QStringLiteral("argentum.ico"));
    return QFileInfo(fallback).isFile() ? fallback : QString();
}

static QIcon embeddedAppIcon() {
    QIcon icon;
#ifdef Q_OS_WIN
    // armistice_app_icon.cmake emits a numeric GROUP_ICON with ID 1.
    for (int size : {16, 24, 32, 48, 64, 128, 256}) {
        HICON handle = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),
            MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
        if (!handle) continue;
        const QImage image = QImage::fromHICON(handle);
        DestroyIcon(handle);
        if (!image.isNull()) icon.addPixmap(QPixmap::fromImage(image));
    }
#endif
    return icon;
}

void applyApplicationIcon(QWidget* window) {
    const QString path = applicationIconPath();
    QIcon icon;
    if (!path.isEmpty()) icon = QIcon(path);
    if (icon.isNull() || icon.pixmap(32).isNull()) icon = embeddedAppIcon();
    if (icon.isNull()) return;
    if (qApp)
        qApp->setWindowIcon(icon);
    if (window)
        window->setWindowIcon(icon);
}

void loadBundledFonts() {
    static bool done = false;
    if (done) return;
    done = true;
    markStartupPhase(QStringLiteral("fonts_begin"));
    for (const char* f : {
        ":/armistice/fonts/Inter_400Regular.ttf",
        ":/armistice/fonts/Inter_500Medium.ttf",
        ":/armistice/fonts/Inter_600SemiBold.ttf",
        ":/armistice/fonts/Inter_700Bold.ttf",
        ":/armistice/fonts/Inter_800ExtraBold.ttf",
        ":/armistice/fonts/Inter_900Black.ttf",
        ":/armistice/fonts/Cinzel_700Bold.ttf",
        ":/armistice/fonts/JetBrainsMono_400Regular.ttf",
    }) {
        const int id = QFontDatabase::addApplicationFont(QString::fromLatin1(f));
        if (id < 0) qWarning("Could not register bundled font %s", f);
    }
    markStartupPhase(QStringLiteral("fonts_ready"));
}

// -- Palette --
QColor Palette::STYGIAN   = QColor("#050404");
QColor Palette::EIGENGRAU = QColor("#16161D");
QColor Palette::SERAPH    = QColor("#110C11");
QColor Palette::ASPHODEL  = QColor("#C9BCC9");
QColor Palette::PRUINA    = QColor("#D1C4D1");
QColor Palette::CINIS     = QColor("#888088");
QColor Palette::ARGENT    = QColor("#D8DDE6");
QColor Palette::VENENUM   = QColor("#5AE67E");
QColor Palette::SULFUR    = QColor("#7EE65A");
QColor Palette::FORNAX    = QColor("#E67E5A");
QColor Palette::VISCERA   = QColor("#E65A7E");
QColor Palette::ARCANUM   = QColor("#7E5AE6");
QColor Palette::FULMEN    = QColor("#5A7EE6");
QColor Palette::SERUM     = QColor("#9CF0B1");
QColor Palette::RESINA    = QColor("#B1F09C");
QColor Palette::ARGILLA   = QColor("#F0B19C");
QColor Palette::CARO      = QColor("#F09CB1");
QColor Palette::AETHER    = QColor("#B19CF0");
QColor Palette::STASIS    = QColor("#9CB1F0");
QColor Palette::OPHANIM   = QColor("#E6C25A");
QColor Palette::LUMEN     = QColor("#FCFDBF");
QColor Palette::HALCYON   = QColor("#7EF7FB");
QColor Palette::RUBEDO    = QColor("#FF1106");
QColor Palette::ACHERON   = QColor("#2D3F73");
QColor Palette::LETHE     = QColor("#2D733F");
QColor Palette::NYX       = QColor("#3F2D73");
QColor Palette::OBOLUS    = QColor("#464B50");
QColor Palette::COCYTUS   = QColor("#06051A");

const QMap<QString, QColor>& Palette::map() {
    static QMap<QString, QColor> m = {
        {"STYGIAN", STYGIAN}, {"EIGENGRAU", EIGENGRAU}, {"SERAPH", SERAPH},
        {"ASPHODEL", ASPHODEL}, {"PRUINA", PRUINA}, {"CINIS", CINIS},
        {"ARGENT", ARGENT}, {"VENENUM", VENENUM}, {"SULFUR", SULFUR},
        {"FORNAX", FORNAX}, {"VISCERA", VISCERA}, {"ARCANUM", ARCANUM},
        {"FULMEN", FULMEN}, {"SERUM", SERUM}, {"RESINA", RESINA},
        {"ARGILLA", ARGILLA}, {"CARO", CARO}, {"AETHER", AETHER},
        {"STASIS", STASIS}, {"OPHANIM", OPHANIM}, {"LUMEN", LUMEN},
        {"HALCYON", HALCYON},
        {"RUBEDO", RUBEDO}, {"ACHERON", ACHERON}, {"LETHE", LETHE},
        {"NYX", NYX}, {"OBOLUS", OBOLUS}, {"COCYTUS", COCYTUS},
    };
    return m;
}

// -- Theme --
QColor Theme::BG_VOID  = QColor("#050404");
QColor Theme::PAPER    = QColor("#110C11");
QColor Theme::TEXT     = QColor("#D1C4D1");
QColor Theme::DIM      = QColor("#888088");
QColor Theme::BORDER   = QColor("#333333");
QColor Theme::HI       = QColor("#FFFFFF");
QColor Theme::INFO     = QColor("#888088");
QColor Theme::ALERT    = QColor("#FF1106");
QColor Theme::ACCENT   = QColor("#5A7EE6");
QColor Theme::ACCENT_2 = QColor("#E65A7E");

// -- Color Utilities --
int luminance(const QColor& c) {
    return static_cast<int>(0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue());
}

QColor blend(const QColor& a, const QColor& b, double t) {
    /* Round-to-nearest instead of truncating — matches Python parity
       and avoids the systematic 1-LSB darken on every blended color. */
    return QColor(
        qBound(0, (int)(a.red()   + (b.red()   - a.red())   * t + 0.5), 255),
        qBound(0, (int)(a.green() + (b.green() - a.green()) * t + 0.5), 255),
        qBound(0, (int)(a.blue()  + (b.blue()  - a.blue())  * t + 0.5), 255)
    );
}

QString toHex(const QColor& c) {
    return c.name(QColor::HexRgb);
}

double relativeLuminance(const QColor& c) {
    auto linearize = [](double v) -> double {
        return (v <= 0.04045) ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    double rl = linearize(c.redF());
    double gl = linearize(c.greenF());
    double bl = linearize(c.blueF());
    return 0.2126 * rl + 0.7152 * gl + 0.0722 * bl;
}

QString ensureContrast(const QColor& fg, const QColor& bg, double minRatio) {
    double lFg = relativeLuminance(fg);
    double lBg = relativeLuminance(bg);
    double lighter = std::max(lFg, lBg);
    double darker  = std::min(lFg, lBg);
    double ratio = (lighter + 0.05) / (darker + 0.05);
    if (ratio >= minRatio) return toHex(fg);

    double lText = relativeLuminance(Theme::TEXT);
    double lVoid = relativeLuminance(Theme::BG_VOID);
    double rText = (std::max(lText, lBg) + 0.05) / (std::min(lText, lBg) + 0.05);
    double rVoid = (std::max(lVoid, lBg) + 0.05) / (std::min(lVoid, lBg) + 0.05);
    return (rText > rVoid) ? toHex(Theme::TEXT) : toHex(Theme::BG_VOID);
}

Patina identityPatina(const QColor& c1) {
    float h, s, l;
    c1.getHslF(&h, &s, &l);
    if (s < 0.05f || l < 0.03f)
        return {QColor("#2D4A2D"), QColor("#4A7E4A"), QColor("#1A2E1A")};
    return {
        QColor::fromHslF(h, 0.25f, 0.23f),
        QColor::fromHslF(h, 0.25f, 0.39f),
        QColor::fromHslF(h, 0.25f, 0.14f)
    };
}

// ── EXPANSION Palette ──────────────────────────────────────────────────
// 45 computed colors from canonical parents via linear blending.
// Exact port of armistice_theme.py _build_expansion().

static QMap<QString, QColor> buildExpansion() {
    auto b = blend;
    auto S = Palette::STYGIAN, E = Palette::EIGENGRAU, SR = Palette::SERAPH;
    auto A = Palette::ACHERON, N = Palette::NYX, L = Palette::LETHE;
    auto O = Palette::OBOLUS, CC = Palette::COCYTUS;
    auto VE = Palette::VENENUM, SU = Palette::SULFUR, FO = Palette::FORNAX;
    auto VI = Palette::VISCERA, AR = Palette::ARCANUM, FU = Palette::FULMEN;
    auto OP = Palette::OPHANIM, RU = Palette::RUBEDO, LU = Palette::LUMEN;
    auto PR = Palette::PRUINA, CI = Palette::CINIS, AG = Palette::ARGENT;

    QMap<QString, QColor> C;
    // I. MATERIA PRIMA
    C["VELUM"]     = b(S, A, 0.08);
    C["ABYSSUS"]   = b(S, A, 0.15);
    C["UMBRA"]     = b(S, N, 0.20);
    C["PROFUNDUS"] = b(S, N, 0.30);
    C["FILUM"]     = b(S, O, 0.15);
    C["NERVUS"]    = b(S, O, 0.30);
    C["CALAMUS"]   = b(CI, PR, 0.40);
    C["AURUM_DIM"] = b(CI, OP, 0.15);
    // II. MATERIA VIVA
    C["CORTEX"]    = b(S, FO, 0.10);
    C["LIGNUM"]    = b(S, FO, 0.15);
    C["MUSCA"]     = b(S, VE, 0.10);
    C["LICHEN"]    = b(S, SU, 0.10);
    QColor kin[] = {VE, SU, FO, VI, AR, FU};
    const char* kinN[] = {"VENENUM","SULFUR","FORNAX","VISCERA","ARCANUM","FULMEN"};
    for (int i = 0; i < 6; ++i)
        C[QString("ANIMA_%1").arg(kinN[i])] = b(SR, kin[i], 0.15);
    // III. IGNIS
    for (int i = 0; i < 6; ++i)
        C[QString("EMBER_%1").arg(kinN[i])] = b(S, kin[i], 0.12);
    C["CINNABAR"]     = b(S, RU, 0.08);
    C["FERRUM"]       = b(S, RU, 0.15);
    C["CALX_RUBEDO"]  = b(S, RU, 0.25);
    C["STYX_ACHERON"] = b(S, A, 0.08);
    C["STYX_NYX"]     = b(S, N, 0.08);
    C["STYX_LETHE"]   = b(S, L, 0.08);
    // IV. OPUS MAGNUM
    C["ALBEDO"]       = b(E, AG, 0.25);
    C["CITRINITAS"]   = b(E, OP, 0.15);
    C["PATINA"]       = b(SR, OP, 0.20);
    C["CHRYSOS"]      = b(E, OP, 0.30);
    C["AURUM_IGNIS"]  = b(OP, RU, 0.20);
    C["AURUM_LENIS"]  = b(OP, LU, 0.40);
    C["GLACIES"]      = b(S, CC, 0.25);
    C["CRYO_ACHERON"] = b(CC, A, 0.20);
    C["CRYO_NYX"]     = b(CC, N, 0.20);
    // V. CONIUNCTIO (sacred marriages)
    const char* nupN[] = {"VIRIDIS","AURANTIA","ROSEA","PURPUREA","INDICUM","CAERULEA"};
    for (int i = 0; i < 6; ++i)
        C[QString("NUPTIAE_%1").arg(nupN[i])] = b(kin[i], kin[(i+1)%6], 0.50);
    return C;
}

const QMap<QString, QColor>& Expansion::map() {
    static const QMap<QString, QColor> m = buildExpansion();
    return m;
}

QColor Expansion::get(const QString& name) {
    auto it = map().find(name);
    return (it != map().end()) ? it.value() : Palette::STYGIAN;
}

QColor Expansion::VELUM()       { return get("VELUM"); }
QColor Expansion::ABYSSUS()     { return get("ABYSSUS"); }
QColor Expansion::UMBRA()       { return get("UMBRA"); }
QColor Expansion::PROFUNDUS()   { return get("PROFUNDUS"); }
QColor Expansion::FILUM()       { return get("FILUM"); }
QColor Expansion::NERVUS()      { return get("NERVUS"); }
QColor Expansion::CORTEX()      { return get("CORTEX"); }
QColor Expansion::LIGNUM()      { return get("LIGNUM"); }
QColor Expansion::MUSCA()       { return get("MUSCA"); }
QColor Expansion::LICHEN()      { return get("LICHEN"); }
QColor Expansion::CALAMUS()     { return get("CALAMUS"); }
QColor Expansion::AURUM_DIM()   { return get("AURUM_DIM"); }
QColor Expansion::FERRUM()      { return get("FERRUM"); }
QColor Expansion::CALX_RUBEDO() { return get("CALX_RUBEDO"); }

// -- Stylesheet Generators --
// ── Tensor Symbol (the 1x0 glyph, painted) ────────────────────────────

// ── Tensor SVG (vector source of truth) ────────────────────────────────
// The circle radius is 40% of viewbox, cross arms at 45deg to circle edge.
// stroke-linecap: round gives clean endpoints at all sizes.

static QByteArray buildTensorSvg(const QColor& color, bool filled)
{
    QString hex = toHex(color);
    // Viewbox 100x100, centered at 50,50. Circle r=40, cross at ±28.28 (40*cos45)
    if (filled) {
        // Filled circle with cross cut out via mask
        return QString(
            "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
            "<defs><mask id='m'><rect width='100' height='100' fill='white'/>"
            "<line x1='21.7' y1='21.7' x2='78.3' y2='78.3' stroke='black' "
            "stroke-width='8' stroke-linecap='round'/>"
            "<line x1='78.3' y1='21.7' x2='21.7' y2='78.3' stroke='black' "
            "stroke-width='8' stroke-linecap='round'/>"
            "</mask></defs>"
            "<circle cx='50' cy='50' r='40' fill='%1' mask='url(#m)'/>"
            "</svg>").arg(hex).toUtf8();
    } else {
        return QString(
            "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
            "<circle cx='50' cy='50' r='40' fill='none' stroke='%1' "
            "stroke-width='7'/>"
            "<line x1='21.7' y1='21.7' x2='78.3' y2='78.3' stroke='%1' "
            "stroke-width='5.5' stroke-linecap='round'/>"
            "<line x1='78.3' y1='21.7' x2='21.7' y2='78.3' stroke='%1' "
            "stroke-width='5.5' stroke-linecap='round'/>"
            "</svg>").arg(hex).toUtf8();
    }
}

const char* tensorSvg() {
    /* Returns the canonical open tensor SVG template (DIM colored).

       Function-local Meyers singleton — the lazy initializer reads
       Theme::DIM (a non-const static QColor in this same TU) on first
       call rather than during static-init order, eliminating the
       cross-TU init-order risk that an earlier file's global ctor
       could have triggered before Theme::DIM was constructed. */
    static const QByteArray svg = buildTensorSvg(Theme::DIM, false);
    return svg.constData();
}

QPixmap tensorSymbol(int size, const QColor& color, bool filled) {
    QByteArray svg = buildTensorSvg(color, filled);
    QSvgRenderer renderer(svg);
    QPixmap pix(size, size);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    renderer.render(&p);
    p.end();
    return pix;
}

QPixmap alchemicalGlyph(AlchemicalSymbol sym, int size, const QColor& color) {
    /* Hand-painted Magnum Opus glyphs. Drawn as QPainterPath primitives
     * (no font-fallback risk, no SVG round-trip cost). Each glyph is
     * inscribed in an 80% sub-square so it has visual breathing room
     * even when laid out tight against text. Stroke width scales with
     * size so the glyph stays readable from 14 px through 64 px+. */
    QPixmap pix(size, size);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);

    const qreal pad      = size * 0.10;
    const qreal s        = size - 2 * pad;        // inscribed-square edge
    const qreal cx       = size / 2.0;
    const qreal cy       = size / 2.0;
    const qreal stroke   = qMax(qreal(1.25), size / 14.0);

    QPen pen(color);
    pen.setWidthF(stroke);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (sym) {
        case AlchemicalSymbol::Distill: {
            /* 🝠 ALEMBIC -- a small flask with a curved condenser spout.
             * The classical distillation apparatus. Flask body is a
             * circle; the spout arcs up out of the neck and curves down
             * to the right (where the distillate drops). Reads as
             * "process, refine, distill the corpus." */
            qreal r = s * 0.30;
            qreal flaskCy = cy + s * 0.12;
            // Flask body
            p.drawEllipse(QPointF(cx - s * 0.05, flaskCy), r, r);
            // Neck (vertical line from top of flask)
            qreal neckTopY = flaskCy - r - s * 0.08;
            p.drawLine(QPointF(cx - s * 0.05, flaskCy - r),
                       QPointF(cx - s * 0.05, neckTopY));
            // Condenser spout: arc from top of neck, up-and-over to the right
            QPainterPath spout;
            spout.moveTo(cx - s * 0.05, neckTopY);
            spout.cubicTo(QPointF(cx - s * 0.05, neckTopY - s * 0.18),
                          QPointF(cx + s * 0.30, neckTopY - s * 0.10),
                          QPointF(cx + s * 0.32, flaskCy - s * 0.05));
            p.drawPath(spout);
            // Single drip mark below spout end
            p.setBrush(color);
            p.drawEllipse(QPointF(cx + s * 0.32, flaskCy + s * 0.05),
                          stroke * 0.6, stroke * 0.6);
            p.setBrush(Qt::NoBrush);
            break;
        }
        case AlchemicalSymbol::Crucible: {
            /* 🝥 CRUCIBLE -- the ceramic vessel. Trapezoidal cup, wider
             * at the rim, tapering toward a flat base; two short feet
             * lift it off the surface for the flame. This is the cup
             * the Work always returns to: reset to base. */
            qreal halfTop  = s * 0.45;
            qreal halfBot  = s * 0.28;
            qreal topY     = cy - s * 0.30;
            qreal botY     = cy + s * 0.28;
            QPolygonF cup;
            cup << QPointF(cx - halfTop, topY)
                << QPointF(cx + halfTop, topY)
                << QPointF(cx + halfBot, botY)
                << QPointF(cx - halfBot, botY);
            p.drawPolygon(cup);
            // Two small feet
            qreal footY  = botY + s * 0.12;
            qreal footHW = s * 0.04;
            p.drawLine(QPointF(cx - halfBot * 0.55 - footHW, botY),
                       QPointF(cx - halfBot * 0.55 - footHW, footY));
            p.drawLine(QPointF(cx + halfBot * 0.55 + footHW, botY),
                       QPointF(cx + halfBot * 0.55 + footHW, footY));
            // Inner contents level-mark (subtle interior line)
            qreal levelY = topY + (botY - topY) * 0.28;
            qreal levelHW = halfTop * 0.65;
            p.drawLine(QPointF(cx - levelHW, levelY),
                       QPointF(cx + levelHW, levelY));
            break;
        }
        case AlchemicalSymbol::Nigredo: {
            /* 🜏 NIGREDO / BLACK SULFUR -- The Blackening. Solid filled
             * descent triangle (no outline, no internal cross-bar).
             * Distinct from the title bar's WATER glyph (outlined ▽)
             * because this one is FILLED -- "the void that takes." */
            qreal half = s / 2.0;
            QPolygonF tri;
            tri << QPointF(cx - half, cy - half * 0.85)
                << QPointF(cx + half, cy - half * 0.85)
                << QPointF(cx,        cy + half * 0.85);
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawPolygon(tri);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            // Tiny "ash mark" -- a single horizontal line below the
            // triangle's base, the residue left behind. Honors the
            // Putrefaction-into-ash variant of the Nigredo glyph.
            qreal ashY  = cy - half * 0.85 - stroke * 1.5;
            qreal ashHW = half * 0.60;
            p.drawLine(QPointF(cx - ashHW, ashY), QPointF(cx + ashHW, ashY));
            break;
        }
        case AlchemicalSymbol::Lapis: {
            /* 🝒 LAPIS PHILOSOPHORUM -- the squared circle. The classical
             * Stone glyph: heaven (circle) reconciled with earth
             * (square), the impossible reconciliation made fixed. A
             * small dot at center marks the perfected center, the gold
             * point. This reads as "the completed Work output." */
            qreal sq  = s * 0.46;
            QRectF squareRect(cx - sq, cy - sq, 2 * sq, 2 * sq);
            p.drawRect(squareRect);
            qreal cr = sq * 0.78;
            p.drawEllipse(QPointF(cx, cy), cr, cr);
            // Small filled center dot -- the gold point
            qreal dotR = cr * 0.18;
            p.setBrush(color);
            p.drawEllipse(QPointF(cx, cy), dotR, dotR);
            p.setBrush(Qt::NoBrush);
            break;
        }
    }
    p.end();
    return pix;
}

QIcon tensorIcon(const QColor& color) {
    // Render the tensor symbol inside an Eigengrau disc. Proportions
    // match the Cosmo Glyph PostScript reference: disc at ~90% of
    // canvas, glyph at ~70%, subtle border ring.
    QIcon icon;
    for (int sz : {16, 24, 32, 48, 64, 128, 256}) {
        QPixmap pix(sz, sz);
        pix.fill(Qt::transparent);
        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing);
        // Eigengrau disc (90% of canvas, matching cosmo_glyph.ps r=230/256)
        double cx = sz / 2.0;
        double discR = sz * 0.45;
        p.setPen(Qt::NoPen);
        p.setBrush(Palette::EIGENGRAU);
        p.drawEllipse(QPointF(cx, cx), discR, discR);
        // Subtle border ring
        p.setPen(QPen(QColor(255, 255, 255, 25), std::max(1.0, sz / 64.0)));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(cx, cx), discR, discR);
        p.end();
        // Tensor glyph at 70% of canvas (matching cosmo_glyph.ps 180/256)
        int glyphSz = int(sz * 0.70);
        QPixmap tensor = tensorSymbol(glyphSz, color, false);
        QPainter p2(&pix);
        p2.setRenderHint(QPainter::SmoothPixmapTransform);
        int offset = (sz - glyphSz) / 2;
        p2.drawPixmap(offset, offset, tensor);
        p2.end();
        icon.addPixmap(pix);
    }
    return icon;
}

QString hudCss(const QColor& accent) {
    // Matches Python armistice_hud_css: translucent dark slab with
    // accent border all around + thicker 3px left accent strip
    return QString(
        "QLabel {"
        "  color: %1;"
        "  font-family: %2;"
        "  font-size: 14px;"
        "  background: rgba(5, 4, 4, 216);"
        "  padding: 8px 12px;"
        "  border: 1px solid %1;"
        "  border-left: 3px solid %1;"
        "  border-radius: 0px;"
        "}"
    ).arg(toHex(accent), Fonts::MONO_CHAIN);
}

QString legendCss(const QColor& accent) {
    return QString(
        "QLabel {"
        "  color: %1;"
        "  font-family: %2;"
        "  font-size: 10px;"
        "  letter-spacing: 1px;"
        "  background: rgba(5, 4, 4, 216);"
        "  border-top: 1px solid %3;"
        "  padding: 6px 12px;"
        "}"
    ).arg(toHex(Theme::DIM), Fonts::MONO_CHAIN, toHex(accent));
}

QString mainWindowCss() {
    return QString(
        "QMainWindow { background-color: %1; }"
        "QLabel { color: %2; font-family: %3; }"
    ).arg(toHex(Theme::BG_VOID), toHex(Theme::TEXT), Fonts::BODY_CHAIN);
}

QString scrollBarCss() {
    /* Living wood scrollbar -- ebony grain with moss-vine accents.
     * Track: subtle wood grain gradient.
     * Handle: warm CORTEX wood with CINIS highlight on hover.
     * Matches the title bar's living wood aesthetic. */
    return QString(
        /* Vertical */
        "QScrollBar:vertical {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0,"
        "    stop:0 rgba(22,16,13,0.6), stop:0.3 rgba(32,24,20,0.5),"
        "    stop:0.7 rgba(32,24,20,0.5), stop:1 rgba(22,16,13,0.6));"
        "  width: 8px; border: none; margin: 0; }"
        "QScrollBar::handle:vertical {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0,"
        "    stop:0 %1, stop:0.4 %2, stop:0.6 %2, stop:1 %1);"
        "  border-radius: 4px; min-height: 28px;"
        "  border: 1px solid rgba(120,113,120,0.2); }"
        "QScrollBar::handle:vertical:hover {"
        "  background: qlineargradient(x1:0, y1:0, x2:1, y2:0,"
        "    stop:0 %2, stop:0.5 %3, stop:1 %2);"
        "  border: 1px solid rgba(120,113,120,0.4); }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
        /* Horizontal */
        "QScrollBar:horizontal {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
        "    stop:0 rgba(22,16,13,0.6), stop:0.3 rgba(32,24,20,0.5),"
        "    stop:0.7 rgba(32,24,20,0.5), stop:1 rgba(22,16,13,0.6));"
        "  height: 8px; border: none; margin: 0; }"
        "QScrollBar::handle:horizontal {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
        "    stop:0 %1, stop:0.4 %2, stop:0.6 %2, stop:1 %1);"
        "  border-radius: 4px; min-width: 28px;"
        "  border: 1px solid rgba(120,113,120,0.2); }"
        "QScrollBar::handle:horizontal:hover {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
        "    stop:0 %2, stop:0.5 %3, stop:1 %2);"
        "  border: 1px solid rgba(120,113,120,0.4); }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: none; }"
    ).arg(toHex(Palette::OBOLUS), toHex(Palette::CINIS), toHex(Palette::ASPHODEL));
}

static QString brushedButtonGradient(int offset = 0, bool inset = false,
                                     bool subdued = false) {
    // Shared recipe with ANIMA: fixed horizontal brushing under a broad sheen.
    // No images, random state or per-paint texture generation are involved.
    constexpr int grain[] = {-1, 1, 0, -2, 2, 0, 1, -1};
    QStringList stops;
    stops.reserve(65);
    for (int i = 0; i <= 64; ++i) {
        const double position = i / 64.0;
        const double t = inset ? 1.0 - position : position;
        const double sheen = 0.5 * (1.0 - std::abs(2.0 * t - 1.0));
        int level = int(std::floor(25.0 - 2.0 * t + sheen
                                   + 0.35 * grain[i % 8] + offset + 0.5));
        if (subdued)
            level = int(std::floor((level - 4) * 0.8 + 0.5));
        stops.append(QStringLiteral("stop:%1 rgb(%2,%3,%4)")
            .arg(position, 0, 'f', 6).arg(level).arg(level + 1).arg(level + 6));
    }
    return QStringLiteral("qlineargradient(x1:0,y1:0,x2:0,y2:1,%1)")
        .arg(stops.join(QLatin1Char(',')));
}

QString buttonCss(const QColor& accent, const QString& sel) {
    /* Keep generated materials cached by accent and selector. The fixed brush
       texture is generated once, so theme refreshes do not add paint work. */
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = (quint64(accent.rgba()) << 32) ^ quint64(qHash(sel));
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    static const QString rest = brushedButtonGradient();
    static const QString hover = brushedButtonGradient(2);
    static const QString pressed = brushedButtonGradient(-2);
    static const QString disabled = brushedButtonGradient(0, false, true);
    const QString channels = QStringLiteral("%1,%2,%3")
        .arg(accent.red()).arg(accent.green()).arg(accent.blue());
    QStringList disabledSelectors;
    for (const QString& state : {QString(), QStringLiteral(":checked"),
            QStringLiteral(":focus"), QStringLiteral(":checked:focus"),
            QStringLiteral(":hover"), QStringLiteral(":checked:hover"),
            QStringLiteral(":pressed"), QStringLiteral(":checked:pressed")}) {
        disabledSelectors.append(sel + state + QStringLiteral(":disabled"));
    }
    QString css = QString(
        "%1 { color: %2; background: %3;"
        "border: 1px solid rgba(255,255,255,0.12);"
        "border-top: 1px solid rgba(255,255,255,0.15);"
        "border-bottom: 1px solid rgba(255,255,255,0.08);"
        "border-radius: 3px; padding: 11px 20px; min-height: 16px;"
        "font-family: 'Inter','Inter',sans-serif; font-size: 12px;"
        "letter-spacing: 1.8px; }"
        "%1:hover { color: %2; background: %4;"
        "border: 1px solid rgba(%7,0.30);"
        "border-top: 1px solid rgba(255,255,255,0.20);"
        "border-bottom: 1px solid rgba(255,255,255,0.12); }"
        "%1:checked { color: %2; background: %3;"
        "border: 1px solid rgba(%7,0.60); }"
        "%1:checked:hover { background: %4;"
        "border: 1px solid rgba(%7,0.60);"
        "border-top: 1px solid rgba(255,255,255,0.20); }"
        // Focus wins over hover/checked without changing the one-pixel geometry.
        "%1:focus, %1:checked:focus { border: 1px solid rgba(%7,0.80); }"
        "%1:pressed, %1:checked:pressed { color: %2; background: %5;"
        "border: 1px solid rgba(%7,0.55);"
        "border-top: 1px solid rgba(255,255,255,0.10);"
        "border-bottom: 1px solid rgba(255,255,255,0.08); }"
        "%9 { color: %8; background: %6;"
        "border: 1px solid rgba(255,255,255,0.07);"
        "border-top: 1px solid rgba(255,255,255,0.08);"
        "border-bottom: 1px solid rgba(255,255,255,0.05); }"
    ).arg(sel, toHex(Theme::TEXT))
     .arg(rest, hover, pressed, disabled, channels, toHex(Theme::DIM),
          disabledSelectors.join(QStringLiteral(", ")));

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

// ── sliderCss — the canonical fleet QSlider ──────────────────────────────
// One polished, accent-tinted slider for every app. Consistent geometry
// (4px rounded groove, 14px dark-core handle with a 2px identity-accent ring,
// gently-sheened filled track) with the app's own accent as the only variable.
// Apps must use this instead of hand-rolling QSlider::* stylesheets, so the
// fleet's sliders read as one instrument (cf. the sidebar-consistency sweep).
// The handle is a near-void core + accent ring rather than a solid fill, so it
// stays legible against any identity colour. Cached like buttonCss.
QString labelCss(LabelRole role, const QColor& color, int pixels, int weight, double tracking) {
    const bool mono = role == LabelRole::MonoStat;
    QString css = QStringLiteral("font-family:%1;font-size:%2px;color:%3;background:transparent;")
        .arg(QString::fromLatin1(mono ? Fonts::MONO_CHAIN : Fonts::BODY_CHAIN))
        .arg(pixels).arg(toHex(color));
    if (role == LabelRole::Caption)
        css += QStringLiteral("font-weight:%1;letter-spacing:%2px;").arg(weight).arg(tracking);
    if (mono) css += QStringLiteral("border:none;");
    return css;
}

QString segmentedButtonCss(const QColor& accent, const QString& focus, bool primary,
                           SegmentStyle style) {
    const bool tinted = style == SegmentStyle::Tinted;
    const QColor surface = primary ? blend(Palette::SERAPH, accent, tinted ? .13 : .14)
                                   : Palette::SERAPH;
    const QString edge = toHex(blend(Palette::SERAPH, accent, tinted ? .55 : .44));
    return QStringLiteral(
        "QPushButton {font-family:'Inter','Segoe UI';font-size:12px;font-weight:%1;"
        "color:%2;background:%3;border:1px solid %4;border-radius:3px;%10}"
        "QPushButton:hover {background:%5;}"
        "QPushButton:checked {color:%6;%11border-color:%7;}"
        "QPushButton:pressed {background:%8;}"
        "QPushButton:focus {border-color:%9;}")
        .arg(primary ? QStringLiteral("700") : QStringLiteral("600"),
             toHex(Palette::PRUINA), toHex(surface),
             primary ? edge : toHex(Palette::EIGENGRAU),
             toHex(blend(surface, accent, tinted ? .11 : .10)),
             tinted ? ensureContrast(accent, Palette::SERAPH, 4.5) : toHex(accent), edge,
             toHex(blend(surface, accent, tinted ? .21 : .19)), focus)
        .arg(tinted ? QStringLiteral("padding:5px 8px;")
                    : QStringLiteral("letter-spacing:0.25px;padding:5px 10px;"))
        .arg(tinted ? QStringLiteral("background:%1;").arg(toHex(blend(surface, accent, .11)))
                    : QString());
}

QString sliderCss(const QColor& accent) {
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = quint64(accent.rgba());
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    // Dialed-back accent — desaturated toward grey so the fill reads subtle & clean.
    const QString fill = toHex(blend(accent, Palette::CINIS, 0.45));

    QString css = QString(
        // ── A SISTER TO THE SCROLLBAR ──────────────────────────────────────
        // Thin 2px bar; a rounded-SQUARE grip (9x15, r3) in the SAME muted
        // OBOLUS->CINIS grey gradient + faint border as the scrollbar handle,
        // sized taller than the bar so it HANGS OFF either end rather than
        // nesting on it. Identity is dialed back into a desaturated fill only.
        // NB: explicit height on sub/add-page + NO min/max-height on the QSlider
        // (the tall handle drives the widget height) — without both, Qt fattens
        // the sub-page to fill the whole row.
        "QSlider::groove:horizontal { border: none; height: 2px; "
        "  background: %1; border-radius: 1px; }"
        "QSlider::sub-page:horizontal { background: %2; height: 2px; border-radius: 1px; }"
        "QSlider::add-page:horizontal { background: %1; height: 2px; border-radius: 1px; }"
        "QSlider::handle:horizontal { width: 9px; height: 15px; margin: -7px 0; border-radius: 3px; "
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 %1, stop:0.4 %3, stop:0.6 %3, stop:1 %1); "
        "  border: 1px solid rgba(120,113,120,0.25); }"
        "QSlider::handle:horizontal:hover { "
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 %3, stop:0.5 %4, stop:1 %3); "
        "  border: 1px solid rgba(120,113,120,0.45); }"
        "QSlider::handle:horizontal:pressed { "
        "  background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 %3, stop:0.5 %4, stop:1 %3); "
        "  border: 1px solid rgba(120,113,120,0.55); }"
        "QSlider::handle:horizontal:disabled { background: %1; border: 1px solid %1; }"
        "QSlider::sub-page:horizontal:disabled { background: %1; }"
        // vertical mirror
        "QSlider::groove:vertical { border: none; width: 2px; "
        "  background: %1; border-radius: 1px; }"
        "QSlider::sub-page:vertical { background: %2; width: 2px; border-radius: 1px; }"
        "QSlider::add-page:vertical { background: %1; width: 2px; border-radius: 1px; }"
        "QSlider::handle:vertical { width: 15px; height: 9px; margin: 0 -7px; border-radius: 3px; "
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 %1, stop:0.4 %3, stop:0.6 %3, stop:1 %1); "
        "  border: 1px solid rgba(120,113,120,0.25); }"
        "QSlider::handle:vertical:hover { "
        "  background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 %3, stop:0.5 %4, stop:1 %3); "
        "  border: 1px solid rgba(120,113,120,0.45); }"
    ).arg(toHex(Palette::OBOLUS)).arg(fill).arg(toHex(Palette::CINIS)).arg(toHex(Palette::ASPHODEL));

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

// ── inputCss / textFieldCss — the canonical fleet QLineEdit ──────────────
// Two input idioms, both accent-tinted, so every app's fields match:
//   inputCss     = the PARAM VALUE input — transparent, underlined, mono, the
//                  value shown in the identity accent (pairs with sliderCss rows).
//   textFieldCss = a boxed TEXT field — solid SERAPH ground, 1px border, accent
//                  on focus (search boxes, name / stop-sequence editors).
// Apps must use these instead of hand-rolling QLineEdit::* stylesheets.
QString inputCss(const QColor& accent) {
    const QString a = toHex(accent);
    return QString(
        "QLineEdit { background: transparent; color: %1; border: none; "
        "  border-bottom: 1px solid %2; font-family: %4; font-weight: bold; "
        "  font-size: 13px; padding: 3px 2px; selection-background-color: %1; "
        "  selection-color: %3; }"
        "QLineEdit:hover { border-bottom: 1px solid %1; }"
        "QLineEdit:focus { background: %3; border: 1px solid %1; "
        "  border-bottom: 1px solid %1; border-radius: 2px; }"
        "QLineEdit::placeholder { color: %2; }"
    ).arg(a, toHex(Palette::OBOLUS), toHex(Palette::SERAPH), Fonts::MONO_CHAIN);
}

QString textFieldCss(const QColor& accent) {
    return QString(
        "QLineEdit { background: %1; color: %4; border: 1px solid %2; "
        "  border-radius: 2px; padding: 4px 8px; font-family: %5; font-size: 12px; "
        "  selection-background-color: %3; selection-color: %1; }"
        "QLineEdit:hover { border: 1px solid %3; }"
        "QLineEdit:focus { background: %1; border: 1px solid %3; }"
        "QLineEdit::placeholder { color: %2; }"
    ).arg(toHex(Palette::SERAPH), toHex(Palette::OBOLUS),
          toHex(accent), toHex(Theme::TEXT), Fonts::MONO_CHAIN);
}

QString ghostButtonCss(const QColor& accent, const QString& sel) {
    /* Tertiary GHOST action -- borderless flat rest, hover reveals the
     * accent. Use for stacked secondaries where chrome should disappear
     * until interaction. Pair with setIcon(alchemicalGlyph(...)) so the
     * label gets a semantic glyph leading-mark. */
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = (quint64(accent.rgba()) << 32) ^ quint64(qHash(sel));
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    /* Hover bg = accent at low alpha so the surface tint appears without
     * burning the label. We bake an explicit rgba so the value stays
     * stable across :hover transitions in Qt's stylesheet engine. */
    int ar = accent.red(), ag = accent.green(), ab = accent.blue();
    /* Rest backdrop = SERAPH at 33% alpha (bumped from 13% on 2026-05-10
     * -- the chips read as ghosts at 13% on the STYGIAN sidebars and
     * needed more presence). Gives the otherwise-bare ghost a clear
     * card silhouette so the button reads as a button at rest, not
     * floating text. On a SERAPH parent the overlay is invisible (no
     * contrast) -- accepted, since ghost buttons live almost
     * exclusively in STYGIAN sidebars. */
    int sr = Palette::SERAPH.red(),
        sg = Palette::SERAPH.green(),
        sb = Palette::SERAPH.blue();

    /* Border reserved transparent + padding dropped 1px each side so the
       :focus ring appears without shifting geometry (total box identical
       to the old border-none 8/12 padding). */
    QString css = QString(
        "%1 { color: %2; background: rgba(%8,%9,%10,84); "
        "  border: 1px solid transparent; border-radius: 3px; "
        "  padding: 7px 11px; text-align: left; "
        "  font-family: 'Inter','Inter','Segoe UI'; "
        "  font-size: 11px; font-weight: 600; letter-spacing: 1.5px; }"
        "%1:focus { border: 1px solid rgba(%3,%4,%5,140); }"
        "%1:hover { background: rgba(%3,%4,%5,30); color: %6; }"
        "%1:pressed { background: rgba(%3,%4,%5,55); }"
        "%1:disabled { color: %7; background: rgba(%8,%9,%10,18); "
        "  border: 1px solid transparent; }"
    ).arg(sel,
          toHex(Palette::CINIS),       // %2 rest text -- dim
          QString::number(ar), QString::number(ag), QString::number(ab),  // %3..%5
          toHex(Palette::PRUINA),      // %6 hover text -- bright
          toHex(Palette::OBOLUS),      // %7 disabled
          QString::number(sr), QString::number(sg), QString::number(sb)); // %8..%10

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

QString secondaryButtonCss(const QColor& accent, const QString& sel) {
    /* Medium-tier action button -- third in the canonical hierarchy
     * between buttonCss (brushed-metal primary) and chipCss (flat selector).
     * Modeled on Aranea's "SPIN SILK" pattern: solid SERAPH ground,
     * 1-px EIGENGRAU border, color-shift hover (accent bg + dark label).
     * Use for SECONDARY actions inside panes / cards / footers where a
     * full buttonCss would visually dominate. Cached like the others. */
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = (quint64(accent.rgba()) << 32) ^ quint64(qHash(sel));
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    /* Pressed state: slightly darker accent so the click reads as a
       mechanical event rather than a hover-and-hold. */
    QColor pressed = accent.darker(135);

    QString css = QString(
        "%1 { color: %2; background: %3; "
        "  border: 1px solid %4; border-radius: 3px; "
        "  padding: 7px 14px; "
        "  font-family: 'Inter','Inter','Segoe UI'; "
        "  font-size: 11px; font-weight: 700; letter-spacing: 2px; }"
        "%1:focus { border-color: %5; }"
        "%1:hover { background: %5; color: %6; border-color: %5; }"
        /* :checked — for checkable secondary buttons used as exclusive
           selectors (e.g. Egregore's FORM picker). Persistent accent fill so
           the active choice reads as selected; non-checkable buttons never
           hit this rule, so existing secondary actions are unaffected. */
        "%1:checked { background: %5; color: %6; border-color: %5; }"
        "%1:pressed { background: %7; color: %6; border-color: %7; }"
        "%1:disabled { color: %8; border-color: %4; background: %3; }"
    ).arg(sel,
          toHex(Palette::PRUINA),       // rest text
          toHex(Palette::SERAPH),       // rest bg
          toHex(Palette::EIGENGRAU),    // rest border
          accent.name(),                // hover/checked bg
          toHex(Palette::STYGIAN),      // hover/checked/pressed text
          pressed.name(),               // pressed bg
          toHex(Palette::CINIS));       // disabled text

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

QString flatButtonCss(const QColor& accent, const QString& sel) {
    /* UTILIS flat-mode outline button. Strokes-only: transparent ground so
       the chrome stays non-dimensional; the accent lives only in the 1px
       hairline + label, and the meaning is carried by that accent color
       (argent neutral, VENENUM go, VISCERA stop). Cached like the others. */
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = (quint64(accent.rgba()) << 32) ^ quint64(qHash(sel));
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    const int ar = accent.red(), ag = accent.green(), ab = accent.blue();
    // Hover label: a brightened accent so the fill reads as "armed".
    QColor hi = accent.lighter(118);
    /* The focus hairline must remain visible even for dark identity accents.
       ensureContrast keeps a passing accent and otherwise selects the stronger
       semantic foreground against STYGIAN. */
    const QString focusHex = ensureContrast(accent, Palette::STYGIAN, 3.0);

    QString css = QString(
        "%1 { color: %2; background: transparent; "
        "  border: 1px solid rgba(%3,%4,%5,90); border-radius: 3px; "
        "  padding: 8px 14px; "
        "  font-family: 'Inter','Inter','Segoe UI'; "
        "  font-size: 11px; font-weight: 700; letter-spacing: 2px; }"
        "%1:hover { background: rgba(%3,%4,%5,26); "
        "  border-color: rgba(%3,%4,%5,165); color: %6; }"
        "%1:pressed { background: rgba(%3,%4,%5,46); }"
        "%1:checked { background: rgba(%3,%4,%5,46); border-color: rgba(%3,%4,%5,200); }"
        "%1:focus { color: %8; border: 1px solid %8; background: rgba(%3,%4,%5,18); }"
        "%1:disabled { color: %7; border-color: rgba(%3,%4,%5,34); background: transparent; }"
    ).arg(sel,
          accent.name(),                                                    // %2 rest label = accent
          QString::number(ar), QString::number(ag), QString::number(ab),    // %3..%5
          hi.name(),                                                        // %6 hover label
          toHex(Palette::OBOLUS),                                           // %7 disabled
          focusHex);                                                        // %8 focus label/ring

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

QString chipCss(const QColor& accent, const QString& sel) {
    /* Flat selector chip — the style Asterion's sidebar settled on for
       MODE / PILLAR / VIEW selectors. Designed for QPushButton with
       setCheckable(true): inactive state reads as a subtle bordered
       chip, hover raises the ground to EIGENGRAU, :checked inverts to
       accent-ground with STYGIAN label. Cached by (accent, selector)
       like buttonCss to keep theme re-apply cheap. */
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = (quint64(accent.rgba()) << 32) ^ quint64(qHash(sel));
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    QString css = QString(
        "%1 { background: %2; color: %3; border: 1px solid %4; "
        "  border-radius: 4px; padding: 8px 12px; "
        "  font-family: 'Inter','Inter','Segoe UI'; "
        "  font-size: 10px; font-weight: 700; letter-spacing: 2px; }"
        "%1:focus { border-color: %6; }"
        "%1:hover { background: %5; color: %6; border-color: %6; }"
        "%1:checked { background: %6; color: %2; border-color: %6; }"
        "%1:disabled { color: %7; border-color: %4; }"
    ).arg(sel,
          toHex(Palette::STYGIAN),
          toHex(Palette::ASPHODEL),
          toHex(Palette::EIGENGRAU),
          toHex(Palette::EIGENGRAU),
          accent.name(),
          toHex(Palette::CINIS));

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

QString ghostChipCss(const QColor& accent, const QString& sel) {
    /* Marriage of ghostButtonCss (clean) + chipCss (checkable selector).
     * Rest reads as a borderless ghost; checked draws an accent border
     * RING + accent label, no fill-inversion. Cached like the rest. */
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = (quint64(accent.rgba()) << 32) ^ quint64(qHash(sel));
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    int ar = accent.red(), ag = accent.green(), ab = accent.blue();
    /* SERAPH at 33% alpha for the rest backdrop (bumped from 13% on
     * 2026-05-10 -- the PILLAR / VIEW / MODE chips read as ghosts at
     * 13% on STYGIAN sidebars and needed more presence). Gives the
     * chip a clear card silhouette so the otherwise-bare ghost reads
     * as a clickable chip. */
    int sr = Palette::SERAPH.red(),
        sg = Palette::SERAPH.green(),
        sb = Palette::SERAPH.blue();

    /* Reserve a 1.5-px transparent border at rest so :checked's accent
     * ring doesn't shift the geometry — without this, every check/uncheck
     * would jitter the row by 3 px and reflow the whole column. */
    QString css = QString(
        "%1 { color: %2; background: rgba(%9,%10,%11,84); "
        "  border: 1.5px solid transparent; border-radius: 3px; "
        "  padding: 8px 12px; text-align: center; "
        "  font-family: 'Inter','Inter','Segoe UI'; "
        "  font-size: 10px; font-weight: 700; letter-spacing: 2px; }"
        "%1:focus { border: 1.5px solid rgba(%3,%4,%5,120); }"
        "%1:hover { background: rgba(%3,%4,%5,30); color: %6; }"
        "%1:pressed { background: rgba(%3,%4,%5,55); }"
        "%1:checked { color: %7; background: rgba(%9,%10,%11,84); "
        "  border: 1.5px solid %7; }"
        "%1:checked:hover { background: rgba(%3,%4,%5,40); }"
        "%1:disabled { color: %8; background: rgba(%9,%10,%11,18); "
        "  border: 1.5px solid transparent; }"
    ).arg(sel,
          toHex(Palette::CINIS),                    // %2 rest text -- dim
          QString::number(ar), QString::number(ag), QString::number(ab), // %3..%5
          toHex(Palette::PRUINA),                   // %6 hover text -- bright
          accent.name(),                            // %7 checked border + text
          toHex(Palette::OBOLUS),                   // %8 disabled
          QString::number(sr), QString::number(sg), QString::number(sb));// %9..%11

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

QString narrowChipCss(const QColor& accent, const QString& sel) {
    /* Tight chip variant: 6/4 padding, 9px mono font, 1px letter-spacing.
       For short-labelled action chips that need to pack into a single
       horizontal row inside a sidebar (Oracle's REFRESH/RESET/CLEAR/
       EXPORT footer was the originating use-case). When 4-5 labels at
       this density share a 308px-wide content area they end up ~60-75px
       each with ~4px gaps -- visually a tight footer toolbar rather
       than four stretched bars. Cached like the rest. */
    static QMutex cacheMu;
    static QHash<quint64, QString> cache;
    const quint64 key = (quint64(accent.rgba()) << 32) ^ quint64(qHash(sel));
    {
        QMutexLocker lock(&cacheMu);
        auto it = cache.constFind(key);
        if (it != cache.constEnd()) return it.value();
    }

    QString css = QString(
        "%1 { background: transparent; color: %2; "
        "  border: 1px solid %3; border-radius: 3px; padding: 6px 4px; "
        "  font-family: 'JetBrains Mono','Cascadia Mono','Consolas',monospace; "
        "  font-size: 9px; font-weight: 700; letter-spacing: 1px; }"
        "%1:focus { border-color: %6; }"
        "%1:hover { background: %4; color: %5; border-color: %6; }"
        "%1:checked { background: %6; color: %4; border-color: %6; }"
        "%1:disabled { color: %3; border-color: %4; }"
    ).arg(sel,
          toHex(Palette::CINIS),
          toHex(Palette::OBOLUS),
          toHex(Palette::EIGENGRAU),
          toHex(Palette::ASPHODEL),
          accent.name());

    QMutexLocker lock(&cacheMu);
    cache.insert(key, css);
    return css;
}

QString mundaneCss() {
    markStartupPhase(QStringLiteral("stylesheet_begin"));
    // Global stylesheet: scrollbars, tooltips, sliders, line edits, combobox.
    // Exact port of armistice_mundane_css().
    QString ebony     = toHex(Expansion::VELUM());
    QString mossDim   = toHex(Expansion::FILUM());
    QString moss      = toHex(Expansion::MUSCA());
    QString mossLight = toHex(Palette::LETHE);
    QString nervus    = toHex(Expansion::NERVUS());
    QString dim       = toHex(Theme::DIM);
    QString text      = toHex(Theme::TEXT);
    int dr = Theme::DIM.red(), dg = Theme::DIM.green(), db = Theme::DIM.blue();

    const QString css = QString(
        // Scrollbar vertical
        "QScrollBar:vertical { background: %1; width: 6px; border: none; "
        "border-radius: 3px; margin: 4px 0; }"
        "QScrollBar::handle:vertical { background: %2; min-height: 36px; border-radius: 3px; }"
        "QScrollBar::handle:vertical:hover { background: %3; }"
        "QScrollBar::handle:vertical:pressed { background: %4; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; border: none; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; }"
        // Scrollbar horizontal
        "QScrollBar:horizontal { background: %1; height: 6px; border: none; "
        "border-radius: 3px; margin: 0 4px; }"
        "QScrollBar::handle:horizontal { background: %2; min-width: 36px; border-radius: 3px; }"
        "QScrollBar::handle:horizontal:hover { background: %3; }"
        "QScrollBar::handle:horizontal:pressed { background: %4; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; border: none; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: none; }"
        // Scroll area
        "QScrollArea { border: none; background-color: transparent; }"
        // Tooltip
        "QToolTip { background-color: %1; color: %5; "
        "border: 1px solid rgba(45,74,45,0.4); padding: 8px 14px; "
        "font-family: %9; font-size: 12px; letter-spacing: 1px; }"
        // Slider -- groove = ebony, handle = organic moss, sub-page = accent moss
        "QSlider::groove:horizontal { border: none; height: 3px; background: %6; "
        "border-radius: 1px; margin: 2px 0; }"
        "QSlider::handle:horizontal { "
        "background: qlineargradient(x1:0,y1:0,x2:0,y2:1, "
        "  stop:0 %3, stop:1 %2); "
        "border: 1px solid rgba(45,74,45,0.4); "
        "width: 12px; height: 12px; margin: -5px 0; border-radius: 6px; }"
        "QSlider::handle:horizontal:hover { "
        "background: %4; border: 1px solid rgba(45,74,45,0.6); }"
        "QSlider::handle:horizontal:pressed { "
        "background: %4; border: 1px solid rgba(45,115,63,0.8); }"
        "QSlider::sub-page:horizontal { background: %3; border-radius: 1px; }"
        // Line edit -- organic underline (Living) + monospace precision (Tech)
        "QLineEdit { background: transparent; color: %7; "
        "border: 1px solid transparent; "
        "border-bottom: 1px solid %3; "
        "border-left: 2px solid transparent; "
        "padding: 8px 4px 8px 8px; font-family: %9; font-size: 14px; letter-spacing: 1px; "
        "selection-background-color: %3; selection-color: %7; }"
        "QLineEdit:hover { border-bottom: 1px solid %3; border-left: 2px solid %3; }"
        "QLineEdit:focus { background: %1; "
        "border: 1px solid %3; border-left: 2px solid %3; border-radius: 3px; }"
        "QLineEdit::placeholder { color: rgba(%10,%11,%12,0.35); "
        "font-family: 'Inter','Segoe UI Light',sans-serif; font-weight: 300; font-style: normal; }"
        // Combobox -- wood grain header like dropdown
        "QComboBox { background: qlineargradient(x1:0,y1:0,x2:1,y2:0, "
        "stop:0 rgba(28,16,13,0.4), stop:0.5 rgba(28,16,13,0.5), stop:1 rgba(28,16,13,0.4)); "
        "color: %7; border: 1px solid %2; border-left: 2px solid %3; "
        "border-radius: 3px; padding: 8px 12px; "
        "font-family: %9; font-size: 13px; letter-spacing: 1px; }"
        "QComboBox:hover { border: 1px solid %3; }"
        "QComboBox:focus { border: 1px solid %6; border-left: 2px solid %3; }"
        "QComboBox::drop-down { border: none; width: 20px; }"
        "QComboBox QAbstractItemView { background: %1; color: %7; "
        "border: 1px solid %2; "
        "selection-background-color: rgba(28,16,13,0.8); "
        "selection-color: %6; outline: none; }"
    ).arg(ebony, mossDim, moss, mossLight, dim, text, Fonts::MONO_CHAIN)
     .arg(dr).arg(dg).arg(db) + sliderCss(Palette::VENENUM);
    markStartupPhase(QStringLiteral("stylesheet_ready"));
    return css;
}

/* ── graveMarkup ─────────────────────────────────────────────────────
 * See header. Escape-first, then carve the fences. */
QString graveMarkup(const QString& rawText, const QColor& accent) {
    QString t = rawText.toHtmlEscaped();
    const QString acc = toHex(accent);

    /* Fenced blocks: ```lang\n ... ``` (language tag optional). DotAll
       so blocks span lines; non-greedy so adjacent fences don't merge.
       Inner content is already escaped; <pre> preserves its layout.
       QA-swarm: the language tag is recognized ONLY when followed by a
       newline — so a single-line ```x ** 0.5``` keeps its first word as
       CONTENT instead of stealing it as a caption. */
    static const QRegularExpression fence(
        QStringLiteral("```(?:([A-Za-z0-9_+#-]{0,24})[ \\t]*\\n)?(.*?)```"),
        QRegularExpression::DotMatchesEverythingOption);
    const QString preCss = QStringLiteral(
        "margin:6px 0; padding:8px 10px; background:#0B0A09; "
        "border-left: 2px solid %1; "
        "font-family:'JetBrains Mono','Consolas',monospace; "
        "font-size: 10pt; color:#D8D2CB; white-space:pre-wrap;")
        .arg(acc);

    QString out;
    out.reserve(t.size() + 256);
    qsizetype pos = 0;
    QRegularExpressionMatchIterator it = fence.globalMatch(t);
    /* Track the segments outside fences so inline-backtick + <br>
       processing never touches block interiors. */
    auto flushPlain = [&](const QString& seg) {
        QString s = seg;
        static const QRegularExpression inlineCode(
            QStringLiteral("`([^`\\n]{1,200})`"));
        s.replace(inlineCode, QStringLiteral(
            "<code style=\"background:#0B0A09; color:%1; "
            "font-family:'JetBrains Mono','Consolas',monospace; "
            "padding:1px 4px;\">\\1</code>").arg(acc));
        s.replace(QStringLiteral("\n"), QStringLiteral("<br>"));
        out += s;
    };
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        flushPlain(t.mid(pos, m.capturedStart() - pos));
        const QString lang = m.captured(1).trimmed();
        if (!lang.isEmpty())
            out += QStringLiteral(
                "<div style=\"color:%1; font-family:'JetBrains Mono',"
                "'Consolas',monospace; font-size:8pt; letter-spacing:2px;"
                "\">%2</div>").arg(toHex(Palette::CINIS), lang.toUpper());
        out += QStringLiteral("<pre style=\"%1\">%2</pre>")
                   .arg(preCss, m.captured(2));
        pos = m.capturedEnd();
    }
    flushPlain(t.mid(pos));
    return out;
}

}  // namespace Armistice
