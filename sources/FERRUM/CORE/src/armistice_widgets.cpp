/*
 * ARMISTICE WIDGETS -- Implementation
 * Port of armistice_widgets.py.
 *
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_widgets.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_motion.h"

#include <QAbstractAnimation>
#include <QAccessible>
#include <QAccessibleWidget>
#include <QEasingCurve>
#include <QFocusEvent>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QPainterPath>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStyle>
#include <QStyleOption>
#include <QCursor>
#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <QComboBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

/* Win11 DWM attributes -- not in older SDK headers. Guard with defines so
   we can call DwmSetWindowAttribute at runtime; it no-ops cleanly on
   Windows 10 / unsupported builds. */
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

enum ArmDwmBackdrop {
    ARM_DWMSBT_AUTO             = 0,
    ARM_DWMSBT_NONE             = 1,
    ARM_DWMSBT_MAINWINDOW       = 2,   /* Mica */
    ARM_DWMSBT_TRANSIENTWINDOW  = 3,   /* Acrylic  -- best for popups */
    ARM_DWMSBT_TABBEDWINDOW     = 4    /* Mica Alt */
};
enum ArmDwmCorner {
    ARM_DWMWCP_DEFAULT     = 0,
    ARM_DWMWCP_DONOTROUND  = 1,
    ARM_DWMWCP_ROUND       = 2,
    ARM_DWMWCP_ROUNDSMALL  = 3
};

static inline void armApplyAcrylicBackdrop(HWND hwnd) {
    if (!hwnd) return;
    int backdrop = ARM_DWMSBT_TRANSIENTWINDOW;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE,
                          &backdrop, sizeof(backdrop));
    int corner = ARM_DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE,
                          &corner, sizeof(corner));
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE,
                          &dark, sizeof(dark));
}
#endif /* _WIN32 */

namespace Armistice {

// ══════════════════════════════════════════════════════════════════════════
// SECTION LABEL
// ══════════════════════════════════════════════════════════════════════════

ArmisticeSectionLabel::ArmisticeSectionLabel(const QString& text,
                                             const QString& glyph,
                                             QWidget* parent)
    : QLabel(parent)
{
    // Default section headings are readable text. Preserve an explicitly
    // chosen symbolic marker without requiring every label to carry one.
    if (glyph.isEmpty() || glyph == QString(QChar(0x25B8))) {
        setTextFormat(Qt::PlainText);
        setText(text);
    } else {
        setText(QString("<span style=\"color:%1;\">%2</span>  %3")
            .arg(toHex(Theme::ACCENT), glyph.toHtmlEscaped(), text.toHtmlEscaped()));
    }
    setStyleSheet(QString(
        "font-family: %1; font-size: 12px; "
        "letter-spacing: 1px; color:%2; "
        "background: transparent; border: none;").arg(Fonts::SC_CHAIN, toHex(Palette::PRUINA)));
}

// ══════════════════════════════════════════════════════════════════════════
// VALUE BAR
// ══════════════════════════════════════════════════════════════════════════

ArmisticeValueBar::ArmisticeValueBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(3);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
}

void ArmisticeValueBar::setValue(double val) {
    m_value = qBound(0.0, val, 100.0);
    update();
}

void ArmisticeValueBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRect r = rect();
    // WA_OpaquePaintEvent makes Qt skip the erase, so a translucent-only
    // fill lets prior frames ghost. Opaque void base first, then the track.
    p.fillRect(r, Theme::BG_VOID);
    p.fillRect(r, QColor(255, 255, 255, 15));
    int w = (int)(r.width() * m_value / 100.0);
    if (w <= 0) return;

    QColor c1 = Palette::VENENUM, c2 = Palette::SULFUR;
    if (m_value > 90)      { c1 = Palette::VISCERA; c2 = Palette::RUBEDO; }
    else if (m_value > 75) { c1 = Palette::FORNAX;  c2 = Palette::VISCERA; }
    else if (m_value > 50) { c1 = Palette::SULFUR;  c2 = Palette::FORNAX; }

    QRect fill = r.adjusted(0, 0, -r.width() + w, 0);
    QLinearGradient grad(fill.topLeft(), fill.topRight());
    grad.setColorAt(0, c1);
    grad.setColorAt(1, c2);
    p.fillRect(fill, grad);
}

// ══════════════════════════════════════════════════════════════════════════
// CARD
// ══════════════════════════════════════════════════════════════════════════

ArmisticeCard::ArmisticeCard(const QString& title, int delayMs, QWidget* parent)
    : QFrame(parent)
{
    setObjectName("armisticeCard");
    setStyleSheet("QFrame#armisticeCard { background-color: transparent; border: none; }");

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(25, 13, 25, 25);
    layout->setSpacing(0);

    if (!title.isEmpty()) {
        auto* lbl = new QLabel(title);
        lbl->setStyleSheet(QString(
            "color: #FFFFFF; font-family: '%1', 'Cinzel', serif; font-size: 15px; "
            "letter-spacing: 4px; border: none; background: transparent;")
            .arg(Fonts::ALCH_BOLD));
        layout->addWidget(lbl);
        layout->addSpacing(25);
    }

    m_contentLayout = new QVBoxLayout;
    m_contentLayout->setSpacing(10);
    layout->addLayout(m_contentLayout);

    m_motion = new Armistice::HoverProgress(this, 160);  // bigger surface, hair slower

    // Fade-in (appears at rest under reduced motion)
    if (Armistice::prefersReducedMotion()) {
        // No effect installed at all -- effects cost a render pass.
    } else {
        auto* eff = new QGraphicsOpacityEffect(this);
        eff->setOpacity(0);
        setGraphicsEffect(eff);
        auto* anim = new QPropertyAnimation(eff, "opacity", this);
        anim->setDuration(700);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->setEasingCurve(QEasingCurve::OutCubic);
        // The card fade is one-shot. Disable its offscreen effect as soon as
        // the animation finishes so hover motion returns to normal QWidget
        // painting instead of continuously recompositing the whole subtree.
        connect(anim, &QPropertyAnimation::finished, eff,
                [eff]() { eff->setEnabled(false); });
        QTimer::singleShot(delayMs, anim, [anim]() { anim->start(); });
    }
}

void ArmisticeCard::enterEvent(QEnterEvent*) {
    m_hovered = true;
    m_motion->setHovered(true);   // glides + repaints each step
}
void ArmisticeCard::leaveEvent(QEvent*) {
    m_hovered = false;
    m_motion->setHovered(false);
}

void ArmisticeCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r(rect());
    QPainterPath path;
    path.addRoundedRect(r, 6, 6);

    // Base fill
    p.setBrush(QColor(12, 12, 17, 240));
    p.setPen(Qt::NoPen);
    p.drawPath(path);

    // 3D specular lighting
    p.setClipPath(path);
    QLinearGradient grad(r.topLeft(), r.bottomRight());
    double lx = -0.5, ly = 0.5, lz = 1.0;
    double ll = std::sqrt(lx*lx + ly*ly + lz*lz);
    lx /= ll; ly /= ll; lz /= ll;

    for (int i = 0; i <= 10; ++i) {
        double t = i / 10.0;
        double dx = (t - 0.5) * 0.4, dy = (t - 0.5) * 0.4;
        double diff = qBound(0.5, (-dx*lx)+(-dy*ly)+lz, 1.2);
        double spec = std::pow(std::max(0.0, diff-0.2), 60.0) * 0.9;
        int sa = qMin(255, (int)(spec * 255));
        int da = (int)((diff - 0.5) * 30);
        int total = qMin(255, sa + da);
        // Specular boost glides with hover progress (1.0 -> 1.5x)
        total = qMin(255, (int)(total * (1.0 + 0.5 * m_motion->hover())));
        grad.setColorAt(t, QColor(255, 255, 255, total));
    }
    p.setBrush(grad);
    p.drawRect(rect());
    p.setClipping(false);

    // Edge highlights
    p.setPen(QColor(255, 255, 255, 30));
    p.drawLine(rect().topLeft(), rect().topRight());
    p.drawLine(rect().topLeft(), rect().bottomLeft());
    p.setPen(QColor(0, 0, 0, 180));
    p.drawLine(rect().bottomLeft(), rect().bottomRight());
    p.drawLine(rect().topRight(), rect().bottomRight());

    // Accent strip -- aligned to title midline, blended by hover progress
    QColor accent = Armistice::lerpColor(Theme::ACCENT, Theme::ACCENT_2,
                                         m_motion->hover());
    p.fillRect(0, 0, 4, 45, accent);
    p.fillRect(4, 44, rect().width() - 4, 1, QColor(255, 255, 255, 20));
}

QLabel* ArmisticeCard::addRow(const QString& labelText, const QString& valueText) {
    /* Parent everything to `this` (the Card) at construction so a
       throwing intermediate (e.g. setStyleSheet allocating QString
       under low memory) doesn't leak orphans before addWidget can
       reparent. Cheap insurance. */
    auto* row = new QWidget(this);
    row->setStyleSheet("background: transparent; border: none;");
    auto* rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    auto* lbl = new QLabel(labelText, row);
    lbl->setStyleSheet(QString("color: %1; font-family: %2; "
        "font-size: 12px; letter-spacing: 2px;")
        .arg(toHex(Theme::DIM), Fonts::SC_CHAIN));
    auto* val = new QLabel(valueText, row);
    val->setStyleSheet(QString("color: %1; font-family: %2; font-size: 13px; letter-spacing: 0.5px;")
        .arg(toHex(Theme::TEXT), Fonts::NUM_CHAIN));
    val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    rl->addWidget(lbl);
    rl->addWidget(val);
    m_contentLayout->addWidget(row);
    return val;
}

QPair<ArmisticeValueBar*, ArmisticeSectionLabel*> ArmisticeCard::addProgressBar(const QString& label) {
    auto* lbl = new ArmisticeSectionLabel(label, QStringLiteral("▸"), this);
    lbl->setStyleSheet(lbl->styleSheet() + " margin-top: 5px;");
    auto* bar = new ArmisticeValueBar(this);
    m_contentLayout->addWidget(lbl);
    m_contentLayout->addWidget(bar);
    return {bar, lbl};
}

// ══════════════════════════════════════════════════════════════════════════
// SIGIL -- Sigillum Vivus aesthetic: concentric perturbed rings + star
//
// Concentric rings (twist + ripple + glitch perturbations of a base
// circle) over a complement star polygon (sides+jump pattern). All
// geometry derives from (α, μ, ε) via Hash Diviner — same coordinates
// produce the same sigil. Ring color (C1) and star color (C2) come
// from GRADUS_ALCHYMIAE and are guarded for WCAG-style contrast against
// the void bg and against each other.
//
// Compute is identity-keyed and cached at fixed mid-resolution
// (SIGIL_NUM_RINGS × SIGIL_ANGLE_STEPS); paint strides at small sizes
// for breathing room — small badges show every 3rd ring, large renders
// show every ring.
// ══════════════════════════════════════════════════════════════════════════

QMap<QString, ArmisticeSigil::SigilData> ArmisticeSigil::s_cache;

namespace {
    constexpr int SIGIL_NUM_RINGS   = 48;
    constexpr int SIGIL_ANGLE_STEPS = 120;
}

// WCAG-style contrast ratio between two colors (1.0 = same, 21 = max).
// (max(L1,L2)+0.05) / (min(L1,L2)+0.05); >= 3 is the UI-component floor.
static double contrastRatio(const QColor& a, const QColor& b) {
    double la = relativeLuminance(a);
    double lb = relativeLuminance(b);
    double hi = std::max(la, lb), lo = std::min(la, lb);
    return (hi + 0.05) / (lo + 0.05);
}

// Brighten a color toward ARGENT until it clears `minRatio` against `bg`.
// Idempotent; returns the original if it already passes.
static QColor liftAgainstBg(const QColor& c, const QColor& bg, double minRatio = 3.0) {
    if (contrastRatio(c, bg) >= minRatio) return c;
    QColor lifted = c;
    for (double t = 0.15; t <= 0.85; t += 0.15) {
        lifted = blend(c, Palette::ARGENT, t);
        if (contrastRatio(lifted, bg) >= minRatio) return lifted;
    }
    return lifted;
}

// Resolve the ring color: identity C1 (or override), lifted against
// the void bg if it's too dim to read. Shadow identities with very dark
// C1 get nudged toward Argent until they clear 3:1 on Stygian.
static QColor resolveRingColor(const QString& identityLat, const QColor& override) {
    QColor base = override;
    if (!base.isValid()) {
        auto [c1, _] = identityColors(identityLat);
        base = c1.isValid() ? c1 : Palette::OPHANIM;
    }
    return liftAgainstBg(base, Palette::STYGIAN, 3.0);
}

// Resolve the star polygon color. Strategy:
//   1. Start from canonical C2 (the GRADUS_ALCHYMIAE gradient partner).
//   2. If C2 is too close to C1 in luminance (ratio < 1.6 — same hue
//      family, no separation), fall back to RUBEDO as a universal
//      complement.
//   3. Lift the result against the void bg if it's still too dim.
//
// This keeps the good pairings (OPHANIM↔RUBEDO, ARCANUM↔FULMEN,
// VENENUM↔FORNAX) intact while rescuing the failure cases (any
// shadow-shadow or same-hue pairing).
static QColor resolveStarColor(const QString& identityLat, const QColor& ringColor) {
    auto [c1, c2] = identityColors(identityLat);
    QColor candidate = c2.isValid() ? c2 : Palette::RUBEDO;

    /* Hue/luminance separation guard: rings vs star must read distinct. */
    if (contrastRatio(candidate, ringColor) < 1.6) {
        candidate = Palette::RUBEDO;
    }
    /* Bg-contrast guard: lift toward Argent if too dim against Stygian. */
    return liftAgainstBg(candidate, Palette::STYGIAN, 3.0);
}

ArmisticeSigil::ArmisticeSigil(const QString& identity, const QColor& color,
                               int size, QWidget* parent)
    : QWidget(parent), m_identity(identity.toUpper()),
      m_color(color.isValid() ? color : Palette::OPHANIM), m_size(size)
{
    setFixedSize(size, size);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setStyleSheet("background: transparent; border: none;");
    m_data = computeSigil();
}

ArmisticeSigil::SigilData ArmisticeSigil::computeSigil() {
    /* s_cache is shared across all ArmisticeSigil instances. UI-thread
       only in practice but we still hold a mutex across the read+write
       since compute is sub-millisecond and called once per identity per
       process — no contention. */
    static QMutex s_cacheMutex;
    QMutexLocker lock(&s_cacheMutex);
    auto cached = s_cache.constFind(m_identity);
    if (cached != s_cache.constEnd()) return cached.value();

    auto coords = hashDiviner(m_identity);
    /* Parameter wrap: clamp into a renderable range. Hash Diviner's raw
       (α, μ, ε) span is too wide for direct use. */
    double a = std::fmod(coords.alpha, 10.0) - 5.0;
    double m = std::fabs(std::fmod(coords.mu, 5.0)) + 0.1;
    double e = std::fabs(std::fmod(coords.eps, 3.0));

    /* Sides + jump: clamp(int(|μ| × φ), 3, 7) for vertex count;
       (int(|α|) % 3) + 1 for skip step. gcd=1 enforced so the star
       polygon is non-degenerate. Same coordinates → same star, always. */
    int sides = std::clamp(
        int(std::fabs(coords.mu) * Sacred::PHI_GOLDEN), 3, 7);
    int jump = (int(std::fabs(coords.alpha)) % 3) + 1;
    while (std::gcd(sides, jump) != 1) {
        if (++jump >= sides) { jump = 1; break; }
    }

    SigilData sigil;
    int glitch_period = std::max(2, int(m * 10 + 2));

    for (int i = 1; i <= SIGIL_NUM_RINGS; ++i) {
        QVector<QPointF> ring;
        ring.reserve(SIGIL_ANGLE_STEPS + 1);
        double progress = double(i) / SIGIL_NUM_RINGS;
        double base_r = progress;  // unit disk
        double twist_amp = std::sin(progress * M_PI) * (e * 0.15);
        double glitch_amp = std::exp(-progress * m) * (a * 0.1);

        for (int ang = 0; ang <= SIGIL_ANGLE_STEPS; ++ang) {
            double theta = ang * 2.0 * M_PI / SIGIL_ANGLE_STEPS;
            double twist = std::sin(theta * sides) * twist_amp;
            double ripple = std::cos(theta * sides * jump) * (a * 0.015) * progress;
            double glitch = (ang % glitch_period == 0) ? glitch_amp : 0.0;
            double final_r = std::max(0.01, base_r + twist + ripple + glitch);
            ring.append(QPointF(std::cos(theta) * final_r,
                                std::sin(theta) * final_r));
        }
        sigil.rings.append(ring);
    }

    /* Star polygon: sides+jump trace at radius 0.65, rotated by alpha. */
    double poly_r = 0.65;
    int step = (sides > 4) ? jump : 1;
    for (int i = 0; i <= sides; ++i) {
        int idx = (i == sides) ? 0 : (i * step) % sides;
        double theta = idx * (2.0 * M_PI / sides) + (a * 0.5);
        sigil.star.append(QPointF(std::cos(theta) * poly_r,
                                  std::sin(theta) * poly_r));
    }

    /* Cap the cache. ~95KB per entry × 256 cap ≈ 24MB worst-case. */
    constexpr int CACHE_CAP = 256;
    if (s_cache.size() >= CACHE_CAP) s_cache.clear();
    s_cache[m_identity] = sigil;
    return sigil;
}

void ArmisticeSigil::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    double cx = m_size / 2.0, cy = m_size / 2.0;
    double radius = m_size * 0.42;
    p.translate(cx, cy);

    /* Layer 1: rings (the load-bearing aesthetic). Paint stride gives
       breathing room at small sizes — 48 rings packed into a 40px disc
       smear into a blob; striding shows the perturbation structure
       cleanly. At 160px+ every ring is drawn. Ring color is lifted
       toward Argent when the identity's C1 is too dim to clear 3:1
       against the Stygian void (shadow LATs). */
    const QColor ringFull = resolveRingColor(m_identity, m_color);
    QColor ringColor = ringFull;
    if (m_iron) {
        /* Iron livery: tool-steel grey keeping a whisper of the
           identity hue, slightly lifted so the lattice stays legible
           against the Stygian void. */
        const float h = static_cast<float>(ringFull.hslHueF());
        ringColor = QColor::fromHslF(h < 0.0f ? 0.0f : h, 0.10f, 0.50f);
    }
    QPen ringPen(ringColor, std::max(0.35, m_size * 0.005));
    ringPen.setCapStyle(Qt::RoundCap);
    p.setPen(ringPen);
    p.setBrush(Qt::NoBrush);

    int stride = (m_size <= 48) ? 3 : (m_size <= 96) ? 2 : 1;
    for (int r = 0; r < m_data.rings.size(); r += stride) {
        const auto& ring = m_data.rings[r];
        if (ring.size() < 2) continue;
        QPainterPath path;
        path.moveTo(ring[0].x() * radius, ring[0].y() * radius);
        for (int i = 1; i < ring.size(); ++i)
            path.lineTo(ring[i].x() * radius, ring[i].y() * radius);
        p.drawPath(path);
    }

    /* Layer 2: complement star polygon. C2 from GRADUS_ALCHYMIAE,
       guarded by hue/luminance separation against the rings (falls back
       to RUBEDO if C1↔C2 too similar) and bg-contrast against Stygian
       (lifts toward Argent if too dim). Good pairings (OPHANIM↔RUBEDO,
       ARCANUM↔FULMEN, VENENUM↔FORNAX) survive unchanged. */
    if (m_data.star.size() >= 2) {
        QColor starColor = resolveStarColor(m_identity, ringFull);
        QPen starPen(starColor, std::max(0.7, m_size * 0.011));
        if (m_iron) {
            /* The maker's mark: the star stroke carries the FULL
               C1→C2 identity gradient — the one splash of color on
               the forged grey. Slightly heavier line so it reads as
               inlay rather than residue. */
            QLinearGradient grad(QPointF(-radius, -radius),
                                 QPointF(radius, radius));
            QColor c1 = ringFull;  c1.setAlpha(235);
            QColor c2 = starColor; c2.setAlpha(235);
            grad.setColorAt(0.0, c1);
            grad.setColorAt(1.0, c2);
            starPen = QPen(QBrush(grad), std::max(1.0, m_size * 0.016));
        } else {
            starColor.setAlpha(200);
            starPen.setColor(starColor);
        }
        starPen.setCapStyle(Qt::RoundCap);
        p.setPen(starPen);
        QPainterPath sp;
        sp.moveTo(m_data.star[0].x() * radius, m_data.star[0].y() * radius);
        for (int i = 1; i < m_data.star.size(); ++i)
            sp.lineTo(m_data.star[i].x() * radius, m_data.star[i].y() * radius);
        p.drawPath(sp);
    }

    /* Layer 3: center accent dot. */
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::ACCENT);
    double nodeSize = std::max(1.2, m_size * 0.022);
    p.drawEllipse(QPointF(0, 0), nodeSize, nodeSize);
}

// ══════════════════════════════════════════════════════════════════════════
// DROPDOWN -- QComboBox wrapper with ARMISTICE chip styling
//
// Thin wrapper: the embedded QComboBox does all the heavy lifting
// (wheel-scroll / arrow-nav / type-ahead search / native popup with
// Win11 acrylic via qmodernwindowsstyle plugin). We apply chip styling:
// dark background, identity-tinted left border, softened radius.
// ══════════════════════════════════════════════════════════════════════════

namespace {
class ReadableDropdown final : public ::QComboBox {
protected:
    void wheelEvent(QWheelEvent* event) override {
        if (!hasFocus()) { event->ignore(); return; }
        ::QComboBox::wheelEvent(event);
    }
    void paintEvent(QPaintEvent* event) override {
        ::QComboBox::paintEvent(event);
        QStyleOptionComboBox option;
        initStyleOption(&option);
        const QRect area = style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                  QStyle::SC_ComboBoxArrow, this);
        if (!area.isValid()) return;
        const QPointF center = QRectF(area).center();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(isEnabled() ? Palette::PRUINA : Palette::CINIS);
        painter.drawPolygon(QPolygonF{center + QPointF(-3.5, -2),
            center + QPointF(3.5, -2), center + QPointF(0, 2.5)});
    }
};
}

ArmisticeDropdown::ArmisticeDropdown(QWidget* parent)
    : QWidget(parent), m_accent(Theme::ACCENT)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_combo = new ReadableDropdown;
    m_combo->setCursor(Qt::PointingHandCursor);
    m_combo->setFocusPolicy(Qt::StrongFocus);
    // 34px floor: the Win11 modern style sometimes shrinks the combo's
    // content row enough to clip the top of the rendered text (only the
    // descenders end up visible). 10px top + 11px font + descent + 10px
    // bottom margin = ~34, which keeps the text comfortably centered
    // across all the styles we support.
    m_combo->setMinimumHeight(34);
    // Decouple widget width from content width: default
    // AdjustToContentsOnFirstShow makes the combo report a sizeHint as
    // wide as its longest item, which (with long filenames like
    // "DeepSeek-R1-Distill-Qwen-14B-Q4_K_M.gguf") inflates parent
    // sidebars past their setFixedWidth and bullies sibling rows
    // (Oracle's chip strip clips because the inner content widget is
    // wider than the viewport). AdjustToMinimumContentsLengthWithIcon
    // + minimumContentsLength=0 + Expanding policy: combo grows to fill
    // its layout cell and never demands more. Long popup items still
    // render at their natural width since the popup is its own toplevel.
    m_combo->setSizeAdjustPolicy(::QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_combo->setMinimumContentsLength(0);
    m_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_combo, &::QComboBox::currentTextChanged,
            this, &ArmisticeDropdown::currentTextChanged);
    connect(m_combo, QOverload<int>::of(&::QComboBox::activated),
            this, &ArmisticeDropdown::activated);
    connect(m_combo, &::QComboBox::currentIndexChanged,
            this, &ArmisticeDropdown::currentIndexChanged);
    layout->addWidget(m_combo);
    applyStyle();
}

void ArmisticeDropdown::clear() {
    if (m_combo) m_combo->clear();
}

void ArmisticeDropdown::addItems(const QStringList& items) {
    if (m_combo) m_combo->addItems(items);
}

void ArmisticeDropdown::addItem(const QString& text) {
    if (m_combo) m_combo->addItem(text);
}

void ArmisticeDropdown::setItemData(int index, const QVariant& value, int role) {
    if (m_combo) m_combo->setItemData(index, value, role);
}

QString ArmisticeDropdown::currentText() const {
    return m_combo ? m_combo->currentText() : QString();
}

void ArmisticeDropdown::setCurrentText(const QString& text) {
    if (m_combo) m_combo->setCurrentText(text);
}

int ArmisticeDropdown::currentIndex() const {
    return m_combo ? m_combo->currentIndex() : -1;
}

void ArmisticeDropdown::setCurrentIndex(int index) {
    if (m_combo) m_combo->setCurrentIndex(index);
}

int ArmisticeDropdown::count() const {
    return m_combo ? m_combo->count() : 0;
}

QString ArmisticeDropdown::itemText(int index) const {
    return m_combo ? m_combo->itemText(index) : QString();
}

int ArmisticeDropdown::findText(const QString& text) const {
    return m_combo ? m_combo->findText(text) : -1;
}

void ArmisticeDropdown::updateAccent(const QColor& accent) {
    /* No-op when the accent is unchanged. applyStyle() rebuilds and
       re-applies the entire stylesheet, which forces Qt to re-polish
       every styled child of the combo (including the popup view if
       it's open). Skipping the redundant recomputation keeps theme
       transitions and re-theme passes cheap. */
    if (m_accent == accent) return;
    m_accent = accent;
    applyStyle();
}

void ArmisticeDropdown::applyStyle() {
    if (!m_combo) return;
    const int ar = m_accent.red(), ag = m_accent.green(), ab = m_accent.blue();
    const QString text = toHex(Theme::TEXT);

    /* Ananke-canonical ARMISTICE combo: transparent header with faint
       white border + solid identity-color 3px left bar. Popup is
       near-opaque dark panel with neutral white-tinted selection and
       identity accent only on hover item (via left bar). Native Qt
       popup -- Win11 acrylic comes free via qmodernwindowsstyle. */
    const QString accentHex = toHex(m_accent);
    m_combo->setStyleSheet(QString(
        "QComboBox {"
        "  color: %1;"
        "  background: transparent;"
        "  border: none;"
        "  border-left: 3px solid %2;"
        "  padding: 10px 15px;"
        "  font-family: 'Inter', 'Segoe UI', sans-serif;"
        "  font-weight: 700; font-size: 11px; letter-spacing: 1px;"
        "}"
        "QComboBox:hover { background: rgba(255,255,255,0.04); }"
        "QComboBox:focus { border: 1px solid %2; border-left: 3px solid %2; padding: 9px 14px 9px 15px; }"
        "QComboBox::drop-down { border: none; width: 20px; }"
        "QComboBox QAbstractItemView {"
        "  color: %1;"
        "  background: rgba(14,11,14,0.94);"
        "  border: 1px solid rgba(%3,%4,%5, 0.18);"
        "  selection-background-color: rgba(255,255,255,0.08);"
        "  selection-color: %1;"
        "  padding: 2px;"
        "  outline: none;"
        "}"
        "QComboBox QAbstractItemView::item {"
        "  padding: 8px 15px;"
        "  border-left: 3px solid transparent;"
        "}"
        "QComboBox QAbstractItemView::item:hover {"
        "  border-left: 3px solid %2;"
        "  background: rgba(255,255,255,0.04);"
        "}"
        /* Slim scrollbar so the default wide one doesn't reserve a
           right-edge gutter on short lists. */
        "QComboBox QAbstractItemView QScrollBar:vertical {"
        "  background: transparent; width: 6px; margin: 4px 2px;"
        "}"
        "QComboBox QAbstractItemView QScrollBar::handle:vertical {"
        "  background: rgba(255,255,255,0.14);"
        "  border-radius: 3px; min-height: 24px;"
        "}"
        "QComboBox QAbstractItemView QScrollBar::add-line:vertical,"
        "QComboBox QAbstractItemView QScrollBar::sub-line:vertical {"
        "  height: 0; width: 0; background: transparent; border: none;"
        "}"
        "QComboBox QAbstractItemView QScrollBar::add-page:vertical,"
        "QComboBox QAbstractItemView QScrollBar::sub-page:vertical {"
        "  background: transparent;"
        "}")
        .arg(text, accentHex)
        .arg(ar).arg(ag).arg(ab));
}

// ══════════════════════════════════════════════════════════════════════════
// PROGRESS BAR
// ══════════════════════════════════════════════════════════════════════════

namespace {

constexpr const char* kDisclosureButtonProperty =
    "_armistice_disclosure_button";
constexpr const char* kProgressBarProperty =
    "_armistice_progress_bar";

class AccessibleActionCard final : public QAccessibleWidget {
public:
    explicit AccessibleActionCard(ArmisticeActionCard* card)
        : QAccessibleWidget(card, QAccessible::Button) {}

    QAccessible::State state() const override {
        QAccessible::State result = QAccessibleWidget::state();
        const bool enabled = card()->isEnabled();
        result.disabled = !enabled;
        result.focusable = enabled
            && card()->focusPolicy() != Qt::NoFocus;
        result.focused = card()->hasFocus();
        result.pressed = card()->isDown();
        return result;
    }

    QString text(QAccessible::Text textType) const override {
        if (textType == QAccessible::Identifier)
            return card()->objectName();
        if (textType == QAccessible::Help)
            return card()->accessibleDescription();
        return QAccessibleWidget::text(textType);
    }

    QStringList actionNames() const override {
        return {QAccessibleActionInterface::pressAction(),
                QAccessibleActionInterface::setFocusAction()};
    }

    void doAction(const QString& actionName) override {
        if (actionName == QAccessibleActionInterface::pressAction()) {
            if (card()->isEnabled()) card()->click();
            return;
        }
        if (actionName == QAccessibleActionInterface::setFocusAction()) {
            if (card()->isEnabled())
                card()->setFocus(Qt::OtherFocusReason);
            return;
        }
        QAccessibleWidget::doAction(actionName);
    }

    QStringList keyBindingsForAction(const QString& actionName) const override {
        if (actionName == QAccessibleActionInterface::pressAction())
            return {QStringLiteral("Space"), QStringLiteral("Enter")};
        return QAccessibleWidget::keyBindingsForAction(actionName);
    }

    // A card is one compound action. Labels and sigils are presentation,
    // never additional Narrator/UIA stops beneath the real button.
    int childCount() const override { return 0; }
    QAccessibleInterface* child(int) const override { return nullptr; }
    int indexOfChild(const QAccessibleInterface*) const override { return -1; }

private:
    ArmisticeActionCard* card() const {
        return static_cast<ArmisticeActionCard*>(widget());
    }
};

class AccessibleDisclosureButton final : public QAccessibleWidget {
public:
    explicit AccessibleDisclosureButton(QToolButton* button)
        : QAccessibleWidget(button, QAccessible::Button) {}

    QAccessible::State state() const override {
        QAccessible::State result = QAccessibleWidget::state();
        const bool expanded = button()->isChecked();
        result.checkable = true;
        result.checked = expanded;
        result.expandable = true;
        result.expanded = expanded;
        result.collapsed = !expanded;
        return result;
    }

    QStringList actionNames() const override {
        return {QAccessibleActionInterface::pressAction(),
                QAccessibleActionInterface::toggleAction(),
                QAccessibleActionInterface::setFocusAction()};
    }

    void doAction(const QString& actionName) override {
        if (actionName == QAccessibleActionInterface::pressAction()
            || actionName == QAccessibleActionInterface::toggleAction()) {
            button()->click();
            return;
        }
        if (actionName == QAccessibleActionInterface::setFocusAction()) {
            button()->setFocus(Qt::OtherFocusReason);
            return;
        }
        QAccessibleWidget::doAction(actionName);
    }

    QStringList keyBindingsForAction(const QString& actionName) const override {
        if (actionName == QAccessibleActionInterface::pressAction()
            || actionName == QAccessibleActionInterface::toggleAction()) {
            return {QStringLiteral("Space"), QStringLiteral("Enter")};
        }
        return QAccessibleWidget::keyBindingsForAction(actionName);
    }

    /* The rich QLabel is visual implementation detail. Keeping it out of
       the accessibility tree prevents the disclosure title being spoken
       twice beneath the real button. */
    int childCount() const override { return 0; }
    QAccessibleInterface* child(int) const override { return nullptr; }
    int indexOfChild(const QAccessibleInterface*) const override { return -1; }

private:
    QToolButton* button() const {
        return static_cast<QToolButton*>(widget());
    }
};

class AccessibleArmisticeProgressBar final
    : public QAccessibleWidget,
      public QAccessibleValueInterface {
public:
    explicit AccessibleArmisticeProgressBar(ArmisticeProgressBar* progress)
        : QAccessibleWidget(progress, QAccessible::ProgressBar) {}

    QAccessible::State state() const override {
        QAccessible::State result = QAccessibleWidget::state();
        const bool busy = progress()->isIndeterminate();
        result.readOnly = true;
        result.busy = busy;
        result.marqueed = busy;
        result.animated = busy && Armistice::widgetAnimationAllowed(progress());
        return result;
    }

    void* interface_cast(QAccessible::InterfaceType type) override {
        if (type == QAccessible::ValueInterface)
            return static_cast<QAccessibleValueInterface*>(this);
        return QAccessibleWidget::interface_cast(type);
    }

    QVariant currentValue() const override {
        return progress()->isIndeterminate()
            ? QVariant() : QVariant(progress()->value());
    }
    QVariant maximumValue() const override { return 100.0; }
    QVariant minimumValue() const override { return 0.0; }
    QVariant minimumStepSize() const override { return 0.1; }
    void setCurrentValue(const QVariant&) override {}

private:
    ArmisticeProgressBar* progress() const {
        return static_cast<ArmisticeProgressBar*>(widget());
    }
};

QAccessibleInterface* armisticeWidgetAccessibilityFactory(
    const QString&, QObject* object)
{
    if (!object) return nullptr;
    if (auto* card = qobject_cast<ArmisticeActionCard*>(object))
        return new AccessibleActionCard(card);
    if (object->property(kDisclosureButtonProperty).toBool()) {
        if (auto* button = qobject_cast<QToolButton*>(object))
            return new AccessibleDisclosureButton(button);
    }
    if (object->property(kProgressBarProperty).toBool()) {
        if (auto* progress = qobject_cast<ArmisticeProgressBar*>(object))
            return new AccessibleArmisticeProgressBar(progress);
    }
    return nullptr;
}

void ensureArmisticeWidgetAccessibilityFactory()
{
    static const bool installed = []() {
        QAccessible::installFactory(armisticeWidgetAccessibilityFactory);
        return true;
    }();
    Q_UNUSED(installed);
}

}  // namespace

// ========================================================================
// ACTION CARD
// ========================================================================

ArmisticeActionCard::ArmisticeActionCard(
        const QString& accessibleName,
        const QString& accessibleDescription,
        QWidget* parent)
    : QAbstractButton(parent)
{
    ensureArmisticeWidgetAccessibilityFactory();
    setFocusPolicy(Qt::StrongFocus);
    setCheckable(false);
    setAttribute(Qt::WA_StyledBackground, true);
    setActionSemantics(accessibleName, accessibleDescription);
}

void ArmisticeActionCard::setActionSemantics(
        const QString& name, const QString& description)
{
    const QString cleanName = name.trimmed();
    const QString cleanDescription = description.trimmed();
    const bool nameChanged = accessibleName() != cleanName;

    // QWidget's accessible setters already publish their corresponding Qt
    // accessibility events. Guard them and never synthesize duplicates here.
    if (nameChanged) setAccessibleName(cleanName);
    m_actionDescription = cleanDescription;
    refreshAccessibleDescription();
}

void ArmisticeActionCard::setActionStatus(const QString& status)
{
    const QString cleanStatus = status.trimmed();
    if (m_actionStatus == cleanStatus) return;
    m_actionStatus = cleanStatus;
    refreshAccessibleDescription();
}

void ArmisticeActionCard::refreshAccessibleDescription()
{
    QString description = m_actionDescription;
    if (!m_actionStatus.isEmpty()) {
        if (!description.isEmpty()
            && !description.endsWith(QLatin1Char('.'))
            && !description.endsWith(QLatin1Char('!'))
            && !description.endsWith(QLatin1Char('?'))) {
            description += QLatin1Char('.');
        }
        if (!description.isEmpty()) description += QLatin1Char(' ');
        description += QStringLiteral("Status: %1").arg(m_actionStatus);
    }
    if (accessibleDescription() != description)
        setAccessibleDescription(description);
}

void ArmisticeActionCard::enterEvent(QEnterEvent* event)
{
    m_hovered = true;
    QAbstractButton::enterEvent(event);
    interactionStateChanged();
}

void ArmisticeActionCard::leaveEvent(QEvent* event)
{
    m_hovered = false;
    QAbstractButton::leaveEvent(event);
    interactionStateChanged();
}

void ArmisticeActionCard::focusInEvent(QFocusEvent* event)
{
    if (event->reason() == Qt::MouseFocusReason) {
        m_keyboardFocusVisible = false;
    } else if (event->reason() != Qt::ActiveWindowFocusReason) {
        m_keyboardFocusVisible = true;
    }
    // ActiveWindow preserves prior intent across Alt-Tab, while initial
    // window activation remains visually silent.
    QAbstractButton::focusInEvent(event);
    interactionStateChanged();
}

void ArmisticeActionCard::focusOutEvent(QFocusEvent* event)
{
    if (event->reason() != Qt::ActiveWindowFocusReason)
        m_keyboardFocusVisible = false;
    QAbstractButton::focusOutEvent(event);
    interactionStateChanged();
}

void ArmisticeActionCard::mousePressEvent(QMouseEvent* event)
{
    m_keyboardFocusVisible = false;
    interactionStateChanged();
    QAbstractButton::mousePressEvent(event);
}

void ArmisticeActionCard::keyPressEvent(QKeyEvent* event)
{
    const bool activationKey = event->key() == Qt::Key_Space
        || event->key() == Qt::Key_Return
        || event->key() == Qt::Key_Enter;
    if (activationKey && isEnabled()) {
        m_keyboardFocusVisible = true;
        interactionStateChanged();
    }
    if ((event->key() == Qt::Key_Return
         || event->key() == Qt::Key_Enter)) {
        if (isEnabled() && !event->isAutoRepeat()) click();
        event->accept();
        return;
    }
    QAbstractButton::keyPressEvent(event);
}

void ArmisticeActionCard::paintEvent(QPaintEvent*)
{
    // PE_Widget is the neutral styled-background seam: derived cards keep
    // their QSS surface without inheriting push-button chrome.
    QStyleOption option;
    option.initFrom(this);
    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
}

void ArmisticeActionCard::showKeyboardFocusIndicator()
{
    if (m_keyboardFocusVisible) return;
    m_keyboardFocusVisible = true;
    interactionStateChanged();
}

void ArmisticeActionCard::interactionStateChanged()
{
    update();
}

ArmisticeProgressBar::ArmisticeProgressBar(QWidget* parent)
    : QProgressBar(parent)
{
    ensureArmisticeWidgetAccessibilityFactory();
    setProperty(kProgressBarProperty, true);
    setFixedHeight(24);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
    setRange(0, 100);
    QProgressBar::setValue(0);
    setTextVisible(false);
    setAccessibleName(QStringLiteral("Progress"));

    m_cancelButton = new QToolButton(this);
    m_cancelButton->setObjectName(QStringLiteral("progressCancelButton"));
    m_cancelButton->setText(QStringLiteral("CANCEL"));
    m_cancelButton->setAccessibleName(QStringLiteral("Cancel operation"));
    m_cancelButton->setAccessibleDescription(
        QStringLiteral("Cancel the operation represented by this progress bar"));
    m_cancelButton->setToolTip(QStringLiteral("Cancel operation"));
    m_cancelButton->setCursor(Qt::PointingHandCursor);
    m_cancelButton->setFocusPolicy(Qt::StrongFocus);
    m_cancelButton->setAutoRaise(true);
    m_cancelButton->setFixedWidth(54);
    if (Armistice::prefersHighContrast()) {
        const QPalette systemPalette = palette();
        m_cancelButton->setStyleSheet(QStringLiteral(
            "QToolButton#progressCancelButton { color:%1; "
            "background:%2; border:1px solid %1; "
            "padding:0 5px; font-size:7px; }"
            "QToolButton#progressCancelButton:focus { "
            "border:2px solid %3; }"
        ).arg(toHex(systemPalette.color(QPalette::ButtonText)),
              toHex(systemPalette.color(QPalette::Button)),
              toHex(systemPalette.color(QPalette::Highlight))));
    } else {
        m_cancelButton->setStyleSheet(QStringLiteral(
            "QToolButton#progressCancelButton { color:%1; background:%2; "
            "border:1px solid %3; border-radius:2px; padding:0 5px; "
            "font-family:%4; font-size:7px; letter-spacing:1px; }"
            "QToolButton#progressCancelButton:hover { color:%5; border-color:%5; }"
            "QToolButton#progressCancelButton:focus { color:%5; border:1px solid %5; }"
            "QToolButton#progressCancelButton:pressed { background:%3; }"
        ).arg(toHex(Theme::DIM), toHex(Theme::BG_VOID), toHex(Theme::BORDER),
              Fonts::MONO_CHAIN, toHex(Palette::ARGENT)));
    }
    m_cancelButton->hide();
    m_cancelButton->setEnabled(false);
    connect(m_cancelButton, &QToolButton::clicked,
            this, &ArmisticeProgressBar::canceled);

    m_indTimer = new QTimer(this);
    m_indTimer->setObjectName(QStringLiteral("progressIndeterminateTimer"));
    m_indTimer->setInterval(30);
    connect(m_indTimer, &QTimer::timeout, this, [this]() {
        if (!m_indeterminate || !widgetAnimationAllowed(this)) {
            syncIndeterminateAnimation();
            return;
        }
        m_indPhase = std::fmod(m_indPhase + 0.02, 1.0);
        update();
    });
    m_animationObserver = observeWidgetAnimationState(
        this, [this]() { syncIndeterminateAnimation(); });
}

void ArmisticeProgressBar::syncIndeterminateAnimation()
{
    const bool run = m_indeterminate && widgetAnimationAllowed(this);
    const bool changed = run != m_indTimer->isActive();
    if (run) {
        if (changed) m_indTimer->start();
    } else {
        m_indTimer->stop();
    }
    const bool resetPhase = m_indeterminate && prefersReducedMotion()
        && m_indPhase != 0.5;
    if (resetPhase) m_indPhase = 0.5;
    if (changed) {
        QAccessible::State state;
        state.animated = true;
        QAccessibleStateChangeEvent event(this, state);
        QAccessible::updateAccessibility(&event);
    }
    if (changed || resetPhase) update();
}

void ArmisticeProgressBar::setValue(double val) {
    m_value = qBound(0.0, val, 100.0);
    if (!m_indeterminate)
        QProgressBar::setValue(qRound(m_value));
    update();
}

void ArmisticeProgressBar::setLabel(const QString& text) {
    m_label = text;
    setAccessibleName(text.isEmpty() ? QStringLiteral("Progress") : text);
    QAccessibleEvent event(this, QAccessible::NameChanged);
    QAccessible::updateAccessibility(&event);
    update();
}

void ArmisticeProgressBar::setIndeterminate(bool ind) {
    if (m_indeterminate == ind) {
        syncIndeterminateAnimation();
        return;
    }
    m_indeterminate = ind;
    if (ind) {
        setRange(0, 0);
    } else {
        setRange(0, 100);
        QProgressBar::setValue(qRound(m_value));
    }
    syncIndeterminateAnimation();
    QAccessible::State changed;
    changed.busy = true;
    changed.marqueed = true;
    changed.animated = true;
    QAccessibleStateChangeEvent event(this, changed);
    QAccessible::updateAccessibility(&event);
    update();
}

void ArmisticeProgressBar::setCancelable(bool c) {
    if (m_cancelable == c) return;
    m_cancelable = c;
    const int margin = 2;
    m_cancelButton->setGeometry(
        qMax(margin, width() - m_cancelButton->width() - margin),
        margin, m_cancelButton->width(), qMax(0, height() - 2 * margin));
    m_cancelButton->setEnabled(c);
    m_cancelButton->setVisible(c);
    if (c) m_cancelButton->raise();
    update();
}

void ArmisticeProgressBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRect r = rect();
    const bool highContrast = Armistice::prefersHighContrast();
    const QPalette systemPalette = palette();

    // Track background. WA_OpaquePaintEvent makes Qt skip the auto-erase,
    // so a translucent-only fill lets prior frames (the animating % text)
    // ghost as "10█%". Opaque void base first, then the subtle light track.
    if (highContrast) {
        p.fillRect(r, systemPalette.color(QPalette::Base));
        p.setPen(QPen(systemPalette.color(QPalette::Text), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(0, 0, -1, -1));
    } else {
        p.fillRect(r, Theme::BG_VOID);
        p.fillRect(r, QColor(255, 255, 255, 8));
    }

    int fillW = 0;
    if (m_indeterminate) {
        // Sliding highlight
        int barW = r.width() / 4;
        int barX = (int)(m_indPhase * (r.width() + barW)) - barW;
        if (highContrast) {
            p.fillRect(QRect(barX, 1, barW, r.height() - 2),
                       systemPalette.color(QPalette::Highlight));
        } else {
            QLinearGradient grad(barX, 0, barX + barW, 0);
            grad.setColorAt(0, Qt::transparent);
            grad.setColorAt(0.5, Theme::ACCENT);
            grad.setColorAt(1, Qt::transparent);
            p.fillRect(QRect(barX, 0, barW, r.height()), grad);
        }
    } else {
        fillW = (int)(r.width() * m_value / 100.0);
        if (fillW > 0) {
            QColor c1 = Palette::VENENUM, c2 = Palette::SULFUR;
            if (highContrast) {
                c1 = c2 = systemPalette.color(QPalette::Highlight);
            } else if (m_value > 90) {
                c1 = Palette::OPHANIM; c2 = Palette::LUMEN;
            } else if (m_value > 75) {
                c1 = Palette::SULFUR; c2 = Palette::OPHANIM;
            } else if (m_value > 50) {
                c1 = Palette::VENENUM; c2 = Palette::SULFUR;
            }
            QLinearGradient grad(0, 0, fillW, 0);
            grad.setColorAt(0, c1);
            grad.setColorAt(1, c2);
            p.fillRect(QRect(0, 0, fillW, r.height()), grad);
        }
    }

    // Split-rendered text -- dark pen over the bright fill region, light pen
    // over the unfilled track. Avoids the light-on-light-gold illegibility
    // that appears once the bar crosses the text's x-position.
    const QColor darkPen = highContrast
        ? systemPalette.color(QPalette::HighlightedText)
        : QColor(5, 4, 4);                    // Palette::VOID equivalent
    const QColor lightLabelPen = highContrast
        ? systemPalette.color(QPalette::Text) : Theme::DIM;
    const QColor lightPctPen = highContrast
        ? systemPalette.color(QPalette::Text) : Theme::TEXT;
    auto drawSplit = [&](const QRect& rect, int flags, const QString& text,
                         const QColor& darkColor, const QColor& lightColor) {
        if (fillW > 0) {
            p.save();
            p.setClipRect(QRect(0, 0, fillW, r.height()));
            p.setPen(darkColor);
            p.drawText(rect, flags, text);
            p.restore();
        }
        if (fillW < r.width()) {
            p.save();
            p.setClipRect(QRect(fillW, 0, r.width() - fillW, r.height()));
            p.setPen(lightColor);
            p.drawText(rect, flags, text);
            p.restore();
        }
    };

    // Allocate the right side for percentage + the real Cancel button, with
    // a 10px gutter before the label region. The label is elided into the
    // remaining left width so it can never stomp the controls.
    const QFont   labelFont(Fonts::MONO, 8);
    const QFontMetrics labelFm(labelFont);

    const QString pctText = m_indeterminate
        ? QString() : QString("%1%").arg((int)m_value);
    const int pctW = pctText.isEmpty() ? 0 : labelFm.horizontalAdvance(pctText);
    const int cancelW = m_cancelable ? m_cancelButton->width() + 6 : 0;
    const int gapAfterPct = (pctW && cancelW) ? 8 : 0;
    const int gutter      = 10;                           // label vs readouts gap
    const int rightReserve = 8 + cancelW + gapAfterPct + pctW
                           + (pctW ? gutter : 0);

    // Label text
    if (!m_label.isEmpty()) {
        p.setFont(labelFont);
        QRect labelRect = r.adjusted(8, 0, -rightReserve, 0);
        if (labelRect.width() < 4) labelRect.setWidth(4);
        const QString elided = labelFm.elidedText(
            m_label, Qt::ElideRight, labelRect.width());
        drawSplit(labelRect, Qt::AlignVCenter | Qt::AlignLeft, elided,
                  darkPen, lightLabelPen);
    }

    // Percentage sits just left of Cancel when both are shown; otherwise
    // it right-aligns at the bar's right edge.
    if (!pctText.isEmpty()) {
        p.setFont(labelFont);
        const int rightPad = 8 + cancelW + gapAfterPct;
        drawSplit(r.adjusted(8, 0, -rightPad, 0),
                  Qt::AlignVCenter | Qt::AlignRight, pctText,
                  darkPen, lightPctPen);
    }

}

void ArmisticeProgressBar::resizeEvent(QResizeEvent* event) {
    QProgressBar::resizeEvent(event);
    const int margin = 2;
    const int buttonHeight = qMax(0, height() - 2 * margin);
    m_cancelButton->setGeometry(
        qMax(margin, width() - m_cancelButton->width() - margin),
        margin, m_cancelButton->width(), buttonHeight);
}

// ══════════════════════════════════════════════════════════════════════════
// STATUS BAR
// ══════════════════════════════════════════════════════════════════════════

ParamSlider::ParamSlider(const QString &label, double value,
                         double minV, double maxV, int decimals,
                         QWidget *parent)
    : QWidget(parent), m_decimals(qBound(0, decimals, 8)) {
    m_scale = std::pow(10.0, m_decimals);
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    auto *name = new QLabel(label);
    name->setFixedWidth(70);
    name->setStyleSheet(labelCss(LabelRole::MonoStat, Palette::CINIS));
    lay->addWidget(name);

    m_slider = new QSlider(Qt::Horizontal);
    m_slider->setRange(qRound(minV * m_scale), qRound(maxV * m_scale));
    m_slider->setAccessibleName(label);
    name->setBuddy(m_slider);
    m_default = qRound(value * m_scale);
    m_slider->setValue(m_default);
    lay->addWidget(m_slider, 1);

    m_value = new QLabel(QString::number(this->value(), 'f', m_decimals));
    m_value->setFixedWidth(65);
    m_value->setStyleSheet(labelCss(LabelRole::MonoStat, Palette::ARGENT));
    lay->addWidget(m_value);

    connect(m_slider, &QSlider::valueChanged,
            this, &ParamSlider::onSliderChanged);
}

double ParamSlider::value() const {
    return m_slider->value() / m_scale;
}

void ParamSlider::setAccent(const QColor &accent) {
    m_slider->setStyleSheet(Armistice::sliderCss(accent));
}

void ParamSlider::resetToDefault() {
    m_slider->setValue(m_default);
}

void ParamSlider::onSliderChanged(int v) {
    const double real = v / m_scale;
    m_value->setText(QString::number(real, 'f', m_decimals));
    emit changed();
}

QWidget* SliderRow::readout(QSlider* slider, QLabel* value, int valueWidth,
                            QLabel* label, bool fixedWidth)
{
    auto* row = new QWidget;
    row->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    if (label) {
        label->setBuddy(slider);
        if (slider->accessibleName().isEmpty()) slider->setAccessibleName(label->text());
        layout->addWidget(label);
    }
    layout->addWidget(slider, 1);
    if (fixedWidth) value->setFixedWidth(valueWidth);
    else value->setMinimumWidth(valueWidth);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layout->addWidget(value);
    return row;
}

QWidget* SliderRow::editable(QSlider* slider, QLabel* label, QLineEdit* input, bool compact)
{
    auto* row = new QWidget;
    auto* layout = new QVBoxLayout(row);
    layout->setSpacing(compact ? 4 : 2);
    if (compact) layout->setContentsMargins(0, 2, 0, 2);
    auto* header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    label->setBuddy(input);
    if (input->accessibleName().isEmpty()) input->setAccessibleName(label->text());
    if (slider->accessibleName().isEmpty()) slider->setAccessibleName(label->text());
    input->setAlignment(Qt::AlignRight);
    header->addWidget(label);
    if (!compact) header->addStretch(1);
    header->addWidget(input);
    layout->addLayout(header);
    layout->addWidget(slider);
    return row;
}

QSlider* SliderRow::labeled(QVBoxLayout* target, const QString& name, int maximum)
{
    auto* layout = new QHBoxLayout;
    auto* label = new QLabel(name);
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, maximum);
    slider->setAccessibleName(name);
    label->setBuddy(slider);
    layout->addWidget(label);
    layout->addWidget(slider, 1);
    target->addLayout(layout);
    return slider;
}

void ArmisticeStatusBar::setPhaseColor(QLabel* label, const QColor& color,
                                       int weight, double tracking)
{
    // A few studios put the phase next to a live counter. Reuse their
    // existing label so switching states never inserts a second status row.
    if (!label) return;
    const auto css = labelCss(LabelRole::Caption, color, 11, weight, tracking);
    if (label->styleSheet() != css) label->setStyleSheet(css);
}

ArmisticeStatusBar::ArmisticeStatusBar(QWidget* parent) : QWidget(parent)
{
    setFixedHeight(22);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(12, 0, 12, 0);
    layout->setSpacing(8);

    QString css = QString("color: %1; font-family: %2; font-size: 11px; "
        "letter-spacing: 0.5px; background: transparent; border: none;")
        .arg(toHex(Theme::DIM), Fonts::LIGHT_CHAIN);

    m_leftLbl = new QLabel;
    m_leftLbl->setStyleSheet(css);
    layout->addWidget(m_leftLbl, 1);

    m_rightLbl = new QLabel;
    m_rightLbl->setStyleSheet(css);
    m_rightLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layout->addWidget(m_rightLbl);

    setStyleSheet(QString("background: %1; border-top: 1px solid %2;")
        .arg(toHex(Expansion::VELUM()), toHex(Expansion::FILUM())));
}

void ArmisticeStatusBar::setStatus(const QString& text) { m_leftLbl->setText(text); }
void ArmisticeStatusBar::setRight(const QString& text) { m_rightLbl->setText(text); }

// ══════════════════════════════════════════════════════════════════════════
// IDENTITY HEADER -- canonical brand block for app sidebars.
// ══════════════════════════════════════════════════════════════════════════

// LAT -> human-readable common name. Falls back to the LAT itself for
// unknown identities so we never render an empty sub-label.
static QString identityCommonName(const QString& lat) {
    static const QMap<QString, QString> names = {
        // 16 core FERRUM / ANIMA apps first-pass identities
        {"CUSTOS",       "THE STEWARD"},
        {"ARCHITECTUS",  "THE ARCHITECT"},
        {"INTERPRES",    "THE INTERPRETER"},
        {"RETICULUM",    "THE WEB"},
        {"SOLUTOR",      "THE SOLVER"},
        {"PRISMA",       "THE PRISM"},
        {"REFORMATOR",   "THE REFORMER"},
        {"ALCHYMISTA",   "THE ALCHEMIST"},
        {"PRAEFECTUS",   "THE PREFECT"},
        {"ABYSSUS",      "THE ABYSS"},
        {"PROFUNDUM",    "THE DEEP"},
        {"CATALYSIS",    "THE CATALYST"},
        {"LUCERNA",      "THE LANTERN"},
        {"MERCURIUS",    "THE MESSENGER"},
        {"AURORA",       "THE DAWN"},
        {"MYSTICUS",     "THE PROGNOSTICATOR"},
        // Theorem / hermetic principals
        {"NOVATOR",      "THE MAVERICK"},
        {"REGNATOR",     "THE SOVEREIGN"},
        {"PHOENIX",      "THE PHOENIX"},
        {"ILLUMINATOR",  "THE ILLUMINATOR"},
        {"CHRYSOPOEIA",  "THE GOLD-MAKER"},
        {"ARGENTUM",     "THE SILVER"},
        {"FERRUM",       "THE IRON"},
        {"PALLOR",       "THE PALE"},
        {"DRACO",        "THE DRAGON"},
        {"NIHIL",        "THE VOID"},
        {"ENTROPIA",     "THE UNRAVELLED"},
        {"SIMULACRUM",   "THE IMAGE"},
        {"HIPPASUS",     "THE IRRATIONAL"},
        {"CURATOR",      "THE CURATOR"},
        {"MOTOR PRIMUS", "THE PRIME MOVER"},
    };
    auto it = names.constFind(lat.toUpper());
    return it == names.constEnd() ? lat : it.value();
}

namespace {

class IdentityNameLabel final : public QLabel {
public:
    explicit IdentityNameLabel(const QString& name, QWidget* parent)
        : QLabel(name, parent)
    {
        setObjectName(QStringLiteral("identityName"));
        setTextFormat(Qt::PlainText);
        setAlignment(Qt::AlignCenter);
        setWordWrap(true);
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        fitName(236);
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        if (event->size().width() != event->oldSize().width())
            fitName(event->size().width());
    }

private:
    void fitName(int available)
    {
        QFont face;
        face.setFamilies({QStringLiteral("Cinzel"), QStringLiteral("Georgia"),
                          QStringLiteral("serif")});
        face.setWeight(QFont::Bold);
        // Keep the approved 24px / 3px treatment whenever it fits. Tighten
        // long names before reducing their size; wrapping remains a fallback.
        for (int size = 24; size >= 16; --size) {
            face.setPixelSize(size);
            for (int tracking = 3; tracking >= 1; --tracking) {
                face.setLetterSpacing(QFont::AbsoluteSpacing, tracking);
                if (QFontMetrics(face).horizontalAdvance(text()) <= available - 2) {
                    setFont(face);
                    return;
                }
            }
        }
        setFont(face);
    }
};

class IdentityDiamondDivider final : public QWidget {
public:
    explicit IdentityDiamondDivider(const QColor& accent, QWidget* parent)
        : QWidget(parent), m_accent(accent)
    {
        setObjectName(QStringLiteral("identityDivider"));
        setFixedHeight(12);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const bool contrast = Armistice::prefersHighContrast();
        const QColor ink = contrast ? palette().color(QPalette::WindowText) : m_accent;
        const QColor rule = contrast ? ink : Armistice::Theme::BORDER;
        const double cx = width() / 2.0;
        const double cy = height() / 2.0;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(rule, 1.0));
        if (cx > 19.0) {
            painter.drawLine(QPointF(0, cy), QPointF(cx - 19, cy));
            painter.drawLine(QPointF(cx + 19, cy), QPointF(width(), cy));
        }
        painter.setPen(QPen(ink, 1.0));
        painter.setBrush(Qt::NoBrush);
        QPolygonF diamond;
        diamond << QPointF(cx, cy - 5) << QPointF(cx + 5, cy)
                << QPointF(cx, cy + 5) << QPointF(cx - 5, cy);
        painter.drawPolygon(diamond);
    }

private:
    QColor m_accent;
};

} // namespace

ArmisticeIdentityHeader::ArmisticeIdentityHeader(const QString& appName,
                                                  const QString& identityLat,
                                                  QWidget* parent)
    : QWidget(parent)
{
    setObjectName("identityHeader");
    const auto colors = identityColors(identityLat);
    const bool contrast = prefersHighContrast();
    const QColor c1 = contrast ? palette().color(QPalette::WindowText) : colors.first;
    setToolTip(identityLat.toUpper());
    setAccessibleName(QStringLiteral("%1 / %2").arg(appName, identityLat.toUpper()));
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setStyleSheet(QStringLiteral("background: transparent; border: none;"));

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    auto* sigil = new ArmisticeSigil(identityLat, c1, 56, this);
    sigil->setObjectName(QStringLiteral("identitySigil"));
    lay->addWidget(sigil, 0, Qt::AlignHCenter);
    lay->addSpacing(6);

    /* Canonical ARMISTICE title serif per the typography system
       (see CLAUDE.md / armistice_protocol.md):
         Titles/headers : Cinzel (HTML) / Cinzel (PDF)
       Georgia is the canonical Windows-system fallback -- it reads as
       carved like Cinzel but is installed by default. */
    auto* brand = new IdentityNameLabel(appName.toUpper(), this);
    brand->setStyleSheet(QString(
        "color: %1; font-family: 'Cinzel', Georgia, serif; font-weight: 700; "
        "border: none; background: transparent;")
        .arg(toHex(c1)));
    lay->addWidget(brand);
    lay->addSpacing(3);

    const QString common = identityCommonName(identityLat);
    const QString subText = common == identityLat.toUpper()
        ? common : QString("%1 / %2").arg(identityLat.toUpper(), common);
    auto* sub = new QLabel(subText, this);
    sub->setObjectName(QStringLiteral("identitySubtitle"));
    sub->setTextFormat(Qt::PlainText);
    sub->setAlignment(Qt::AlignCenter);
    sub->setWordWrap(true);
    sub->setMinimumWidth(0);
    sub->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    sub->setStyleSheet(QString(
        "color: %1; font-family: 'JetBrains Mono', 'Consolas', monospace; font-size: 10px; "
        "letter-spacing: 1px; border: none; background: transparent;")
        .arg(toHex(contrast ? c1 : QColor("#96909B"))));
    lay->addWidget(sub);
    lay->addSpacing(8);
    lay->addWidget(new IdentityDiamondDivider(colors.second, this));
}

// ══════════════════════════════════════════════════════════════════════════
// enhanceSlider -- Drop-in QoL upgrade for any QSlider
// ══════════════════════════════════════════════════════════════════════════

namespace {

class SliderEnhancer : public QObject {
public:
    explicit SliderEnhancer(QSlider* s, int def, int step)
        : QObject(s), m_slider(s), m_default(def), m_step(step) {}

    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (obj != m_slider) return false;
        const int lo = m_slider->minimum();
        const int hi = m_slider->maximum();
        const int span = hi - lo;
        if (span <= 0) return false;
        const int baseStep = (m_step > 0) ? m_step
                                          : std::max(1, span / 50);   /* ~2% */
        if (ev->type() == QEvent::Wheel) {
            auto* we = static_cast<QWheelEvent*>(ev);
            const int dy = we->angleDelta().y();
            if (std::abs(dy) < 1) return false;
            int step = baseStep;
            if (we->modifiers() & Qt::ShiftModifier)   step = std::max(1, baseStep / 4);
            if (we->modifiers() & Qt::ControlModifier) step = baseStep * 4;
            const int sign = (dy > 0) ? 1 : -1;
            const int cur = m_slider->value();
            const int target = std::clamp(cur + sign * step, lo, hi);
            m_slider->setValue(target);
            we->accept();
            return true;
        }
        if (ev->type() == QEvent::MouseButtonDblClick) {
            m_slider->setValue(std::clamp(m_default, lo, hi));
            ev->accept();
            return true;
        }
        return false;
    }

private:
    QSlider* m_slider = nullptr;
    int m_default = 0;
    int m_step    = 0;
};

}  // namespace

::QSlider* enhanceSlider(::QSlider* slider, int defaultValue, int step) {
    if (!slider) return slider;
    /* Dedup: callers may invoke enhanceSlider twice on the same slider
       (theme reload, late re-styling). Without this guard each call
       installs another SliderEnhancer event filter; wheel events then
       fire N handlers and the value jumps N×step per scroll tick. */
    if (slider->property("_armEnhanced").toBool()) return slider;
    slider->setProperty("_armEnhanced", true);

    auto* e = new SliderEnhancer(slider, defaultValue, step);
    slider->installEventFilter(e);
    /* Don't stomp a tooltip the caller may have already set — append
       only when empty. */
    if (slider->toolTip().isEmpty()) {
        slider->setToolTip("Wheel to adjust  ·  Shift=fine  Ctrl=coarse  ·  Dbl-click resets");
    }
    return slider;
}

// ══════════════════════════════════════════════════════════════════════════
// toggleSidebar -- Animated collapse / restore
// ══════════════════════════════════════════════════════════════════════════

void toggleSidebar(QFrame* sidebar, int collapsedWidth) {
    if (!sidebar) return;

    /* The sidebar was constructed with setFixedWidth(W). That lock
       prevented previous revisions of this function from animating
       cleanly — maximumWidth() stayed == W between toggles regardless
       of actual widget width, so the collapsed-state detector based on
       maximumWidth() could desync from reality. We now detect via the
       laid-out width() and re-establish the fixed-width lock after the
       animation completes. Animation runs on a mid-pass "_animWidth"
       dynamic property; both min and max are driven in lockstep by a
       valueChanged slot so intermediate frames are clean. */

    /* Guard against double-invocations mid-animation. */
    if (sidebar->property("_ArmSidebarAnimating").toBool()) return;

    /* Remember the original expanded width on the first toggle. */
    const QVariant stored = sidebar->property("_ArmExpandedWidth");
    const int current  = sidebar->width();
    const int expanded = stored.isValid()
        ? stored.toInt()
        : (current > collapsedWidth + 4 ? current : 340);
    if (!stored.isValid()) sidebar->setProperty("_ArmExpandedWidth", expanded);

    /* Detect collapsed state via actual painted width, not maxWidth —
       setFixedWidth makes maxWidth unreliable as a proxy. */
    const bool isCollapsed = (current <= collapsedWidth + 4);
    const int  target      = isCollapsed ? expanded : collapsedWidth;
    if (target == current) return;

    /* Release the fixed-width lock so min/max can diverge during the
       animation. We'll re-lock via setFixedWidth at the end. */
    sidebar->setMinimumWidth(0);
    sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
    sidebar->setProperty("_ArmSidebarAnimating", true);

    auto* anim = new QPropertyAnimation(sidebar, "maximumWidth", sidebar);
    anim->setDuration(220);
    anim->setStartValue(current);
    anim->setEndValue(target);
    anim->setEasingCurve(QEasingCurve::InOutCubic);

    /* Mirror the maximum-width tween onto minimum-width every frame so
       the sidebar's actual width tracks the animation. A parallel
       QPropertyAnimation on minimumWidth can drift by a pixel on some
       frames — one animation driving both properties is tighter. */
    QObject::connect(anim, &QPropertyAnimation::valueChanged,
                     sidebar, [sidebar](const QVariant& v) {
        sidebar->setMinimumWidth(v.toInt());
    });

    /* Re-lock via setFixedWidth on completion. Restores the invariant
       every caller expects and flushes any pixel-off states from the
       animation tween. */
    QObject::connect(anim, &QPropertyAnimation::finished,
                     sidebar, [sidebar, target]() {
        sidebar->setFixedWidth(target);
        sidebar->setProperty("_ArmSidebarAnimating", false);
        sidebar->updateGeometry();
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

// ══════════════════════════════════════════════════════════════════════════
// ArmisticeChatView -- Reusable chat / dialogue pane with chip bubbles
// ══════════════════════════════════════════════════════════════════════════

ArmisticeChatView::ArmisticeChatView(const QString& identityLat, QWidget* parent)
    : QWidget(parent)
{
    auto [c1, c2] = identityColors(identityLat);
    m_c1 = c1;
    m_c2 = c2;

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setStyleSheet(QString(
        "QScrollArea { background: %1; border: none; }"
        "QScrollBar:vertical { background: transparent; width: 6px; margin: 4px 0; }"
        "QScrollBar::handle:vertical { background: rgba(255,255,255,0.14);"
        "  border-radius: 3px; min-height: 32px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
    ).arg(toHex(Palette::STYGIAN)));
    outer->addWidget(m_scroll);

    m_host = new QWidget;
    m_host->setStyleSheet("background: transparent;");
    m_layout = new QVBoxLayout(m_host);
    m_layout->setContentsMargins(26, 22, 26, 22);
    m_layout->setSpacing(14);
    m_layout->addStretch(1);
    m_scroll->setWidget(m_host);

    // Notch-wheel input glides instead of stepping (armistice_motion).
    installSmoothScroll(m_scroll);
}

void ArmisticeChatView::setAccent(const QColor& c1, const QColor& c2) {
    m_c1 = c1; m_c2 = c2;
}

void ArmisticeChatView::setMaxBubbleWidth(int px) {
    m_maxWidth = std::max(200, px);
}

void ArmisticeChatView::setOtherFont(const QFont& font) {
    m_otherFont = font;
    m_otherFontSet = true;
}

void ArmisticeChatView::scrollToBottom() {
    /* Defer so the new bubble has been measured + laid out. */
    QTimer::singleShot(0, this, [this]() {
        if (!m_scroll) return;
        auto* sb = m_scroll->verticalScrollBar();
        if (sb) sb->setValue(sb->maximum());
    });
}

void ArmisticeChatView::clearBubbles() {
    if (!m_layout) return;
    while (m_layout->count() > 1) {
        auto* item = m_layout->takeAt(0);
        if (!item) continue;
        if (auto* w = item->widget()) w->deleteLater();
        delete item;
    }
}

void ArmisticeChatView::addSelfBubble(const QString& text) {
    auto* rowW = new QWidget;
    rowW->setStyleSheet("background: transparent;");
    auto* row = new QHBoxLayout(rowW);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    /* Three-tier length-bucket sizing for self bubbles. Short messages
       read as declarations — big + bold; medium is conversational;
       long settles to a readable body size. Bucket thresholds at 30
       and 90 chars (the "3/6/9" scale: short/medium/long split). */
    const int len = text.length();
    int    fontPt, padV, padH, minW, weight;
    if (len <= 30)        { fontPt = 20; padV = 12; padH = 18; minW = 420; weight = 700; }
    else if (len <= 90)   { fontPt = 15; padV = 10; padH = 16; minW = 320; weight = 600; }
    else                  { fontPt = 13; padV = 9;  padH = 14; minW = 260; weight = 500; }

    auto* chip = new QFrame;
    chip->setObjectName("armSelfChip");
    const int selfMax = m_maxWidth - 80;
    chip->setMaximumWidth(selfMax);
    chip->setMinimumWidth(std::min(selfMax, minW));
    chip->setStyleSheet(QString(
        "QFrame#armSelfChip {"
        "  background-color: %1;"
        "  border: 1px solid %2;"
        "  border-right: 3px solid rgba(255,255,255,0.22);"
        "  border-top: 1px solid rgba(255,255,255,0.12);"
        "  border-radius: 6px;"
        "}"
    ).arg(toHex(Palette::SERAPH)).arg(toHex(Palette::EIGENGRAU)));

    auto* cLay = new QHBoxLayout(chip);
    cLay->setContentsMargins(padH, padV, padH, padV);

    auto* lbl = new QLabel(text);
    lbl->setWordWrap(true);
    lbl->setStyleSheet(QString(
        "QLabel { background: transparent; border: none; color: %1;"
        "  font-family: 'Inter', 'Segoe UI', sans-serif;"
        "  font-size: %2px; font-weight: %3; }"
    ).arg(toHex(Palette::PRUINA)).arg(fontPt).arg(weight));
    cLay->addWidget(lbl);

    row->addStretch(1);
    row->addWidget(chip);

    m_layout->insertWidget(m_layout->count() - 1, rowW);
    scrollToBottom();
}

void ArmisticeChatView::addOtherBubble(const QString& text, const QString& subline) {
    auto* rowW = new QWidget;
    rowW->setStyleSheet("background: transparent;");
    auto* row = new QHBoxLayout(rowW);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    /* Three-tier length-bucket sizing for oracle bubbles. Short
       utterances get the pronouncement treatment — large, wide, bold;
       medium oracular weight; long prophecies trim down to readable
       body size so the wall-of-text doesn't dominate the chat. The
       "3/6/9" tiers split at 40 and 160 chars. Strip HTML tags from
       length count — color-coded glossolalia includes markup that
       shouldn't inflate the bucket (e.g. "<span style='color:#HEX'>"
       weighs heavily but reads as few visible chars). */
    /* Compile the tag-strip pattern once per process — construction +
       parse of a QRegularExpression is non-trivial, and chat views
       receive rapid sequences of additions where each call would
       otherwise re-parse the same literal. */
    static const QRegularExpression kStripTagRe(QStringLiteral("<[^>]*>"));
    QString plain = text;
    plain.remove(kStripTagRe);
    const int len = plain.length();
    int fontPt, padV, padH, minW, weight, letterSp;
    if (len <= 40)        { fontPt = 24; padV = 18; padH = 22; minW = 560; weight = 700; letterSp = 2; }
    else if (len <= 160)  { fontPt = 16; padV = 13; padH = 18; minW = 480; weight = 700; letterSp = 1; }
    else                  { fontPt = 13; padV = 11; padH = 16; minW = 420; weight = 600; letterSp = 1; }

    auto* chip = new QFrame;
    chip->setObjectName("armOtherChip");
    chip->setMaximumWidth(m_maxWidth);
    chip->setMinimumWidth(std::min(m_maxWidth, minW));
    chip->setStyleSheet(QString(
        "QFrame#armOtherChip {"
        "  background-color: #0B0910;"
        "  border: 1px solid rgba(%1,%2,%3, 0.35);"
        "  border-left: 3px solid rgba(%1,%2,%3, 0.85);"
        "  border-top: 1px solid rgba(255,255,255,0.18);"
        "  border-radius: 6px;"
        "}"
    ).arg(m_c1.red()).arg(m_c1.green()).arg(m_c1.blue()));

    auto* cLay = new QVBoxLayout(chip);
    cLay->setContentsMargins(padH, padV, padH, padV);
    cLay->setSpacing(0);

    auto* body = new QLabel(text);
    body->setWordWrap(true);
    body->setStyleSheet(QString(
        "QLabel { background: transparent; border: none; color: %1;"
        "  font-family: 'Cinzel', Georgia, serif; font-size: %2px;"
        "  font-weight: %3; }"
    ).arg(toHex(m_c1)).arg(fontPt).arg(weight));
    if (m_otherFontSet) {
        /* Caller provided an override font — honor it but still scale
           the point size by the bucket. Keeps identity-per-app font
           choice while obeying the length-bucket hierarchy. */
        QFont f = m_otherFont;
        f.setPointSize(fontPt);
        f.setWeight(static_cast<QFont::Weight>(weight));
        f.setLetterSpacing(QFont::AbsoluteSpacing, letterSp);
        body->setFont(f);
    } else {
        QFont f = body->font();
        f.setFamilies({"Cinzel", "Georgia", "serif"});
        f.setPointSize(fontPt);
        f.setWeight(static_cast<QFont::Weight>(weight));
        f.setLetterSpacing(QFont::AbsoluteSpacing, letterSp);
        body->setFont(f);
    }
    cLay->addWidget(body);

    if (!subline.isEmpty()) {
        auto* sub = new QLabel(subline);
        sub->setAlignment(Qt::AlignLeft);
        sub->setStyleSheet(QString(
            "QLabel { color: rgba(%1,%2,%3, 0.55);"
            "  background: transparent; border: none;"
            "  font-family: 'JetBrains Mono', 'Consolas', monospace; font-size: 9px;"
            "  padding-top: 6px; }"
        ).arg(m_c1.red()).arg(m_c1.green()).arg(m_c1.blue()));
        cLay->addWidget(sub);
    }

    row->addWidget(chip);
    row->addStretch(1);

    m_layout->insertWidget(m_layout->count() - 1, rowW);
    scrollToBottom();
}

// ── ArmisticeDisclosure ────────────────────────────────────────────────

ArmisticeDisclosure::ArmisticeDisclosure(const QString& title,
                                         const QString& subtitle,
                                         const QColor& accent,
                                         QWidget* parent)
    : QFrame(parent),
      m_title(title),
      m_subtitle(subtitle),
      m_accent(accent.isValid() ? accent : QColor("#5A7EE6"))
{
    ensureArmisticeWidgetAccessibilityFactory();
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_StyledBackground, true);
    if (Armistice::prefersHighContrast()) {
        const QPalette systemPalette = palette();
        setStyleSheet(QStringLiteral(
            "ArmisticeDisclosure { background:%1; border:1px solid %2; }"
        ).arg(toHex(systemPalette.color(QPalette::Base)),
              toHex(systemPalette.color(QPalette::Text))));
    } else {
        setStyleSheet(QString(
            "ArmisticeDisclosure { background: %1; border: 1px solid %2; }"
        ).arg(toHex(QColor(0x10, 0x10, 0x18)))
         .arg(toHex(QColor(0x2A, 0x2A, 0x35))));
    }

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 6, 8, 8);
    lay->setSpacing(4);

    m_headerButton = new QToolButton;
    m_headerButton->setObjectName(QStringLiteral("disclosureButton"));
    m_headerButton->setProperty(kDisclosureButtonProperty, true);
    m_headerButton->setCheckable(true);
    m_headerButton->setChecked(false);
    m_headerButton->setAutoRaise(true);
    m_headerButton->setCursor(Qt::PointingHandCursor);
    m_headerButton->setFocusPolicy(Qt::StrongFocus);
    m_headerButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    if (Armistice::prefersHighContrast()) {
        const QString focus = toHex(palette().color(QPalette::Highlight));
        m_headerButton->setStyleSheet(QStringLiteral(
            "QToolButton#disclosureButton { background:transparent; "
            "border:1px solid transparent; text-align:left; padding:1px; }"
            "QToolButton#disclosureButton:focus { border:2px solid %1; }"
        ).arg(focus));
    } else {
        const QString focus = ensureContrast(
            m_accent, QColor(0x10, 0x10, 0x18), 3.0);
        m_headerButton->setStyleSheet(QStringLiteral(
            "QToolButton#disclosureButton { background:transparent; "
            "border:1px solid transparent; text-align:left; padding:1px; }"
            "QToolButton#disclosureButton:focus { border:1px solid %1; }"
        ).arg(focus));
    }

    auto* headerLayout = new QHBoxLayout(m_headerButton);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(0);
    m_header = new QLabel(m_headerButton);
    m_header->setCursor(Qt::PointingHandCursor);
    m_header->setTextFormat(Qt::RichText);
    m_header->setWordWrap(false);
    m_header->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_header->setFocusPolicy(Qt::NoFocus);
    m_header->setStyleSheet("QLabel { background: transparent; border: none; }");
    headerLayout->addWidget(m_header, 1);
    lay->addWidget(m_headerButton);

    connect(m_headerButton, &QToolButton::toggled,
            this, &ArmisticeDisclosure::setExpanded);

    m_bodyHost = new QWidget;
    m_bodyHost->setVisible(false);
    auto* bodyLay = new QVBoxLayout(m_bodyHost);
    bodyLay->setContentsMargins(0, 4, 0, 0);
    bodyLay->setSpacing(0);
    lay->addWidget(m_bodyHost);

    rebuildHeader();
}

void ArmisticeDisclosure::setBody(QWidget* body) {
    if (m_body) {
        m_bodyHost->layout()->removeWidget(m_body);
        m_body->deleteLater();
    }
    m_body = body;
    if (m_body) {
        m_bodyHost->layout()->addWidget(m_body);
    }
}

void ArmisticeDisclosure::setSubtitle(const QString& subtitle) {
    m_subtitle = subtitle;
    rebuildHeader();
    QAccessibleEvent event(m_headerButton, QAccessible::DescriptionChanged);
    QAccessible::updateAccessibility(&event);
}

void ArmisticeDisclosure::setExpanded(bool expanded) {
    if (m_expanded == expanded) return;
    m_expanded = expanded;
    if (m_headerButton->isChecked() != expanded) {
        const QSignalBlocker blocker(m_headerButton);
        m_headerButton->setChecked(expanded);
    }
    m_bodyHost->setVisible(expanded);
    rebuildHeader();

    QAccessible::State changed;
    changed.expanded = true;
    changed.collapsed = true;
    QAccessibleStateChangeEvent event(m_headerButton, changed);
    QAccessible::updateAccessibility(&event);
    emit toggled(expanded);
}

void ArmisticeDisclosure::rebuildHeader() {
    const QString chevron = m_expanded ? QStringLiteral("-") : QStringLiteral("+");
    QString sub;
    if (!m_subtitle.isEmpty()) {
        const QColor subtitleColor = Armistice::prefersHighContrast()
            ? palette().color(QPalette::Text) : Theme::DIM;
        sub = QString(" <span style=\"color: %1;\">&middot; %2</span>")
                  .arg(toHex(subtitleColor))
                  .arg(m_subtitle.toHtmlEscaped());
    }
    const QColor titleColor = Armistice::prefersHighContrast()
        ? palette().color(QPalette::Text)
        : QColor(ensureContrast(m_accent, QColor(0x10, 0x10, 0x18), 4.5));
    QString html = QString(
        "<span style=\"color: %1; font-family: %2; font-size: 12px;\">%3 %4%5</span>"
    ).arg(toHex(titleColor))
     .arg(Armistice::Fonts::MONO_CHAIN)
     .arg(chevron)
     .arg(m_title.toHtmlEscaped())
     .arg(sub);
    m_header->setText(html);
    m_headerButton->setAccessibleName(m_title);
    const QString state = m_expanded
        ? QStringLiteral("Expanded; activate to collapse")
        : QStringLiteral("Collapsed; activate to expand");
    m_headerButton->setAccessibleDescription(
        m_subtitle.isEmpty() ? state
                             : QStringLiteral("%1. %2").arg(m_subtitle, state));
}

// ── ArmisticeToggle ────────────────────────────────────────────────────
// Sol/Luna on-brand on/off switch.

namespace { constexpr int kTogW = 56, kTogH = 28; }

static QColor lerpOpaqueColor(const QColor& a, const QColor& b, qreal t) {
    t = std::clamp<qreal>(t, 0.0, 1.0);
    return QColor(int(a.red()   + (b.red()   - a.red())   * t),
                  int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue()  + (b.blue()  - a.blue())  * t));
}

ArmisticeToggle::ArmisticeToggle(const QColor& accent, QWidget* parent)
    : QCheckBox(parent)
{
    m_accent = accent.isValid() ? accent : Palette::OPHANIM;   // Sol gold by default
    setFixedSize(kTogW, kTogH);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setTristate(false);
    setText(QStringLiteral("Toggle"));
    setAccessibleName(QStringLiteral("Toggle"));
    m_anim = new QPropertyAnimation(this, "knobPos", this);
    m_anim->setObjectName(QStringLiteral("toggleKnobAnimation"));
    m_anim->setDuration(150);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(this, &QCheckBox::toggled,
            this, &ArmisticeToggle::animateToChecked);
}

QSize ArmisticeToggle::sizeHint() const { return QSize(kTogW, kTogH); }

void ArmisticeToggle::setAccent(const QColor& accent) {
    if (accent.isValid()) { m_accent = accent; update(); }
}

void ArmisticeToggle::setCheckedSilent(bool on) {
    const QSignalBlocker blocker(this);
    QCheckBox::setChecked(on);
    m_anim->stop();
    m_knobPos = on ? 1.0 : 0.0;
    update();
}

void ArmisticeToggle::setChecked(bool on) {
    QCheckBox::setChecked(on);
}

void ArmisticeToggle::animateToChecked(bool checked) {
    m_anim->stop();
    const qreal target = checked ? 1.0 : 0.0;
    if (Armistice::prefersReducedMotion()) {
        setKnobPos(target);
        return;
    }
    m_anim->setStartValue(m_knobPos);
    m_anim->setEndValue(target);
    m_anim->start();
}

void ArmisticeToggle::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const qreal w = width(), h = height();
    const qreal r = h / 2.0;
    const qreal t = m_knobPos;                 // 0 = Luna/off, 1 = Sol/on

    if (Armistice::prefersHighContrast()) {
        const QPalette systemPalette = palette();
        const qreal kr = r - 3.0;
        const qreal kx = r + t * (w - 2.0 * r);

        p.setPen(QPen(systemPalette.color(QPalette::Text), 2));
        p.setBrush(systemPalette.color(QPalette::Base));
        p.drawRoundedRect(QRectF(1.0, 1.0, w - 2.0, h - 2.0),
                          r - 1.0, r - 1.0);

        p.setPen(QPen(systemPalette.color(QPalette::Text), 1));
        p.setBrush(t >= 0.5
            ? systemPalette.color(QPalette::Highlight)
            : systemPalette.color(QPalette::ButtonText));
        p.drawEllipse(QPointF(kx, h / 2.0), kr, kr);

        if (hasFocus()) {
            p.setPen(QPen(systemPalette.color(QPalette::Highlight), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(1.0, 1.0, w - 2.0, h - 2.0),
                              r - 1.0, r - 1.0);
        }
        return;
    }

    if (m_flat) {
        // Flat mode: monochrome argent — dim (off) sliding to bright silver
        // (on), no Sol/Luna glyphs. State reads from knob position + brightness.
        const QColor off   = Palette::CINIS;    // AA dim silver
        const QColor on    = Palette::ARGENT;   // #D8DDE6 bright silver
        const QColor metal = lerpOpaqueColor(off, on, t);

        // Track — near-void ground, argent hairline firming as it turns on.
        p.setPen(QPen(QColor(on.red(), on.green(), on.blue(), int(70 + 120 * t)), 1.2));
        p.setBrush(QColor(9, 8, 10, 235));
        p.drawRoundedRect(QRectF(0.8, 0.8, w - 1.6, h - 1.6), r - 0.8, r - 0.8);

        // Knob — plain argent circle, no rider glyph.
        const qreal kr = r - 3.0;
        const qreal kx = r + t * (w - 2.0 * r);
        p.setPen(QPen(QColor(0, 0, 0, 130), 1));
        p.setBrush(metal);
        p.drawEllipse(QPointF(kx, h / 2.0), kr, kr);

        if (hasFocus()) {
            p.setPen(QPen(QColor(on.red(), on.green(), on.blue(), 140), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(0.5, 0.5, w - 1.0, h - 1.0), r - 0.5, r - 0.5);
        }
        return;
    }

    // The alchemical metals -- Luna ARGENT (silver, off) fixed into Sol OPHANIM
    // (gold, on). FIXED colours, independent of the app accent (which only tints
    // the keyboard-focus ring), so the switch always reads silver → gold.
    const QColor luna  = Palette::ARGENT;    // #D8DDE6 silver
    const QColor sol   = Palette::OPHANIM;   // #E6C25A gold
    const QColor metal = lerpOpaqueColor(luna, sol, t);

    // Track -- near-void ground, metal border warming silver -> gold as it turns on.
    p.setPen(QPen(QColor(metal.red(), metal.green(), metal.blue(),
                         int(85 + 120 * t)), 1.3));
    p.setBrush(QColor(9, 8, 10, 235));
    p.drawRoundedRect(QRectF(0.8, 0.8, w - 1.6, h - 1.6), r - 0.8, r - 0.8);

    // Faint end-glyph hints: Luna ☽ left (silver), Sol ☉ right (gold).
    QFont gf = font();
    gf.setPixelSize(int(h * 0.46));
    p.setFont(gf);
    p.setPen(QColor(luna.red(), luna.green(), luna.blue(), 60));
    p.drawText(QRectF(0, 0, h, h), Qt::AlignCenter, QStringLiteral("☽"));   // ☽
    p.setPen(QColor(sol.red(), sol.green(), sol.blue(), 60));
    p.drawText(QRectF(w - h, 0, h, h), Qt::AlignCenter, QStringLiteral("☉")); // ☉

    // Knob -- slides Luna silver (off) -> Sol gold (on).
    const qreal kr = r - 3.0;
    const qreal kx = r + t * (w - 2.0 * r);
    QColor knobFill = metal;
    p.setPen(QPen(QColor(0, 0, 0, 130), 1));
    p.setBrush(knobFill);
    p.drawEllipse(QPointF(kx, h / 2.0), kr, kr);

    // Active glyph rides the knob, dark against the bright fill (☽ off / ☉ on).
    p.setPen(QColor(12, 10, 13));
    p.drawText(QRectF(kx - kr, 0, 2 * kr, h), Qt::AlignCenter,
               t < 0.5 ? QStringLiteral("☽") : QStringLiteral("☉"));

    // Keyboard-focus ring.
    if (hasFocus()) {
        p.setPen(QPen(QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 140), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(0.5, 0.5, w - 1.0, h - 1.0), r - 0.5, r - 0.5);
    }
}

}  // namespace Armistice
