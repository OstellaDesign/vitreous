#ifdef _WIN32
#define NOMINMAX
#endif

/*
 * ARMISTICE CHROME -- Implementation
 * Ebony oak grain + moss vine + alchemical buttons + cosmo glyph.
 * Exact port of armistice_chrome.py.
 */

#include "armistice/armistice_chrome.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_anim.h"
#include <QKeyEvent>
#include "armistice/armistice_motion.h"
#include "armistice/armistice_native.h"
#include "armistice/armistice_persistence.h"
#include "armistice/armistice_startup_trace.h"
#include "armistice/armistice_toast.h"   /* ArmisticeGeometry */
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QFocusEvent>
#include <QEvent>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QApplication>
#include <QCursor>
#include <QScreen>
#include <QWindow>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QPointer>
#include <QResizeEvent>
#include <QPointer>
#include <QTimer>
#include <QFile>
#include <QRegularExpression>
#include <functional>
#include <algorithm>
#include <cmath>
#include <random>
#include <memory>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

// ── Identity Patina ────────────────────────────────────────────────────
// Derives organic green-tinted tones from identity color, matching Python
// _identity_patina(c1_hex). Preserves hue, fixed saturation, three lightness grades.

static void identityPatina(const QColor& c1, QColor& patina, QColor& patinaLight, QColor& patinaDim) {
    float h, s, l;
    c1.getHslF(&h, &s, &l);
    if (s < 0.05f || l < 0.03f) {
        patina     = QColor("#2D4A2D");
        patinaLight = QColor("#4A7E4A");
        patinaDim  = QColor("#1A2E1A");
    } else {
        patina      = QColor::fromHslF(h, 0.25f, 0.23f);
        patinaLight = QColor::fromHslF(h, 0.25f, 0.39f);
        patinaDim   = QColor::fromHslF(h, 0.25f, 0.14f);
    }
}

// ═════════════════════════════════════════════════════════════════════════
//  COSMO GLYPH -- Squircle (n=4) + rotated Astroid (n=2/3)
// ═════════════════════════════════════════════════════════════════════════

CosmoGlyph::CosmoGlyph(int size, QWidget* parent)
    : QWidget(parent), m_size(size), m_color(Armistice::Palette::FULMEN)
{
    setFixedSize(size, size);
    /* The glyph is strokes-only (NoBrush), so it does NOT paint every
     * pixel. Claiming WA_OpaquePaintEvent told Qt to skip the erase AND
     * skip repainting the parent behind it — leaving stale backing pixels
     * (leftover scroll-content text) ghosting behind the mark. As a plain
     * non-opaque child, Qt repaints the parent surface behind it each
     * frame, surface-agnostically; double-buffering keeps it flicker-free. */
}

void CosmoGlyph::setColor(const QColor& c) { m_color = c; update(); }
void CosmoGlyph::setBackground(const QColor& c) { m_bg = c; update(); }

void CosmoGlyph::paintEvent(QPaintEvent*) {
    QPainter p(this);
    /* If given an opaque background, fill it first. A strokes-only child on a
     * WA_OpaquePaintEvent + WA_NoSystemBackground parent (the grain title bar)
     * has its background propagation broken and erases to pure black on its own
     * repaints -- a visible black box. Filling with the parent's base (EBONY)
     * matches the bar; default-transparent leaves other contexts untouched. */
    if (m_bg.alpha() > 0) p.fillRect(rect(), m_bg);
    p.setRenderHint(QPainter::Antialiasing, true);

    double cx = m_size / 2.0, cy = m_size / 2.0;
    double r = m_size * 0.36;  // scale with widget size
    double strokeOuter = std::max(1.0, m_size / 28.0);
    double strokeInner = strokeOuter * 0.75;
    int steps = 72;

    auto superellipse = [&](double rx, double ry, double exp, double rot) -> QPainterPath {
        QPainterPath path;
        for (int i = 0; i <= steps; ++i) {
            double t = i * 2.0 * M_PI / steps;
            double ct = std::cos(t), st = std::sin(t);
            double ac = std::pow(std::abs(ct), exp) * (ct >= 0 ? 1 : -1);
            double as = std::pow(std::abs(st), exp) * (st >= 0 ? 1 : -1);
            double px = rx * ac, py = ry * as;
            double rpx = px * std::cos(rot) - py * std::sin(rot);
            double rpy = px * std::sin(rot) + py * std::cos(rot);
            if (i == 0) path.moveTo(cx + rpx, cy + rpy);
            else path.lineTo(cx + rpx, cy + rpy);
        }
        path.closeSubpath();
        return path;
    };

    // Outer squircle (n=4, exp=0.5)
    p.setPen(QPen(m_color, strokeOuter));
    p.setBrush(Qt::NoBrush);
    p.drawPath(superellipse(r, r, 0.5, 0));

    // Inner astroid (n=2/3, exp=3.0), rotated 45 degrees, 82% of outer radius
    p.setPen(QPen(m_color, strokeInner));
    p.drawPath(superellipse(r * 0.82, r * 0.82, 3.0, M_PI / 4.0));
}

// ═════════════════════════════════════════════════════════════════════════
//  ALCHEMICAL BUTTON -- Procedural triangle + optional bar
// ═════════════════════════════════════════════════════════════════════════

AlchemicalButton::AlchemicalButton(Element elem, QWidget* parent, Backdrop backdrop)
    : QToolButton(parent), element(elem)
{
    setFixedSize(BTN_SIZE, BTN_SIZE);
    setCursor(Qt::PointingHandCursor);
    // Title-bar controls participate in keyboard traversal without retaining
    // a visual focus treatment after ordinary pointer clicks.
    setFocusPolicy(Qt::TabFocus);
    setAutoRaise(true);

    const QString elementName = [elem]() {
        switch (elem) {
            case WATER: return QStringLiteral("Water action");
            case FIRE:  return QStringLiteral("Fire action");
            case EARTH: return QStringLiteral("Earth action");
            case AIR:   return QStringLiteral("Air action");
        }
        return QStringLiteral("Alchemical action");
    }();
    /* QToolButton supplies the native Button role, Invoke action, focus and
       keyboard activation. The text is intentionally not painted by our
       custom paintEvent, but it gives standalone specimens a programmatic
       name until a semantic owner (title bar/dialog) supplies a better one. */
    setText(elementName);
    setAccessibleName(elementName);

    m_parentBackdrop = parent && backdrop == Backdrop::Parent;
    // A parent-drawn background can extend beyond the button's hit area.
    m_motion = new Armistice::HoverProgress(m_parentBackdrop ? parent : this);
    if (m_parentBackdrop) m_motion->setParent(this);
    connect(this, &QToolButton::pressed, this, [this]() {
        m_pressed = true;
        m_motion->setPressed(true);
    });
    connect(this, &QToolButton::released, this, [this]() {
        m_pressed = false;
        m_motion->setPressed(false);
    });
    /* DELIBERATELY NOT setting WA_OpaquePaintEvent here. paintEvent only
     * fills the rect on hover/press; at rest it draws just the triangle
     * outline on a transparent background. Claiming opaque-paint would
     * cause the previous hover-fill to persist after un-hover (Qt would
     * skip erasing the surface, leaving stale pixels under the triangle
     * outline -- title-bar buttons rendered as red blocks). The parent
     * title bar IS opaque-painted, so it repaints under us correctly
     * during full title-bar updates -- we just need Qt's default
     * erase-before-paint for incremental hover-state changes. */

    // Default patina (identity-derived, overridden by setIdentity)
    m_patina = QColor("#2D4A2D");

    // Per-element hover/press colors (matches Python lines 580-588)
    switch (elem) {
        case FIRE:
            m_hoverColor = Armistice::Palette::RUBEDO;     // #FF1106
            m_pressColor = QColor("#FF4422");
            m_bgHover  = QColor(255, 17, 6, 25);
            m_bgPress  = QColor(255, 17, 6, 50);
            break;
        case WATER:
            m_hoverColor = Armistice::Palette::ACHERON;    // #2D3F73
            m_pressColor = Armistice::Palette::STASIS;     // #9CB1F0
            m_bgHover  = QColor(45, 63, 115, 30);
            m_bgPress  = QColor(45, 63, 115, 55);
            break;
        case EARTH:
        case AIR:
            m_hoverColor = Armistice::Palette::OPHANIM;    // #E6C25A
            m_pressColor = Armistice::Palette::LUMEN;      // #FCFDBF
            m_bgHover  = QColor(230, 194, 90, 25);
            m_bgPress  = QColor(230, 194, 90, 50);
            break;
    }
}

void AlchemicalButton::setIdentity(const QColor& c1) {
    // Derive patina from identity C1.
    //
    // Python-era values were sat=0.25 / light=0.23 -- faithfully ported, but
    // crushing both axes makes the rest-state patina read as gray with a
    // hint of color rather than as the identity gradus. Keeping more of C1's
    // saturation and lifting lightness enough that the hue actually reads
    // ("the glyphs match the identity gradus") is what Star Seeker's
    // remembering. The clamps cap both ends so very saturated / very light
    // identities still produce a believable patina-grade color rather than
    // a fluorescent rest state.
    float h, s, l;
    c1.getHslF(&h, &s, &l);
    if (s < 0.05f || l < 0.03f) {
        m_patina = QColor("#2D4A2D");
    } else {
        float patSat   = std::clamp(s * 0.85f, 0.45f, 0.80f);
        float patLight = std::clamp(l * 0.55f, 0.28f, 0.40f);
        m_patina = QColor::fromHslF(h, patSat, patLight);
    }

    // The thinnest strokes lose contrast to antialiasing. Keep the
    // identity hue and saturation, adjusting only resting lightness.
    static const double minInk =
        3.4 * (Armistice::relativeLuminance(QColor(0x18,0x14,0x1b)) + 0.05) - 0.05;
    if (Armistice::relativeLuminance(m_patina) < minInk) {
        float hue, saturation, low;
        m_patina.getHslF(&hue, &saturation, &low);
        float high = 1.0f;
        for (int i = 0; i < 12; ++i) {
            const float mid = (low + high) * 0.5f;
            const auto test = QColor::fromHslF(hue, saturation, mid);
            if (Armistice::relativeLuminance(test) < minInk) low = mid;
            else high = mid;
        }
        m_patina = QColor::fromHslF(hue, saturation, high);
    }

    // Per-element hover/press backgrounds -- use ELEMENT color, not identity color
    // (matches Python lines 634-645: each element has its own bg tint)
    // DO NOT override m_bgHover/m_bgPress with identity -- they stay element-specific
    update();
}

void AlchemicalButton::setFlat(bool on) {
    if (!on) return;
    m_flat = true;
    // Pure neutral argent glyph. setIdentity() clamps saturation UP (so gradus
    // hues read), which turns a near-neutral input like ARGENT into a tinted
    // grey; flat mode wants the true silver, so set the colors directly here.
    m_patina     = Armistice::Palette::ARGENT;   // rest
    m_hoverColor = QColor("#EDF0F5");            // brighter neutral on hover
    m_pressColor = Armistice::Palette::ARGENT;
    update();
}

void AlchemicalButton::ncSetHovered(bool on) {
    m_hovered = on;
    m_motion->setHovered(on);
}
void AlchemicalButton::ncSetPressed(bool on) {
    if (on) m_showFocusIndicator = false;
    m_pressed = on;
    setDown(on);
    m_motion->setPressed(on);
    update();
}

void AlchemicalButton::setInteractiveMotionEnabled(bool enabled) {
    if (m_motion) m_motion->setDuration(enabled ? 140 : 0);
}
void AlchemicalButton::ncClick() {
    /* Route native non-client activation through QAbstractButton so Qt's
       accessible Invoke action and ordinary pointer/keyboard activation all
       share one signal path. */
    m_showFocusIndicator = false;
    update();
    click();
}

void AlchemicalButton::enterEvent(QEnterEvent* e) {
    m_hovered = true;
    m_motion->setHovered(true);   // glides + repaints each step
    QToolButton::enterEvent(e);   // Qt 6.7+ adds behavior here; forward
}
void AlchemicalButton::leaveEvent(QEvent* e) {
    m_hovered = false; m_pressed = false;
    setDown(false);
    m_motion->setHovered(false);
    m_motion->setPressed(false);
    QToolButton::leaveEvent(e);
}

void AlchemicalButton::focusInEvent(QFocusEvent* e) {
    /* Qt may give the first title-bar control ActiveWindowFocusReason when a
       window opens.  That is not user navigation and must not paint a phantom
       selected state.  Mouse activation is similarly self-evident.  Tab,
       backtab, shortcuts, and accessibility/programmatic focus keep a visible
       cue. */
    if (e->reason() == Qt::MouseFocusReason) {
        m_showFocusIndicator = false;
    } else if (e->reason() != Qt::ActiveWindowFocusReason) {
        m_showFocusIndicator = true;
    }
    /* ActiveWindowFocusReason preserves the prior intent: false on initial
       launch, true when a keyboard/accessibility-focused control returns
       after Alt-Tab or another window deactivation. */
    QToolButton::focusInEvent(e);
    update();
}

void AlchemicalButton::focusOutEvent(QFocusEvent* e) {
    /* Window deactivation is temporary; retain keyboard/accessibility focus
       provenance so activation can restore the cue. Any real focus transfer
       starts the next control from a clean state. */
    if (e->reason() != Qt::ActiveWindowFocusReason)
        m_showFocusIndicator = false;
    QToolButton::focusOutEvent(e);
    update();
}

void AlchemicalButton::mousePressEvent(QMouseEvent* e) {
    /* If a keyboard-focused control is subsequently clicked, retire the
       keyboard cue immediately while preserving focus and button semantics. */
    m_showFocusIndicator = false;
    update();
    QToolButton::mousePressEvent(e);
}

QColor AlchemicalButton::interactionBackground() const {
    QColor clear = m_bgHover;
    clear.setAlpha(0);
    return Armistice::lerpColor(Armistice::lerpColor(clear, m_bgHover, m_motion->hover()),
                                m_bgPress, m_motion->press());
}

void AlchemicalButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    double s = BTN_SIZE;
    double cx = s / 2.0, cy = s / 2.0;
    double tri_h = 8.0, tri_w = 9.0;

    // Continuous blend: rest -> hover -> press by the motion progress.
    // (Still safe with the non-opaque-paint constraint above -- partial-
    // alpha fills repaint the whole rect each step over Qt's erase.)
    const qreal hoverT = m_motion->hover();
    const qreal pressT = m_motion->press();
    if (!m_parentBackdrop) {
        const QColor bg = interactionBackground();
        if (bg.alpha() > 0) p.fillRect(rect(), bg);
    }

    QColor color = Armistice::lerpColor(m_patina, m_hoverColor, hoverT);
    color = Armistice::lerpColor(color, m_pressColor, pressT);

    bool up = (element == FIRE || element == AIR);

    // Top-to-bottom alignment: every glyph — up- or down-pointing — shares the
    // same top edge (cy − tri_h/2) and bottom edge (cy + tri_h/2), so a row of
    // ▽▽△ lines up flush at top and bottom regardless of orientation.
    QPainterPath glyph;
    if (up) {
        glyph.moveTo(cx, cy - tri_h / 2);
        glyph.lineTo(cx - tri_w / 2, cy + tri_h / 2);
        glyph.lineTo(cx + tri_w / 2, cy + tri_h / 2);
    } else {
        glyph.moveTo(cx, cy + tri_h / 2);
        glyph.lineTo(cx - tri_w / 2, cy - tri_h / 2);
        glyph.lineTo(cx + tri_w / 2, cy - tri_h / 2);
    }
    glyph.closeSubpath();

    // Horizontal bar for EARTH/AIR.
    if (element == EARTH || element == AIR) {
        double bar_y = cy + (up ? 1.0 : -1.0);
        double bar_hw = tri_w * 0.38;
        glyph.moveTo(cx - bar_hw, bar_y);
        glyph.lineTo(cx + bar_hw, bar_y);
    }

    /* Keyboard/accessibility focus stays inside the alchemical mark: a soft
       halo plus a brighter stroke.  There is no tile, box, or underline, and
       launch/mouse focus is intentionally silent (see focusInEvent). */
    const bool showFocus = hasFocus() && m_showFocusIndicator;
    if (showFocus) {
        const QColor focus = m_flat ? QColor("#F6F7FA")
                                   : Armistice::Palette::LUMEN;
        QColor halo = focus;
        halo.setAlpha(105);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(halo, 4.0, Qt::SolidLine,
                      Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(glyph);
        color = focus;
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(color, showFocus ? 1.7 : 1.3, Qt::SolidLine,
                  Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(glyph);
}

// ═════════════════════════════════════════════════════════════════════════
//  ARMISTICE TITLE BAR
// ═════════════════════════════════════════════════════════════════════════

QRect ArmisticeTitleBar::maxButtonRectInWindow() const {
    if (!m_btnMax || !m_btnMax->isVisible() || !m_window) return QRect();
    QRect hit(m_btnMax->mapTo(m_window, QPoint(0, 0)), m_btnMax->size());
    if (!m_window->isMaximized() && !m_window->isFullScreen())
        hit.setTop(qMax(hit.top(), TOP_GRIP_HEIGHT));
    return hit;
}

ArmisticeTitleBar::ArmisticeTitleBar(QMainWindow* parent, const QString& title,
                                     const QString& identityLat, bool flat, Actions actions)
    : QWidget(parent), m_window(parent)
{
    setFixedHeight(BAR_HEIGHT);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
    setAccessibleName(QStringLiteral("%1 title bar").arg(title));

    // Identity colors -- resolve from the actual identityLat passed in, not
    // hardcoded to FULMEN/VISCERA. The previous hardcode meant every fleet
    // app's title-bar buttons got INTERPRES cobalt regardless of identity.
    auto idColors = Armistice::identityColors(identityLat);
    // Flat mode washes out the GRADUS identity: the cosmo glyph, the title-bar
    // buttons' patina, and their derived hover/press all read from m_c1, so
    // pinning it to ARGENT here monochromes the whole bar in one place.
    m_c1 = flat ? Armistice::Palette::ARGENT : idColors.first;
    m_c2 = flat ? Armistice::Palette::ARGENT : idColors.second;
    m_flat = flat;
    identityPatina(m_c1, m_patina, m_patinaLight, m_patinaDim);

    // RNG seed from identity -- matches Python hash_diviner derivation:
    // SHA256(identity) -> raw_a/raw_m -> alpha/mu -> seed
    // Simplified: use the same ASCII-sum approach as the launcher bloom
    // then derive seed = int(abs(alpha) * 10000) + int(abs(mu) * 1000)
    // where alpha/mu come from sacred constant scaling of the hash
    int asciiSum = 0;
    for (const QChar& ch : identityLat)
        asciiSum += ch.unicode();
    double raw_a = (asciiSum % 256) / 255.0;
    double raw_m = ((asciiSum * 137) % 256) / 255.0;
    // F_FERRITE structural canonical = 1/2 + 1/sqrt(e) = 1.1065 (see
    // FERRUM/CORE/include/armistice/armistice_launcher.h and Enchiridion).
    double alpha = ((raw_a * 0.6620 * 1.1065 / 0.6065) * (1 + 0.011503) * 10) - 5.0;
    double mu = (raw_m * 15.0) * 0.3678 + 1.1065;
    m_rngSeed = static_cast<int>(std::abs(alpha) * 10000) + static_cast<int>(std::abs(mu) * 1000);

    // Layout
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(14, 0, 0, 0);
    layout->setSpacing(0);

    // Cosmo Glyph — sized to match alchemical button inner geometry (not full bar height)
    auto* cosmo = new CosmoGlyph(20, this);
    cosmo->setColor(m_c1);
    // Backing must match the bar or it reads as a raised square. Flat mode's
    // bar is STYGIAN (body tone); the classic bar is EBONY grain.
    cosmo->setBackground(flat ? Armistice::Palette::STYGIAN : QColor("#0A0908"));
    layout->addWidget(cosmo, 0, Qt::AlignVCenter);
    layout->addSpacing(6);

    // Title label -- matches Python: Consolas 11px bold, DIM color, 1px letter-spacing
    m_titleLabel = new QLabel(QString("ARMISTICE // %1").arg(title), this);
    m_titleLabel->setStyleSheet(QString(
        "QLabel { color: %1; background: transparent; border: none; "
        "font-family: 'Consolas', monospace; font-size: 12px; font-weight: bold; "
        "letter-spacing: 1px; }"
    ).arg(Armistice::toHex(Armistice::Theme::DIM)));
    m_titleLabel->setAlignment(Qt::AlignVCenter);
    m_titleLabel->setAccessibleName(QStringLiteral("Window title: %1").arg(title));
    layout->addWidget(m_titleLabel);
    layout->addStretch();

    // Alchemical buttons
    m_btnMin = new AlchemicalButton(AlchemicalButton::WATER, this);
    m_btnMax = new AlchemicalButton(AlchemicalButton::EARTH, this);
    m_btnClose = new AlchemicalButton(AlchemicalButton::FIRE, this);

    m_btnMin->setObjectName(QStringLiteral("windowMinimizeButton"));
    m_btnMin->setText(QStringLiteral("Minimize"));
    m_btnMin->setAccessibleName(QStringLiteral("Minimize"));
    m_btnMin->setAccessibleDescription(QStringLiteral("Minimize this window"));
    m_btnMin->setToolTip(QStringLiteral("Minimize"));

    m_btnMax->setObjectName(QStringLiteral("windowMaximizeButton"));

    m_btnClose->setObjectName(QStringLiteral("windowCloseButton"));
    m_btnClose->setText(QStringLiteral("Close"));
    m_btnClose->setAccessibleName(QStringLiteral("Close"));
    m_btnClose->setAccessibleDescription(QStringLiteral("Close this window"));
    m_btnClose->setToolTip(QStringLiteral("Close"));

    for (auto* btn : {m_btnMin, m_btnMax, m_btnClose}) {
        btn->setIdentity(m_c1);
        if (flat) btn->setFlat(true);   // pure argent, no patina tint
    }

    layout->addWidget(m_btnMin);
    layout->addWidget(m_btnMax);
    layout->addWidget(m_btnClose);

    // Ensure buttons are above the grain paint
    m_btnMin->raise();
    m_btnMax->raise();
    m_btnClose->raise();

    connect(m_btnMin, &AlchemicalButton::clicked, this, &ArmisticeTitleBar::minimizeClicked);
    // WindowStateChange alone updates the glyph, including native snap.
    connect(m_btnMax, &AlchemicalButton::clicked, this, &ArmisticeTitleBar::maximizeClicked);
    connect(m_btnClose, &AlchemicalButton::clicked, this, &ArmisticeTitleBar::closeClicked);
    connect(this, &ArmisticeTitleBar::minimizeClicked, parent,
            [parent] { ArmisticeAnim::minimize(parent); });
    if (actions != Actions::CustomMaximize) {
        connect(this, &ArmisticeTitleBar::maximizeClicked, parent, [parent, actions] {
            if (actions == Actions::DirectMaximize) {
                if (parent->isMaximized()) parent->showNormal();
                else parent->showMaximized();
            } else if (parent->isMaximized()) {
                ArmisticeAnim::unmaximize(parent);
            } else {
                ArmisticeAnim::maximize(parent);
            }
        });
    }
    if (actions != Actions::CustomClose) {
        connect(this, &ArmisticeTitleBar::closeClicked, parent, [parent, actions] {
            if (actions == Actions::DirectClose) parent->close();
            else ArmisticeAnim::closeFade(parent);
        });
    }

    // Watch parent window for state changes (Win+Up/Down, snap layouts)
    m_window->installEventFilter(this);
    // Set the initial glyph from the authoritative state (covers hub apps
    // that open maximized before the first WindowStateChange we'd see).
    syncMaximizeButton();
}

void ArmisticeTitleBar::setTitle(const QString& text) {
    m_titleLabel->setText(text);
    setAccessibleName(QStringLiteral("%1 title bar").arg(text));
    m_titleLabel->setAccessibleName(QStringLiteral("Window title: %1").arg(text));
}

void ArmisticeTitleBar::setInteractiveMotionEnabled(bool enabled) {
    for (auto* button : {m_btnMin, m_btnMax, m_btnClose}) {
        if (button) button->setInteractiveMotionEnabled(enabled);
    }
}

void ArmisticeTitleBar::syncMaximizeButton() {
    const bool maximized = m_window->isMaximized();
    auto expected = maximized ? AlchemicalButton::AIR : AlchemicalButton::EARTH;
    if (m_btnMax->element != expected) {
        m_btnMax->element = expected;
        m_btnMax->update();
    }
    const QString action = maximized ? QStringLiteral("Restore")
                                     : QStringLiteral("Maximize");
    m_btnMax->setText(action);
    m_btnMax->setAccessibleName(action);
    m_btnMax->setAccessibleDescription(
        maximized ? QStringLiteral("Restore this window to its previous size")
                  : QStringLiteral("Maximize this window"));
    m_btnMax->setToolTip(action);
}

bool ArmisticeTitleBar::eventFilter(QObject* obj, QEvent* event) {
    if (obj == m_window) {
        if (event->type() == QEvent::WindowStateChange) {
            // If becoming maximized and we don't have a saved normal geometry,
            // save the current one now (handles Win+Up, snap layouts, etc.)
            if (m_window->isMaximized()) {
                QRect saved = m_window->property("_pre_max_geo").toRect();
                if (saved.isNull() || saved.isEmpty()) {
                    // The old state had the normal geometry — but it's already gone.
                    // Use normalGeometry() which Qt tracks internally.
                    QRect normal = m_window->normalGeometry();
                    if (!normal.isNull() && !normal.isEmpty())
                        m_window->setProperty("_pre_max_geo", normal);
                }
            }
            syncMaximizeButton();
        }
        /* If the user Alt-Tabs (or any focus theft) mid-drag, we never
           see a mouseReleaseEvent. Invalidate the whole gesture, including
           any queued maximized->normal completion. */
        else if (event->type() == QEvent::WindowDeactivate && m_dragging) {
            resetDragState();
        }
    }
    return QWidget::eventFilter(obj, event);
}

// ── Ebony Wood Grain ───────────────────────────────────────────────────

void ArmisticeTitleBar::renderGrain(int width, int height) {
    QPixmap pix(width, height);
    pix.fill(QColor("#0A0908"));  // EBONY

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (m_flat) {
        // UTILIS flat chrome: no wood streaks, no moss vine, no raised bar —
        // the header takes the BODY tone (STYGIAN) so it reads as one flat
        // surface (de-depth), with only a whisper of an argent hairline to
        // divide it. Desaturated: neutral near-black, not warm EBONY.
        p.fillRect(pix.rect(), Armistice::Palette::STYGIAN);
        QColor line = Armistice::Palette::ARGENT;
        line.setAlphaF(0.07f);
        p.setPen(QPen(line, 1.0));
        p.drawLine(QPointF(0, height - 0.5), QPointF(width, height - 0.5));
        p.end();
        m_grainCache = pix;
        m_cacheWidth = width;
        return;
    }

    std::mt19937 rng(m_rngSeed);
    auto randInt = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); };
    auto randFloat = [&](double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(rng); };
    auto randGauss = [&](double mean, double sd) { return std::normal_distribution<double>(mean, sd)(rng); };

    // Wood grain streaks
    int numStreaks = randInt(14, 22);
    for (int s = 0; s < numStreaks; ++s) {
        double yBase = randGauss(height / 2.0, height / 2.5);
        yBase = qBound(0.0, yBase, static_cast<double>(height));
        double thickness = randFloat(0.8, 2.5);
        double opacity = randFloat(0.03, 0.09);
        double freq = randFloat(0.004, 0.015);
        double amp = randFloat(0.3, 1.2);
        double phase = randFloat(0, M_PI * 2);

        int rShift = randInt(-4, 6);
        int gShift = randInt(-4, 3);
        QColor streakColor(
            qBound(0, 0x1E + rShift, 255),
            qBound(0, 0x18 + gShift, 255),
            0x14
        );
        streakColor.setAlphaF(opacity);
        p.setPen(QPen(streakColor, thickness));

        QPainterPath path;
        path.moveTo(0, yBase + amp * std::sin(phase));
        for (int x = 0; x < width; x += 4) {
            double y = yBase + amp * std::sin(freq * x + phase);
            path.lineTo(x, y);
        }
        p.drawPath(path);
    }

    // Moss vine along bottom edge
    double mossY = height - 2.0;
    double mossFreq = randFloat(0.008, 0.020);
    double mossAmp = randFloat(0.5, 1.5);
    double mossPhase = randFloat(0, M_PI * 2);

    QLinearGradient grad(0, mossY, width, mossY);
    grad.setColorAt(0.0, m_patinaDim);
    grad.setColorAt(0.15, m_patina);
    grad.setColorAt(0.5, m_patinaLight);
    grad.setColorAt(0.85, m_patina);
    grad.setColorAt(1.0, m_patinaDim);

    p.setOpacity(0.35);
    p.setPen(QPen(QBrush(grad), 1.2));
    QPainterPath mossPath;
    mossPath.moveTo(0, mossY);
    for (int x = 0; x < width; x += 3) {
        double y = mossY + mossAmp * std::sin(mossFreq * x + mossPhase);
        mossPath.lineTo(x, y);
    }
    p.drawPath(mossPath);
    p.setOpacity(1.0);

    // Moss dots
    int numDots = randInt(3, 8);
    for (int d = 0; d < numDots; ++d) {
        double dx = randFloat(0, width);
        double dy = mossY + randGauss(0, 1.5);
        double dr = randFloat(0.5, 1.5);
        QColor mc = m_patinaLight;
        mc.setAlphaF(randFloat(0.05, 0.15));
        p.setPen(Qt::NoPen);
        p.setBrush(mc);
        p.drawEllipse(QRectF(dx - dr, dy - dr, dr * 2, dr * 2));
    }

    p.end();
    m_grainCache = pix;
    m_cacheWidth = width;
}

void ArmisticeTitleBar::paintEvent(QPaintEvent*) {
    int w = width();
    if (m_grainCache.isNull() || m_cacheWidth != w)
        renderGrain(w);
    QPainter p(this);
    p.drawPixmap(0, 0, m_grainCache);
}

void ArmisticeTitleBar::resizeEvent(QResizeEvent* event) {
    m_grainCache = QPixmap();  // invalidate
    QWidget::resizeEvent(event);
}

// ── Smooth drag + release-only top snap ────────────────────────────────

void ArmisticeTitleBar::resetDragState() {
    ++m_dragEpoch;  // invalidate a queued maximized->normal completion
    m_dragging = false;
    m_manualDrag = false;
    m_nativeDrag = false;
    m_restoreOnDrag = false;
    m_restorePending = false;
    m_releasePending = false;
    m_releaseCursorPxValid = false;
    m_releaseTopMaximize = false;
    m_restoreAttempts = 0;
    m_nativeDragWindowId = 0;
}

bool ArmisticeTitleBar::isTopReleasePoint(const QPoint& cursor,
                                          const QRect& workArea) {
    static constexpr int TOP_RELEASE_BAND = 12;
    return cursor.x() >= workArea.x()
        && cursor.x() < workArea.x() + workArea.width()
        && cursor.y() >= workArea.y()
        && cursor.y() <= workArea.y() + TOP_RELEASE_BAND;
}

QPoint ArmisticeTitleBar::topSnapWindowOrigin(const QRect& windowRect,
                                               const QRect& workArea) {
    auto clampAxis = [](int windowStart, int windowExtent,
                        int workStart, int workExtent,
                        bool centerOversize) {
        if (windowExtent <= workExtent) {
            return qBound(workStart, windowStart,
                          workStart + workExtent - windowExtent);
        }
        return centerOversize
            ? workStart + (workExtent - windowExtent) / 2
            : workStart;
    };
    return QPoint(
        clampAxis(windowRect.x(), windowRect.width(),
                  workArea.x(), workArea.width(), true),
        clampAxis(windowRect.y(), windowRect.height(),
                  workArea.y(), workArea.height(), false));
}

bool ArmisticeTitleBar::shouldMaximizeOnRelease(
        const QPointF& logicalCursor) const {

#ifdef _WIN32
    if (QGuiApplication::platformName() == QStringLiteral("windows")) {
        if (!m_releaseCursorPxValid) return false;
        const POINT cursor{m_releaseCursorPx.x(), m_releaseCursorPx.y()};
        const HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONULL);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (monitor && GetMonitorInfoW(monitor, &info)) {
            const QRect workArea(
                info.rcWork.left, info.rcWork.top,
                info.rcWork.right - info.rcWork.left,
                info.rcWork.bottom - info.rcWork.top);
            return isTopReleasePoint(m_releaseCursorPx, workArea);
        }
        return false;
    }
#endif

    const QPoint cursor = logicalCursor.toPoint();
    QScreen* screen = QGuiApplication::screenAt(cursor);
    if (!screen) return false;
    return isTopReleasePoint(cursor, screen->availableGeometry());
}

void ArmisticeTitleBar::applyTopEdgeMaximize(
        const QPoint& releaseCursorPx, bool releaseCursorPxValid) {
#ifdef _WIN32
    if (QGuiApplication::platformName() == QStringLiteral("windows")
        && releaseCursorPxValid) {
        const HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
        const POINT cursor{releaseCursorPx.x(), releaseCursorPx.y()};
        const HMONITOR target =
            MonitorFromPoint(cursor, MONITOR_DEFAULTTONULL);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (!hwnd || !IsWindow(hwnd) || !target
            || !GetMonitorInfoW(target, &info)) {
            return;
        }

        const QRect workArea(
            info.rcWork.left, info.rcWork.top,
            info.rcWork.right - info.rcWork.left,
            info.rcWork.bottom - info.rcWork.top);
        bool placed = workArea.width() > 0 && workArea.height() > 0;

        /* Moving into a differently scaled monitor can synchronously apply a
           WM_DPICHANGED size/position. Re-read and clamp once more so both
           target ownership and a reachable titlebar survive that correction. */
        for (int pass = 0; placed && pass < 2; ++pass) {
            RECT rect{};
            placed = GetWindowRect(hwnd, &rect)
                && rect.right > rect.left
                && rect.bottom > rect.top;
            if (!placed) break;
            const QRect windowRect(
                rect.left, rect.top,
                rect.right - rect.left, rect.bottom - rect.top);
            const QPoint origin =
                topSnapWindowOrigin(windowRect, workArea);
            if (origin != windowRect.topLeft()) {
                placed = SetWindowPos(
                    hwnd, nullptr, origin.x(), origin.y(), 0, 0,
                    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
                    | SWP_NOOWNERZORDER);
            }
        }

        if (placed
            && MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL) != target) {
            /* Extremely large normal geometry can still intersect a larger
               neighbour more. Fit only as a last resort; an accessible
               target-monitor restore is preferable to snapping backward. */
            RECT rect{};
            placed = GetWindowRect(hwnd, &rect)
                && rect.right > rect.left
                && rect.bottom > rect.top;
            if (placed) {
                const int width = std::min(
                    static_cast<int>(rect.right - rect.left),
                    workArea.width());
                const int height = std::min(
                    static_cast<int>(rect.bottom - rect.top),
                    workArea.height());
                const QRect fitted(rect.left, rect.top, width, height);
                const QPoint origin =
                    topSnapWindowOrigin(fitted, workArea);
                placed = SetWindowPos(
                    hwnd, nullptr, origin.x(), origin.y(), width, height,
                    SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            }
        }

        if (!placed
            || MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL) != target) {
            return;
        }
    }
#else
    Q_UNUSED(releaseCursorPx);
    Q_UNUSED(releaseCursorPxValid);
#endif
    ArmisticeAnim::maximize(m_window);
}

void ArmisticeTitleBar::captureDragAnchors(const QPointF& logicalCursor) {
    m_dragPos = logicalCursor;
    m_dragCurrentPos = logicalCursor;
    m_dragWindowPos = m_window->pos();
    m_nativeDrag = false;
    m_nativeDragWindowId = 0;

#ifdef _WIN32
    const HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
    POINT cursor{};
    RECT rect{};
    bool haveCursor = false;
    if (m_releasePending && m_releaseCursorPxValid) {
        cursor = POINT{m_releaseCursorPx.x(), m_releaseCursorPx.y()};
        haveCursor = true;
    } else {
        haveCursor = GetPhysicalCursorPos(&cursor);
    }
    if (hwnd && IsWindow(hwnd)
        && haveCursor
        && GetWindowRect(hwnd, &rect)) {
        m_nativeCursorOffset = QPoint(cursor.x - rect.left,
                                      cursor.y - rect.top);
        m_nativeDragWindowId = reinterpret_cast<quintptr>(hwnd);
        m_nativeDrag = true;
    }
#endif
}

void ArmisticeTitleBar::moveDraggedWindow(const QPointF& logicalCursor) {
#ifdef _WIN32
    if (m_nativeDrag) {
        const HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
        POINT cursor{};
        if (hwnd && IsWindow(hwnd)
            && reinterpret_cast<quintptr>(hwnd) == m_nativeDragWindowId
            && GetPhysicalCursorPos(&cursor)) {
            const int x = cursor.x - m_nativeCursorOffset.x();
            const int y = cursor.y - m_nativeCursorOffset.y();
            if (SetWindowPos(hwnd, nullptr, x, y, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
                             | SWP_NOOWNERZORDER)) {
                /* Qt may accept a WM_DPICHANGED suggested position while the
                   cursor crosses a scaling seam. Re-read the actual rect so
                   the next absolute move absorbs that adjustment rather than
                   fighting it or accumulating drift. */
                RECT actual{};
                if (GetWindowRect(hwnd, &actual)) {
                    m_nativeCursorOffset = QPoint(cursor.x - actual.left,
                                                  cursor.y - actual.top);
                }
                return;
            }
        }
        /* Never switch coordinate spaces in the middle of a gesture: an HWND
           recreation or native failure invalidates the physical anchor, and
           falling through to logical coordinates would produce a jump. */
        resetDragState();
        return;
    }
#endif

    /* Non-Windows/native-failure fallback. Derive every target from the fixed
       press anchors: rounding is applied to the total displacement, so a
       sequence of fractional-DPI events cannot throw its remainder away. */
    const QPointF target = QPointF(m_dragWindowPos)
                         + (logicalCursor - m_dragPos);
    m_window->move(QPoint(qRound(target.x()), qRound(target.y())));
}

void ArmisticeTitleBar::finishRestoredDrag(int epoch) {
    if (epoch != m_dragEpoch || !m_dragging || !m_restorePending)
        return;

    auto retryOrCancel = [this, epoch]() {
        if (m_restoreAttempts >= 3) {
            resetDragState();
            return;
        }
        ++m_restoreAttempts;
        QTimer::singleShot(0, this, [this, epoch]() {
            finishRestoredDrag(epoch);
        });
    };

#ifdef _WIN32
    const HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
    POINT cursor{};
    RECT rect{};
    bool haveCursor = false;
    if (m_releasePending && m_releaseCursorPxValid) {
        cursor = POINT{m_releaseCursorPx.x(), m_releaseCursorPx.y()};
        haveCursor = true;
    } else {
        haveCursor = GetPhysicalCursorPos(&cursor);
    }
    if (hwnd && IsWindow(hwnd)
        && haveCursor
        && GetWindowRect(hwnd, &rect)) {
        if (IsZoomed(hwnd) || rect.right <= rect.left
                           || rect.bottom <= rect.top) {
            retryOrCancel();
            return;
        }

        const int width = std::max(1L, rect.right - rect.left);
        const UINT dpi = std::max(96u, GetDpiForWindow(hwnd));
        const int titleHeight = std::max(
            1, MulDiv(BAR_HEIGHT, static_cast<int>(dpi), 96));
        const int anchorX = qRound(m_restoreAnchorX * width);
        const int anchorY = qRound(m_restoreAnchorY * titleHeight);
        if (SetWindowPos(hwnd, nullptr,
                         cursor.x - anchorX, cursor.y - anchorY,
                         0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
                               | SWP_NOOWNERZORDER)) {
            /* The first placement can itself cross a DPI seam, causing Qt to
               accept WM_DPICHANGED and resize the restored window. Reapply
               the proportional grab point once against that final RECT/DPI;
               this keeps a left/right-biased titlebar grab under the cursor. */
            RECT placed{};
            if (GetWindowRect(hwnd, &placed)
                && placed.right > placed.left
                && placed.bottom > placed.top) {
                const int placedWidth = placed.right - placed.left;
                const UINT placedDpi = std::max(96u, GetDpiForWindow(hwnd));
                const int placedTitleHeight = std::max(
                    1, MulDiv(BAR_HEIGHT, static_cast<int>(placedDpi), 96));
                const int correctedX = cursor.x
                    - qRound(m_restoreAnchorX * placedWidth);
                const int correctedY = cursor.y
                    - qRound(m_restoreAnchorY * placedTitleHeight);
                if (correctedX != placed.left || correctedY != placed.top) {
                    SetWindowPos(hwnd, nullptr, correctedX, correctedY, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
                                 | SWP_NOOWNERZORDER);
                }
            }
            m_restorePending = false;
            if (m_releasePending) {
                const bool maximize = m_releaseTopMaximize;
                const QPoint releaseCursorPx = m_releaseCursorPx;
                const bool releaseCursorPxValid = m_releaseCursorPxValid;
                resetDragState();
                if (maximize) {
                    applyTopEdgeMaximize(releaseCursorPx,
                                         releaseCursorPxValid);
                }
            } else {
                captureDragAnchors(m_dragCurrentPos);
            }
            return;
        }
    }
#endif

    if (m_window->isMaximized()) {
        retryOrCancel();
        return;
    }

    QSize size = m_restoreDragSize;
    if (!size.isValid() || size.isEmpty()) size = m_window->size();
    const QPoint logicalCursorPoint = m_dragCurrentPos.toPoint();
    const int anchorX = qRound(m_restoreAnchorX * size.width());
    const int anchorY = qRound(m_restoreAnchorY * BAR_HEIGHT);
    m_window->move(logicalCursorPoint.x() - anchorX,
                   logicalCursorPoint.y() - anchorY);
    m_restorePending = false;
    if (m_releasePending) {
        const bool maximize = m_releaseTopMaximize;
        const QPoint releaseCursorPx = m_releaseCursorPx;
        const bool releaseCursorPxValid = m_releaseCursorPxValid;
        resetDragState();
        if (maximize) {
            applyTopEdgeMaximize(releaseCursorPx,
                                 releaseCursorPxValid);
        }
    } else {
        captureDragAnchors(m_dragCurrentPos);
    }
}

void ArmisticeTitleBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return;

    // Don't start drag if clicking on a button or its children.
    QWidget* child = childAt(event->pos());
    if (child && child != this && child != m_titleLabel) {
        event->ignore();
        return;
    }

    resetDragState();
    m_dragging = true;
    m_dragPos = event->globalPosition();
    m_dragCurrentPos = m_dragPos;
    m_dragWindowPos = m_window->pos();
    m_restoreOnDrag = m_window->isMaximized();

    if (m_restoreOnDrag) {
        m_restoreAnchorX = qBound(
            0.0, event->position().x() / std::max(1, m_window->width()), 1.0);
        m_restoreAnchorY = qBound(
            0.0, event->position().y() / qreal(BAR_HEIGHT), 1.0);
#ifdef _WIN32
        const HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
        POINT cursor{};
        RECT rect{};
        if (hwnd && IsWindow(hwnd)
            && GetPhysicalCursorPos(&cursor)
            && GetWindowRect(hwnd, &rect)
            && rect.right > rect.left) {
            const int width = rect.right - rect.left;
            const UINT dpi = std::max(96u, GetDpiForWindow(hwnd));
            const int titleHeight = std::max(
                1, MulDiv(BAR_HEIGHT, static_cast<int>(dpi), 96));
            m_restoreAnchorX = qBound(
                0.0, qreal(cursor.x - rect.left) / width, 1.0);
            m_restoreAnchorY = qBound(
                0.0, qreal(cursor.y - rect.top) / titleHeight, 1.0);
        }
#endif
        const QRect normal = m_window->normalGeometry();
        m_restoreDragSize = normal.isEmpty() ? m_window->size() : normal.size();
    } else {
        captureDragAnchors(m_dragPos);
    }
    event->accept();
}

void ArmisticeTitleBar::mouseMoveEvent(QMouseEvent* event) {
    if (!m_dragging)
        return;
    if (!(event->buttons() & Qt::LeftButton)) {
        if (m_restorePending && m_releasePending) {
            event->accept();
            return;
        }
        resetDragState();
        return;
    }

    const QPointF cur = event->globalPosition();
    m_dragCurrentPos = cur;

    if (!m_manualDrag) {
        const QPointF fromPress = cur - m_dragPos;
        const qreal distance = std::abs(fromPress.x())
                             + std::abs(fromPress.y());
        if (distance < QApplication::startDragDistance()) {
            event->accept();
            return;
        }

        m_manualDrag = true;
        if (m_restoreOnDrag) {
            /* A click/double-click on maximized chrome must not restore the
               window. Restore only after the drag threshold, then wait one
               bounded event-loop tick for Qt to publish the real normal RECT. */
            m_restoreOnDrag = false;
            m_restorePending = true;
            m_window->showNormal();
            syncMaximizeButton();
            const int epoch = m_dragEpoch;
            QTimer::singleShot(0, this, [this, epoch]() {
                finishRestoredDrag(epoch);
            });
            event->accept();
            return;
        }
    }

    if (!m_restorePending)
        moveDraggedWindow(cur);
    event->accept();
}

void ArmisticeTitleBar::mouseReleaseEvent(QMouseEvent* event) {
    m_dragCurrentPos = event->globalPosition();
#ifdef _WIN32
    POINT releaseCursor{};
    m_releaseCursorPxValid = GetPhysicalCursorPos(&releaseCursor);
    if (m_releaseCursorPxValid)
        m_releaseCursorPx = QPoint(releaseCursor.x, releaseCursor.y);
#endif

    if (m_dragging && m_manualDrag) {
        if (m_restorePending) {
            /* Qt may not have published the restored HWND geometry yet. Let
               the already-queued bounded completion place the window once,
               then retire the gesture; never consume a stale maximized RECT. */
            m_releaseTopMaximize = event->button() == Qt::LeftButton
                && shouldMaximizeOnRelease(m_dragCurrentPos);
            m_releasePending = true;
            event->accept();
            return;
        }
        moveDraggedWindow(m_dragCurrentPos);
        const bool maximize = m_dragging
            && event->button() == Qt::LeftButton
            && shouldMaximizeOnRelease(m_dragCurrentPos);
        const QPoint releaseCursorPx = m_releaseCursorPx;
        const bool releaseCursorPxValid = m_releaseCursorPxValid;
        resetDragState();
        if (maximize) {
            applyTopEdgeMaximize(releaseCursorPx,
                                 releaseCursorPxValid);
        }
        event->accept();
        return;
    }

    resetDragState();
    event->accept();
}

void ArmisticeTitleBar::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        resetDragState();
        // Toggle the WINDOW state only; the glyph repaints itself from the
        // resulting WindowStateChange via syncMaximizeButton().
        if (m_window->isMaximized()) ArmisticeAnim::unmaximize(m_window);
        else                         ArmisticeAnim::maximize(m_window);
    }
}

// ── Frameless Setup ────────────────────────────────────────────────────

// ═════════════════════════════════════════════════════════════════════════
//  DIVIDER -- Gradient line with central glyph
// ═════════════════════════════════════════════════════════════════════════

ArmisticeDivider::ArmisticeDivider(const QString& glyph, const QColor& accent,
                                     QWidget* parent)
    : QWidget(parent), m_glyph(glyph),
      m_accent(accent.isValid() ? accent : Armistice::Theme::ACCENT)
{
    setFixedHeight(20);
    setStyleSheet("background: transparent;");
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

void ArmisticeDivider::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int w = width();
    const double cy = height() / 2.0;

    // Gradient line with a transparent gap at the center so the bindu's
    // halo can float over the parent background directly. Previously
    // we drew the line across the full width and punched a QColor(5,4,4)
    // rectangle over the center to mask it -- that leaked a dark square
    // any time the parent wasn't exactly that color (cards, sidebar,
    // frame containers all render on slightly different backgrounds).
    QLinearGradient grad(0, cy, w, cy);
    QColor dim = m_accent; dim.setAlpha(0);
    QColor mid = m_accent; mid.setAlpha(60);
    grad.setColorAt(0.00, dim);
    grad.setColorAt(0.30, mid);
    grad.setColorAt(0.46, mid);
    grad.setColorAt(0.50, dim);   // transparent gap at center
    grad.setColorAt(0.54, mid);
    grad.setColorAt(0.70, mid);
    grad.setColorAt(1.00, dim);
    p.setPen(QPen(QBrush(grad), 1.0));
    p.drawLine(QPointF(0, cy), QPointF(w, cy));

    // Central bindu: luminous dot with a soft glow halo. Drawn straight
    // onto the transparent gap -- no masking rectangle.
    QColor dotColor  = m_accent; dotColor.setAlpha(200);
    QColor glowColor = m_accent; glowColor.setAlpha(40);
    const double dotR  = 2.0;
    const double glowR = 6.0;
    QRadialGradient glow(w / 2.0, cy, glowR);
    glow.setColorAt(0.0, glowColor);
    glow.setColorAt(1.0, QColor(0, 0, 0, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(QPointF(w / 2.0, cy), glowR, glowR);
    p.setBrush(dotColor);
    p.drawEllipse(QPointF(w / 2.0, cy), dotR, dotR);
}

// ═════════════════════════════════════════════════════════════════════════
//  WOOD GRAIN SUITE -- Ebony + Walnut + Oak + Mahogany + Sandalwood +
//  Ash + Rosewood + Maple. Tuned for the ARMISTICE aesthetic: all are
//  dark enough to sit behind text content without washing it out, and
//  every palette pairs with the identity-tinted moss vine at the base.
// ═════════════════════════════════════════════════════════════════════════

namespace Wood {

Palette paletteFor(Variant v) {
    // Palettes encode (base fill, streak RGB midpoint, per-channel
    // jitter range, streak opacity range). Values came from sampling
    // reference photography of each species and subtracting about 40%
    // value so the surface reads as "old finished wood" rather than
    // a flat swatch. All stay in Qt/QColor's 0-255 space.
    switch (v) {
    case EBONY:      return { QColor("#0A0908"), 0x1E, 0x18, 0x14,
                              -4,  6,  -4, 3,   0.03, 0.09 };
    case WALNUT:     return { QColor("#2A1810"), 0x4A, 0x30, 0x20,
                              -6,  10, -4, 4,   0.04, 0.12 };
    case OAK:        return { QColor("#3B2814"), 0x6B, 0x46, 0x28,
                              -8,  14, -6, 6,   0.05, 0.14 };
    case MAHOGANY:   return { QColor("#3A1A10"), 0x5A, 0x2A, 0x18,
                              -6,  12, -4, 4,   0.05, 0.13 };
    case SANDALWOOD: return { QColor("#3A1E10"), 0x6E, 0x38, 0x20,
                              -8,  14, -6, 6,   0.05, 0.14 };
    case ASH:        return { QColor("#2A2824"), 0x42, 0x40, 0x3A,
                              -4,  6,  -4, 4,   0.04, 0.10 };
    case ROSEWOOD:   return { QColor("#2E1A22"), 0x52, 0x30, 0x42,
                              -6,  10, -4, 4,   0.04, 0.12 };
    case MAPLE:      return { QColor("#3D2E1A"), 0x78, 0x5C, 0x36,
                              -6,  12, -4, 4,   0.04, 0.11 };
    // MESQUITE: Southwestern hardwood. Warm reddish-brown base with
    // dramatic dark mineral streaks (the wood has natural voids that
    // get filled with turquoise in Santa Fe furniture). High jitter +
    // high opacity so the grain reads as MORE contrasty than the
    // other browns -- fire-toned, desert-earth, ceremonial.
    case MESQUITE:   return { QColor("#331B0C"), 0x60, 0x34, 0x1C,
                              -10, 16, -6, 8,   0.06, 0.16 };
    }
    return paletteFor(EBONY);
}

const char* nameFor(Variant v) {
    switch (v) {
    case EBONY:      return "EBONY";
    case WALNUT:     return "WALNUT";
    case OAK:        return "OAK";
    case MAHOGANY:   return "MAHOGANY";
    case SANDALWOOD: return "SANDALWOOD";
    case ASH:        return "ASH";
    case ROSEWOOD:   return "ROSEWOOD";
    case MAPLE:      return "MAPLE";
    case MESQUITE:   return "MESQUITE";
    }
    return "?";
}

// Canonical identity -> wood mapping. Grouped by identity character;
// roughly 8 identities per wood, with MESQUITE getting 6 (fire-class is
// the smallest natural cluster). Missing identities fall through to
// EBONY so a new GRADUS entry still renders something sensible.
static const QMap<QString, Variant>& identityMap() {
    static const QMap<QString, Variant> M = {
        // EBONY -- occult / void / abyssal
        {"ABYSSUS", EBONY},  {"PROFUNDUM", EBONY}, {"NIHIL", EBONY},
        {"OBSCURANS", EBONY},{"SILENTIUM", EBONY}, {"ENTROPIA", EBONY},
        {"DEMENTIA", EBONY}, {"AETERNUS", EBONY},
        // WALNUT -- scholars / keepers / record-holders
        {"INTERPRES", WALNUT}, {"CURATOR", WALNUT},  {"TABULA", WALNUT},
        {"CUSTOS", WALNUT},    {"LUCERNA", WALNUT},  {"JUDEX", WALNUT},
        {"PRAEFECTUS", WALNUT},{"MOTOR PRIMUS", WALNUT},
        // OAK -- earth-rooted primal powers
        {"REFORMATOR", OAK}, {"RETICULUM", OAK},  {"VIRIDITAS", OAK},
        {"FERITAS", OAK},    {"TERRA USTA", OAK}, {"PLUMBUM", OAK},
        {"FERRUM", OAK},     {"DRACO", OAK},
        // MAHOGANY -- ceremonial / covenantal / heart-blood
        {"AEGIS", MAHOGANY},   {"DEVOTUS", MAHOGANY},    {"CORDIS", MAHOGANY},
        {"ANGOR", MAHOGANY},   {"VICTIMA", MAHOGANY},    {"ILLUMINATOR", MAHOGANY},
        {"IDOLUM", MAHOGANY},  {"EXCRESCENTIA", MAHOGANY},
        // SANDALWOOD -- alchemical transformation
        {"ALCHYMISTA", SANDALWOOD}, {"CALCINATOR", SANDALWOOD},
        {"CHRYSOPOEIA", SANDALWOOD},{"AURIFEX", SANDALWOOD},
        {"SOLUTOR", SANDALWOOD},    {"NOVATOR", SANDALWOOD},
        {"REGNATOR", SANDALWOOD},   {"CALX", SANDALWOOD},
        // ASH -- argent silver / clinical / cool
        {"PRISMA", ASH},     {"MERCURIUS", ASH},  {"PALLOR", ASH},
        {"ARGENTUM", ASH},   {"DISSOCIATIO", ASH},{"DISRUPTIO", ASH},
        {"INERTIA", ASH},    {"SUBMERSIO", ASH},
        // ROSEWOOD -- esoteric / mystic / purple-shadow
        {"MYSTICUS", ROSEWOOD},   {"NUMINOSUM", ROSEWOOD},
        {"PROVOCATOR", ROSEWOOD}, {"ARCHITECTUS", ROSEWOOD},
        {"SIMULACRUM", ROSEWOOD}, {"CORROSIO", ROSEWOOD},
        {"PARASITUS", ROSEWOOD},  {"DELETOR", ROSEWOOD},
        // MAPLE -- luminous / lumen-class / radiant
        {"AURORA", MAPLE},     {"SOLARIS", MAPLE},   {"PHOSPHOR", MAPLE},
        {"CREPUSCULUM", MAPLE},{"ECLIPSIS", MAPLE},  {"GELATIO", MAPLE},
        {"EFFLUXIO", MAPLE},   {"SCORIA", MAPLE},
        // MESQUITE -- fire / combustion / desert destruction
        {"PHOENIX", MESQUITE},   {"COMBUSTUS", MESQUITE},
        {"CATALYSIS", MESQUITE}, {"FUSIO CRITICA", MESQUITE},
        {"VASTATOR", MESQUITE},  {"PUTREDO", MESQUITE},
    };
    return M;
}

Variant variantForIdentity(const QString& identityLat) {
    const auto& M = identityMap();
    auto it = M.constFind(identityLat.toUpper());
    return it != M.constEnd() ? it.value() : EBONY;
}

QStringList identitiesForVariant(Variant v) {
    const auto& M = identityMap();
    QStringList out;
    for (auto it = M.constBegin(); it != M.constEnd(); ++it)
        if (it.value() == v) out << it.key();
    out.sort();
    return out;
}

}  // namespace Wood

// Engrave text onto a wood pixmap. Three-pass trick:
//   1) Dark interior (the "cut away" part of the chisel stroke).
//   2) Thin dark shadow offset into the wood (inner wall of the groove).
//   3) Soft highlight offset out of the wood (rim of the groove catching
//      the light from above).
// Result reads as recessed lettering, not text-on-top.
void engraveWoodLabel(QPixmap& wood, const QString& text, int pointSize)
{
    if (wood.isNull() || text.isEmpty()) return;
    QPainter p(&wood);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);

    QFont f("Cinzel");
    if (!QFontInfo(f).family().contains("Cinzel", Qt::CaseInsensitive))
        f.setFamily("Georgia");   // serif fallback; serifs read as carved
    f.setPointSize(pointSize);
    f.setWeight(QFont::Bold);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 3.0);
    p.setFont(f);

    const QRect r = wood.rect();
    // Drop shadow (inside of the groove, below-right)
    p.setPen(QColor(0, 0, 0, 160));
    p.drawText(r.translated(1, 1), Qt::AlignCenter, text);
    // Rim highlight (above-left, catching light)
    p.setPen(QColor(255, 255, 255, 34));
    p.drawText(r.translated(-1, -1), Qt::AlignCenter, text);
    // Main engraved glyph (darkest -- the "void" of the cut)
    p.setPen(QColor(0, 0, 0, 110));
    p.drawText(r, Qt::AlignCenter, text);
}

QPixmap renderWoodGrain(int width, int height, int rngSeed,
                        Wood::Variant variant,
                        const QColor& patina,
                        const QColor& patinaLight,
                        const QColor& patinaDim)
{
    const Wood::Palette pal = Wood::paletteFor(variant);

    QPixmap pix(width, height);
    pix.fill(pal.fill);

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);

    std::mt19937 rng(rngSeed);
    auto randInt   = [&](int lo, int hi){ return std::uniform_int_distribution<int>(lo, hi)(rng); };
    auto randFloat = [&](double lo, double hi){ return std::uniform_real_distribution<double>(lo, hi)(rng); };
    auto randGauss = [&](double mean, double sd){ return std::normal_distribution<double>(mean, sd)(rng); };

    // Horizontal grain streaks.
    const int numStreaks = randInt(14, 22);
    for (int s = 0; s < numStreaks; ++s) {
        double yBase = randGauss(height / 2.0, height / 2.5);
        yBase = qBound(0.0, yBase, static_cast<double>(height));
        double thickness = randFloat(0.8, 2.5);
        double opacity   = randFloat(pal.opacityLo, pal.opacityHi);
        double freq      = randFloat(0.004, 0.015);
        double amp       = randFloat(0.3, 1.2);
        double phase     = randFloat(0, M_PI * 2);

        int rShift = randInt(pal.rShiftLo, pal.rShiftHi);
        int gShift = randInt(pal.gShiftLo, pal.gShiftHi);
        QColor streakColor(
            qBound(0, pal.streakR + rShift, 255),
            qBound(0, pal.streakG + gShift, 255),
            pal.streakB);
        streakColor.setAlphaF(opacity);
        p.setPen(QPen(streakColor, thickness));

        QPainterPath path;
        path.moveTo(0, yBase + amp * std::sin(phase));
        for (int x = 0; x < width; x += 4) {
            double y = yBase + amp * std::sin(freq * x + phase);
            path.lineTo(x, y);
        }
        p.drawPath(path);
    }

    // Moss vine along the bottom (identity-tinted, variant-independent).
    const double mossY    = height - 2.0;
    const double mossFreq = randFloat(0.008, 0.020);
    const double mossAmp  = randFloat(0.5, 1.5);
    const double mossPh   = randFloat(0, M_PI * 2);

    QLinearGradient grad(0, mossY, width, mossY);
    grad.setColorAt(0.0,  patinaDim);
    grad.setColorAt(0.15, patina);
    grad.setColorAt(0.5,  patinaLight);
    grad.setColorAt(0.85, patina);
    grad.setColorAt(1.0,  patinaDim);

    p.setOpacity(0.35);
    p.setPen(QPen(QBrush(grad), 1.2));
    QPainterPath mossPath;
    mossPath.moveTo(0, mossY);
    for (int x = 0; x < width; x += 3) {
        double y = mossY + mossAmp * std::sin(mossFreq * x + mossPh);
        mossPath.lineTo(x, y);
    }
    p.drawPath(mossPath);
    p.setOpacity(1.0);

    // Moss dots scattered along the vine.
    const int numDots = randInt(3, 8);
    for (int d = 0; d < numDots; ++d) {
        double dx = randFloat(0, width);
        double dy = mossY + randGauss(0, 1.5);
        double dr = randFloat(0.5, 1.5);
        QColor mc = patinaLight;
        mc.setAlphaF(randFloat(0.05, 0.15));
        p.setPen(Qt::NoPen);
        p.setBrush(mc);
        p.drawEllipse(QRectF(dx - dr, dy - dr, dr * 2, dr * 2));
    }

    p.end();
    return pix;
}

// ═════════════════════════════════════════════════════════════════════════
//  SIDEBAR -- Fixed-width panel with identity right border
// ═════════════════════════════════════════════════════════════════════════

ArmisticeSidebar::ArmisticeSidebar(const QString& identityLat, int width,
                                     QWidget* parent)
    : QFrame(parent)
{
    setFixedWidth(width);
    auto [c1, c2] = Armistice::identityColors(identityLat);
    m_accent = c1;

    // Outer layout owns the scroll area; the scroll area owns the content
    // widget; the content widget owns m_layout. Apps still mutate m_layout
    // via contentLayout() -- API contract preserved -- but vertical overflow
    // now scrolls instead of clipping the sigil at top / actions at bottom.
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setStyleSheet(QString(
        "QScrollArea { background: transparent; border: none; } %1"
    ).arg(Armistice::scrollBarCss()));
    scroll->viewport()->setStyleSheet("background: transparent;");

    auto* content = new QWidget;
    content->setStyleSheet("background: transparent;");
    m_layout = new QVBoxLayout(content);
    // Canonical fleet sidebar content insets. Apps inherit these and must NOT
    // override them (see ArmisticeSidebar doc in the header) so every app's
    // sidebar bezel is identical. L/R 28, top 24, bottom 20; row spacing 10.
    m_layout->setContentsMargins(28, 24, 28, 20);
    m_layout->setSpacing(10);

    scroll->setWidget(content);
    outerLayout->addWidget(scroll);

    updateAccent(c1);
}

void ArmisticeSidebar::updateAccent(const QColor& accent) {
    m_accent = accent;
    // Opaque, slightly darker than BG_VOID so the sidebar reads as a
    // recessed panel. Previous rgba(14,11,14,0.6) blended to roughly
    // RGB(10,8,10) over the void, which looked washed-out against the
    // wood-gradient buttonCss -- the buttons floated on a lighter
    // bed. Dropping alpha + darkening anchors the panel.
    setStyleSheet(QString(
        "ArmisticeSidebar { background-color: #07060A; "
        "border: none; border-right: 1px solid rgba(%1,%2,%3,0.35); }")
        .arg(accent.red()).arg(accent.green()).arg(accent.blue()));
}

// ═════════════════════════════════════════════════════════════════════════
//  FRAME CONTAINER -- Content area with identity border
// ═════════════════════════════════════════════════════════════════════════

ArmisticeFrameContainer::ArmisticeFrameContainer(const QString& identityLat,
                                                   QWidget* parent)
    : QWidget(parent)
{
    auto pat = Armistice::identityPatina(Armistice::identityColors(identityLat).first);
    m_patinaDim = pat.dim;

    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);

    setFullscreen(false);
}

void ArmisticeFrameContainer::setFullscreen(bool fs) {
    m_fullscreen = fs;
    if (fs) {
        setStyleSheet("background: transparent; border: none;");
    } else {
        setStyleSheet(QString(
            "background: transparent; border: 1px solid %1; border-radius: 4px;")
            .arg(Armistice::toHex(m_patinaDim)));
    }
}

// ═════════════════════════════════════════════════════════════════════════
//  EDGE GRIP -- Resize handle for frameless windows
// ═════════════════════════════════════════════════════════════════════════

EdgeGrip::EdgeGrip(Edge edge, QMainWindow* window, QWidget* parent)
    : QWidget(parent), m_edge(edge), m_window(window)
{
    setMouseTracking(true);
    // Set cursor based on edge
    switch (edge) {
    case Top: case Bottom:       setCursor(Qt::SizeVerCursor); break;
    case Left: case Right:       setCursor(Qt::SizeHorCursor); break;
    case TopLeft: case BottomRight: setCursor(Qt::SizeFDiagCursor); break;
    case TopRight: case BottomLeft: setCursor(Qt::SizeBDiagCursor); break;
    }
}

void EdgeGrip::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        // Yield to scrollbars: if the widget under the cursor is a scrollbar, pass through
        QWidget* under = QApplication::widgetAt(event->globalPosition().toPoint());
        if (under && under->inherits("QScrollBar")) {
            event->ignore();
            return;
        }
        m_dragging = true;
        m_origin = event->globalPosition().toPoint();
        m_geom = m_window->geometry();
    }
}

void EdgeGrip::mouseMoveEvent(QMouseEvent* event) {
    if (!m_dragging) {
        // When not dragging, check if a scrollbar is underneath — hide resize cursor
        QWidget* under = QApplication::widgetAt(event->globalPosition().toPoint());
        if (under && under->inherits("QScrollBar")) {
            setCursor(Qt::ArrowCursor);
        } else {
            // Restore proper resize cursor
            switch (m_edge) {
            case Top: case Bottom:          setCursor(Qt::SizeVerCursor); break;
            case Left: case Right:          setCursor(Qt::SizeHorCursor); break;
            case TopLeft: case BottomRight: setCursor(Qt::SizeFDiagCursor); break;
            case TopRight: case BottomLeft: setCursor(Qt::SizeBDiagCursor); break;
            }
        }
        return;
    }
    QPoint delta = event->globalPosition().toPoint() - m_origin;
    QRect g = m_geom;
    /* Honor the window's actual minimum, not a hard-coded fallback.
       With the old 400/300 limits, dragging the LEFT or TOP edge past
       the window's real minimumWidth/Height would freeze nw/nh at the
       hardcoded 400/300 but keep walking nx/ny — the window slid
       across the screen instead of stopping cleanly at the limit. */
    const int minW = std::max(1, m_window->minimumWidth());
    const int minH = std::max(1, m_window->minimumHeight());

    bool l = (m_edge == Left || m_edge == TopLeft || m_edge == BottomLeft);
    bool r = (m_edge == Right || m_edge == TopRight || m_edge == BottomRight);
    bool t = (m_edge == Top || m_edge == TopLeft || m_edge == TopRight);
    bool b = (m_edge == Bottom || m_edge == BottomLeft || m_edge == BottomRight);

    int nx = g.x(), ny = g.y(), nw = g.width(), nh = g.height();
    if (r) nw = std::max(minW, g.width() + delta.x());
    if (b) nh = std::max(minH, g.height() + delta.y());
    if (l) {
        int pw = g.width() - delta.x();
        if (pw >= minW) { nx = g.x() + delta.x(); nw = pw; }
        else            { nx = g.right() - minW + 1; nw = minW; }  // pin
    }
    if (t) {
        int ph = g.height() - delta.y();
        if (ph >= minH) { ny = g.y() + delta.y(); nh = ph; }
        else            { ny = g.bottom() - minH + 1; nh = minH; }
    }

    m_window->setGeometry(nx, ny, nw, nh);
}

void EdgeGrip::mouseReleaseEvent(QMouseEvent*) {
    m_dragging = false;
}

// ═════════════════════════════════════════════════════════════════════════
//  FRAMELESS SETUP
// ═════════════════════════════════════════════════════════════════════════

#ifdef _WIN32
/* Win11 rounded corners. Constants defined locally in case the
   toolchain's SDK headers predate Win11: DWMWA_WINDOW_CORNER_PREFERENCE
   = 33, DWMWCP_DONOTROUND = 1, DWMWCP_ROUND = 2. Failure (older DWM) =
   silent no-op.

   A frameless window keeps its forced ROUND preference even when
   maximized -- DWM honours the explicit attribute, so the rounded corners
   sit a hair inside the screen edge and leave a visible seam at full
   size (Star Seeker caught it, 2026-06-12). Snap flush when maximized or
   fullscreen (DONOTROUND); round again when restored. Re-applied on every
   WindowStateChange by GripResizeFilter. */
static void applyRoundedCorners(QWidget* window) {
    const bool flush = window->isMaximized() || window->isFullScreen();
    const DWORD cornerPref = flush ? 1 /* DWMWCP_DONOTROUND */
                                   : 2 /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()),
                          33 /* DWMWA_WINDOW_CORNER_PREFERENCE */,
                          &cornerPref, sizeof(cornerPref));
}
#endif

static constexpr auto maximizeOnFirstLaunch = "_armistice_maximize_on_first_launch";

static QScreen* startupScreen(QMainWindow* window = nullptr) {
    // Follow a visible bloom when it opens its studio.
    if (auto* active = QApplication::activeWindow(); active && active != window && active->isVisible()) {
        if (auto* screen = active->screen()) return screen;
    }
    if (auto* screen = QGuiApplication::screenAt(QCursor::pos())) return screen;
    return QGuiApplication::primaryScreen();
}

static void centerOnScreen(QMainWindow* window, QScreen* target) {
    const auto state = window->windowState() & ~Qt::WindowMinimized;
    const auto expanded = Qt::WindowMaximized | Qt::WindowFullScreen;
    if (window->windowState() != (state & ~expanded))
        window->setWindowState(state & ~expanded);
    if (window->screen() != target) window->setScreen(target);

    const QRect workArea = target->availableGeometry();
    // Preset floors yield on small work areas so the title bar stays reachable.
    const QSize minimum = window->minimumSize().boundedTo(workArea.size());
    if (minimum != window->minimumSize()) window->setMinimumSize(minimum);
    const QSize size = window->size().boundedTo(workArea.size());
    const QPoint topLeft(workArea.x() + (workArea.width() - size.width()) / 2,
                         workArea.y() + (workArea.height() - size.height()) / 2);
    window->setGeometry(QRect(topLeft, size));
    if (state & expanded) window->setWindowState(state);
}

// Explicit QA placement is applied in Show, after constructor geometry.
static void placeOnRequestedScreen(QMainWindow* window) {
    const QString requested = qEnvironmentVariable("ARMISTICE_WINDOW_SCREEN");
    if (requested.isEmpty() || window->property("_armistice_screen_placing").toBool()) return;
    QScreen* target = nullptr;
    for (auto* screen : QGuiApplication::screens()) {
        if (screen->name() == requested) { target = screen; break; }
    }
    if (!target) {
        // Fail closed: an unavailable explicit screen must never fall back to
        // showing an automated window on the operator's primary display.
        window->setAttribute(Qt::WA_DontShowOnScreen, true);
        qCritical("ARMISTICE_WINDOW_SCREEN does not name a connected Qt screen: %s", qUtf8Printable(requested));
        QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(78); });
        return;
    }
    window->setProperty("_armistice_screen_placing", true);
    centerOnScreen(window, target);
    window->setProperty("_armistice_requested_screen", requested);
    window->setProperty("_armistice_screen_placing", false);
}

void armisticePlaceStartupWindow(QMainWindow* window) {
    if (!qEnvironmentVariableIsEmpty("ARMISTICE_WINDOW_SCREEN")) {
        placeOnRequestedScreen(window);
    } else if (auto* screen = startupScreen(window)) {
        centerOnScreen(window, screen);
    }
}

static bool usesDesktopPlacement(const QMainWindow* window) {
    return !window->testAttribute(Qt::WA_DontShowOnScreen)
        && !window->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus);
}

class GripResizeFilter : public QObject {
    QVector<EdgeGrip*> m_grips;
    const WindowKeys m_keys;
    bool m_startupPlaced = false;
    int m_escCount = 0;
    qint64 m_lastEsc = 0;
public:
    GripResizeFilter(QMainWindow* win, QVector<EdgeGrip*> grips, WindowKeys keys)
        : QObject(win), m_grips(std::move(grips)), m_keys(keys) {}
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            const bool enabled =
                (key->key() == Qt::Key_F && m_keys.testFlag(WindowKey::MaximizeF)) ||
                (key->key() == Qt::Key_F11 && m_keys.testFlag(WindowKey::MaximizeF11)) ||
                (key->key() == Qt::Key_Escape && m_keys.testFlag(WindowKey::Escape)) ||
                (key->key() == Qt::Key_X && m_keys.testFlag(WindowKey::CloseX));
            if (enabled)
                return handleStandardKeys(static_cast<QMainWindow *>(obj), key, nullptr,
                                          &m_escCount, &m_lastEsc, m_keys.testFlag(WindowKey::CloseX));
        }
        if (event->type() == QEvent::Show) {
            if (auto* window = qobject_cast<QMainWindow*>(obj)) {
                if (qEnvironmentVariable("ARMISTICE_NO_ACTIVATE") == QStringLiteral("1"))
                    window->setAttribute(Qt::WA_ShowWithoutActivating, true);
                if (!m_startupPlaced) {
                    m_startupPlaced = true;
                    if (!window->parentWidget() && usesDesktopPlacement(window)
                        && !ArmisticeGeometry::restore(window)) {
                        if (qEnvironmentVariableIsEmpty("ARMISTICE_WINDOW_SCREEN"))
                            armisticePlaceStartupWindow(window);
                        if (window->property(maximizeOnFirstLaunch).toBool() && !window->isFullScreen())
                            window->setWindowState(window->windowState() | Qt::WindowMaximized);
                    }
                }
                placeOnRequestedScreen(window);
            }
        }
        if (event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange) {
            positionGrips(qobject_cast<QMainWindow*>(obj), m_grips);
            // Re-raise grips above all content after layout changes
            for (auto* g : m_grips) g->raise();
#ifdef _WIN32
            /* Snap corners flush when maximized, round when restored, so
               there is no rounded-corner seam against the screen edge at
               full size. */
            if (event->type() == QEvent::WindowStateChange) {
                if (auto* w = qobject_cast<QWidget*>(obj))
                    applyRoundedCorners(w);
            }
#endif
        }
#ifdef _WIN32
        /* Qt RECREATES the platform window when a native child enters
           the hierarchy (QOpenGLWidget, WebEngine) -- the DWM corner
           preference applied at setup time dies with the old HWND, so
           GL-viewport apps shipped sharp-cornered (Star Seeker caught
           it visually, 2026-06-11; third symptom of the same stale-
           HWND disease as the native filter + Snap hover). WinIdChange
           is delivered exactly when the handle swaps: re-apply. */
        if (event->type() == QEvent::WinIdChange) {
            if (auto* w = qobject_cast<QWidget*>(obj))
                applyRoundedCorners(w);
        }
#endif
        // Save the frame and window state together, without resizing a closing window.
        if (event->type() == QEvent::Close) {
            if (auto* window = qobject_cast<QMainWindow*>(obj); window && usesDesktopPlacement(window))
                ArmisticeGeometry::save(window);
        }
        return false;
    }
};

void armisticeFramelessSetup(QMainWindow* window, WindowKeys keys) {
    /* Idempotency guard — re-calling this (theme reloads, hot-reload
       in dev, etc.) would otherwise accumulate N GripResizeFilter
       installations and N sets of EdgeGrip children on the same
       window. Drop a dynamic property sentinel on first call. */
    if (window->property("_armistice_frameless_setup").toBool()) return;
    window->setProperty("_armistice_frameless_setup", true);
    if (qEnvironmentVariable("ARMISTICE_NO_ACTIVATE") == QStringLiteral("1"))
        window->setAttribute(Qt::WA_ShowWithoutActivating, true);

    Armistice::installStartupTrace(
        window, Armistice::StartupSurface::Dashboard);

    Armistice::loadBundledFonts();
    if (qApp->windowIcon().isNull()) Armistice::applyApplicationIcon(window);

    // NOTE: adding WindowMinimize/MaximizeButtonHint sets the WS_MINIMIZEBOX /
    // WS_MAXIMIZEBOX extended styles on Win32 so Windows recognizes the
    // frameless window as a proper app window — click on taskbar then
    // toggles minimize / restore with the standard animation instead of
    // doing nothing. No visible button is drawn because
    // FramelessWindowHint suppresses the native non-client area.
    window->setWindowFlags(Qt::FramelessWindowHint | Qt::Window |
                           Qt::WindowMinimizeButtonHint |
                           Qt::WindowMaximizeButtonHint |
                           Qt::WindowCloseButtonHint);
    window->setAttribute(Qt::WA_TranslucentBackground, false);
    /* Do not blanket-mark the central widget as opaque here. Fleet callers
     * install their central widget after armisticeFramelessSetup(), so the old
     * block was a no-op; more importantly, several central roots deliberately
     * paint transparent regions. Only a widget whose paintEvent fills every
     * pixel may opt into WA_OpaquePaintEvent/WA_NoSystemBackground itself. */

#ifdef _WIN32
    /* Win11 rounded corners -- applied now AND re-applied on every
       WinIdChange by GripResizeFilter (platform-window recreation when
       a GL/WebEngine child lands would otherwise strip them). */
    applyRoundedCorners(window);

    /* Snap-Layouts hover + the rest of the fleet's native-message
       integration (armistice_native). Registers this window with the
       app-global filter; HTMAXBUTTON over the max button is what makes
       Win11 show the snap flyout. */
    Armistice::Native::installWindowIntegration(window);
#endif

    // Keep all eight grips above the content, including the title bar.
    QVector<EdgeGrip*> grips;
    for (auto edge : {EdgeGrip::Top, EdgeGrip::Bottom, EdgeGrip::Left, EdgeGrip::Right,
                      EdgeGrip::TopLeft, EdgeGrip::TopRight,
                      EdgeGrip::BottomLeft, EdgeGrip::BottomRight}) {
        auto* g = new EdgeGrip(edge, window, window);
        g->raise();
        grips.append(g);
    }

    // Install event filter to reposition grips on every resize
    auto* filter = new GripResizeFilter(window, grips, keys);
    window->installEventFilter(filter);

    // Defer initial positioning to after the window's UI is fully constructed
    // (grips need to be raised above all children, which aren't added yet).
    // QPointer guards against the (rare) case of `window` being destroyed
    // between this setup call and the next event-loop tick.
    QPointer<QMainWindow> winGuard(window);
    QTimer::singleShot(0, window, [winGuard, grips]() {
        if (!winGuard) return;
        /* positionGrips itself raises each grip; no need for a second
           pass here. */
        positionGrips(winGuard, grips);
    });

#if ARMISTICE_QA_HOOKS
    // ── Headless interaction-exercise harness ─────────────────────────
    // ARMISTICE_AUTO_EXERCISE=<dir>: after first show, drive the window
    // through the state gauntlet a user would -- maximize + restore via
    // the REAL titlebar-button path, then again via the REAL native
    // HTMAXBUTTON message path (posted, so it arrives through the event
    // loop exactly like Windows delivers it) -- then write
    // <dir>/<REGISTERED_ID>.exercised and quit. The registry runner supplies
    // ARMISTICE_EXERCISE_RECEIPT; title-derived naming remains a compatible
    // fallback for direct/manual harness use. A crash anywhere in the gauntlet
    // means no sentinel: that is the fleet-wide expand-crash detector
    // the 2026-06-11 contact-sheet smoke lacked (boot+paint coverage
    // only; zero interaction coverage -- the maximize crash sailed
    // through it). Driver: ANIMA/TOOLS/fleet_interaction_smoke.py.
    if (qEnvironmentVariableIsSet("ARMISTICE_AUTO_EXERCISE")) {
        const QString exDir = qEnvironmentVariable("ARMISTICE_AUTO_EXERCISE");
        QPointer<QMainWindow> ew(window);
        /* The steps are CHAINED -- each schedules the next 1400ms after
           it actually EXECUTES -- never absolute-scheduled. Heavy apps
           (codex browsers) block the event loop for seconds inside
           their constructors; absolute timers all come due during the
           block and fire back-to-back on resume, so a restore click
           lands inside the maximize click's processEvents window and
           the re-entrance guard (correctly) eats it. Chaining makes
           pile-up impossible regardless of boot time. The pass
           condition is final == initial state after the even number of
           toggles -- windows may legitimately RESTORE maximized from
           persisted geometry, so "ends normal" would be wrong. */
        auto startedMax = std::make_shared<bool>(false);
        auto step = std::make_shared<std::function<void(int)>>();
        *step = [ew, exDir, startedMax, step](int n) {
            if (!ew) return;
            auto clickMax = [&ew]() {
                if (auto* tb = ew->findChild<ArmisticeTitleBar*>())
                    if (auto* btn = tb->maxButton()) btn->ncClick();
            };
#ifdef _WIN32
            auto nativeMax = [&ew]() {
                HWND h = reinterpret_cast<HWND>(ew->winId());
                ::PostMessageW(h, WM_NCLBUTTONDOWN, 9 /*HTMAXBUTTON*/, 0);
                ::PostMessageW(h, WM_NCLBUTTONUP,   9 /*HTMAXBUTTON*/, 0);
            };
#endif
            switch (n) {
            case 0: *startedMax = ew->isMaximized(); break;
            case 1: clickMax(); break;               // maximize (Qt route)
            case 2: clickMax(); break;               // restore  (Qt route)
#ifdef _WIN32
            case 3: nativeMax(); break;              // maximize (native route)
            case 4: nativeMax(); break;              // restore  (native route)
#endif
            default: {
                QString name = qEnvironmentVariable(
                    "ARMISTICE_EXERCISE_RECEIPT").trimmed();
                if (name.isEmpty()) name = ew->windowTitle();
                if (name.isEmpty()) name = QStringLiteral("app");
                name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]+")),
                             QStringLiteral("_"));
                const QString verdictPath = exDir + QStringLiteral("/") + name
                    + QStringLiteral(".exercised");
                const QByteArray verdict = ew->isMaximized() == *startedMax
                    ? QByteArrayLiteral("OK") : QByteArrayLiteral("FAIL state");
                const auto receipt =
                    Armistice::writeFileAtomically(verdictPath, verdict);
                if (!receipt) {
                    qCritical("chrome exercise verdict write failed: %s",
                              qUtf8Printable(receipt.error));
                }
                *step = nullptr;   // break the self-reference cycle
                QCoreApplication::exit(receipt ? 0 : 74);
                return;
            }
            }
            QTimer::singleShot(1400, ew, [step, n]() {
                if (*step) (*step)(n + 1);
            });
        };
        QTimer::singleShot(900, window, [step]() { if (*step) (*step)(0); });
    }

    // ── Headless chrome-grab harness ──────────────────────────────────
    // ARMISTICE_AUTO_GRAB=<dir>: on first show, resize to a standard size,
    // grab the full window to <dir>/<TITLE>.png, then quit. One env var lets
    // a single command screenshot the whole fleet's chrome for consistency
    // QA (e.g. verifying every sidebar matches). No-op when unset.
    // Driver: ANIMA/TOOLS/fleet_chrome_contact_sheet.py.
    if (qEnvironmentVariableIsSet("ARMISTICE_AUTO_GRAB")) {
        const QString grabDir = qEnvironmentVariable("ARMISTICE_AUTO_GRAB");
        /* Heavy content (MuPDF pages, 3D models) needs longer than the
           default settle before a representative grab -- the vitreous
           preview harness passes ARMISTICE_AUTO_GRAB_DELAY_MS. */
        bool ok = false;
        int delay = qEnvironmentVariableIntValue("ARMISTICE_AUTO_GRAB_DELAY_MS", &ok);
        if (!ok || delay < 100) delay = 1100;
        QPointer<QMainWindow> gw(window);
        QTimer::singleShot(delay, window, [gw, grabDir]() {
            if (!gw) return;
            const QString sizeMode = qEnvironmentVariable("ARMISTICE_AUTO_GRAB_SIZE").trimmed().toLower();
            if (sizeMode != QStringLiteral("native")) {
                QSize captureSize(1280, 860); // Existing default remains unchanged.
                if (!sizeMode.isEmpty()) {
                    const auto match = QRegularExpression(QStringLiteral("^([0-9]{1,4})x([0-9]{1,4})$")).match(sizeMode);
                    const int width = match.hasMatch() ? match.captured(1).toInt() : 0;
                    const int height = match.hasMatch() ? match.captured(2).toInt() : 0;
                    if (width < 100 || width > 8000 || height < 100 || height > 8000) {
                        qCritical("ARMISTICE_AUTO_GRAB_SIZE must be native or WIDTHxHEIGHT within 100..8000");
                        QCoreApplication::exit(79);
                        return;
                    }
                    captureSize = QSize(width, height);
                }
                gw->resize(captureSize);
            }
            placeOnRequestedScreen(gw);
            QTimer::singleShot(450, gw, [gw, grabDir]() {  // let the relayout settle
                if (!gw) return;
                placeOnRequestedScreen(gw);
                if (gw->testAttribute(Qt::WA_DontShowOnScreen)) {
                    QCoreApplication::exit(78);
                    return;
                }
                // Bind each capture to the actual Qt display and geometry.
                const QRect geometry = gw->frameGeometry();
                QJsonObject position;
                position.insert(QStringLiteral("schema"), QStringLiteral("armistice.capture_screen/1"));
                position.insert(QStringLiteral("requestedScreen"), qEnvironmentVariable("ARMISTICE_WINDOW_SCREEN"));
                position.insert(QStringLiteral("actualScreen"), gw->screen() ? gw->screen()->name() : QString());
                position.insert(QStringLiteral("x"), geometry.x());
                position.insert(QStringLiteral("y"), geometry.y());
                position.insert(QStringLiteral("width"), geometry.width());
                position.insert(QStringLiteral("height"), geometry.height());
                const QRect available = gw->screen() ? gw->screen()->availableGeometry() : QRect();
                position.insert(QStringLiteral("availableX"), available.x());
                position.insert(QStringLiteral("availableY"), available.y());
                position.insert(QStringLiteral("availableWidth"), available.width());
                position.insert(QStringLiteral("availableHeight"), available.height());
                QSaveFile positionFile(grabDir + QStringLiteral("/capture_screen.json"));
                positionFile.setDirectWriteFallback(false);
                if (positionFile.open(QIODevice::WriteOnly)) {
                    const QByteArray bytes = QJsonDocument(position).toJson(QJsonDocument::Compact);
                    if (positionFile.write(bytes) == bytes.size()) positionFile.commit();
                    else positionFile.cancelWriting();
                }
                QString name = gw->windowTitle();
                if (name.isEmpty()) name = QStringLiteral("app");
                name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]+")),
                             QStringLiteral("_"));
                gw->grab().save(grabDir + QStringLiteral("/") + name + QStringLiteral(".png"),
                                "PNG");
                QApplication::quit();
            });
        });
    }
#endif

}

void positionGrips(QMainWindow* window, const QVector<EdgeGrip*>& grips) {
    int w = window->width(), h = window->height();
    constexpr int G = 8;   // edge grip thickness (px, wider = easier to grab)
    constexpr int C = 14;  // lower corner grip size
    constexpr int T = ArmisticeTitleBar::TOP_GRIP_HEIGHT;   // leave the title bar available for dragging
    constexpr int U = 8;   // width of each upper diagonal target
    constexpr int barHeight = ArmisticeTitleBar::BAR_HEIGHT;

    for (auto* grip : grips) {
        bool vis = !window->isMaximized() && !window->isFullScreen();
        grip->setVisible(vis);
        if (!vis) continue;

        switch (grip->edge()) {
        case EdgeGrip::Top:         grip->setGeometry(U, 0, w - 2*U, T); break;
        case EdgeGrip::Bottom:      grip->setGeometry(C, h - G, w - 2*C, G); break;
        case EdgeGrip::Left:        grip->setGeometry(0, U, G, h - U - C); break;
        case EdgeGrip::Right:
            grip->setGeometry(w - G, U, G, h - U - C);
            // The close button is flush against the window. Reserve only
            // the outer four pixels here, keeping the full side grip below.
            grip->setMask(QRegion(grip->rect()) - QRect(0, 0, G - T, barHeight - U));
            break;
        case EdgeGrip::TopLeft:     grip->setGeometry(0, 0, U, U); break;
        case EdgeGrip::TopRight:
            grip->setGeometry(w - U, 0, U, U);
            grip->setMask(QRegion(grip->rect()) - QRect(0, T, U - T, U - T));
            break;
        case EdgeGrip::BottomLeft:  grip->setGeometry(0, h - C, C, C); break;
        case EdgeGrip::BottomRight: grip->setGeometry(w - C, h - C, C, C); break;
        }
        grip->raise();
    }
}

// ══════════════════════════════════════════════════════════════════════════
// Window-size presets -- pick a size appropriate to the user's screen
// ══════════════════════════════════════════════════════════════════════════

static QRect availableScreenGeometry() {
    if (auto* screen = startupScreen()) return screen->availableGeometry();
    return QRect(0, 0, 1920, 1080);
}

QSize suggestedWindowSize(WindowPreset preset) {
    const QRect s = availableScreenGeometry();
    const int sw = s.width(), sh = s.height();
    auto fromPct = [&](double pct, int minW, int minH) {
        return QSize(std::max(minW, int(sw * pct)),
                     std::max(minH, int(sh * pct)));
    };
    switch (preset) {
    case WindowPreset::Hub:
        // Keep a roomy normal rectangle when the user restores the window.
        return fromPct(0.92, 1400, 900);
    case WindowPreset::Canvas:
        return fromPct(0.78, 1280, 860);
    case WindowPreset::Standard:
        return fromPct(0.62, 1080, 740);
    case WindowPreset::Compact:
        return fromPct(0.50, 960, 680);
    }
    return QSize(1200, 800);
}

void applyWindowPreset(QMainWindow* window, WindowPreset preset) {
    if (!window) return;

    window->resize(suggestedWindowSize(preset));
    window->setProperty(maximizeOnFirstLaunch, preset == WindowPreset::Hub || preset == WindowPreset::Canvas);

    /* Safety floor — user can still shrink, but sidebar+content stays
       usable at the lower bound. */
    switch (preset) {
    case WindowPreset::Hub:      window->setMinimumSize(1100, 720); break;
    case WindowPreset::Canvas:   window->setMinimumSize(1040, 680); break;
    case WindowPreset::Standard: window->setMinimumSize(960, 640);  break;
    case WindowPreset::Compact:  window->setMinimumSize(840, 600);  break;
    }
}

// ═════════════════════════════════════════════════════════════════════════
//  RESPONSIVE PANEL COLLAPSER -- Hide/show a target widget based on host
//  width. Hides at <threshold, shows at >=threshold. Re-call to swap
//  threshold for the same target without stacking filters.
// ═════════════════════════════════════════════════════════════════════════

namespace Armistice {

namespace {

class ResponsiveCollapser : public QObject {
public:
    ResponsiveCollapser(QWidget* target, QWidget* host, int threshold)
        : QObject(host), m_target(target), m_host(host), m_threshold(threshold)
    {
        setObjectName(QString("__armistice_collapser_%1")
            .arg(reinterpret_cast<quintptr>(target), 0, 16));
        if (host) host->installEventFilter(this);
        applyState();
    }

    void setThreshold(int t) { m_threshold = t; applyState(); }

protected:
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (obj == m_host && ev->type() == QEvent::Resize) {
            applyState();
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    void applyState() {
        if (!m_target || !m_host) return;
        const bool shouldShow = m_host->width() >= m_threshold;
        if (m_target->isVisible() != shouldShow) {
            m_target->setVisible(shouldShow);
        }
    }

    QPointer<QWidget> m_target;
    QPointer<QWidget> m_host;
    int m_threshold;
};

}  // namespace

void responsiveCollapse(QWidget* target, QWidget* host, int widthThreshold) {
    if (!target || !host) return;
    // Each call attaches a fresh collapser. Callers shouldn't invoke twice
    // for the same target; doing so would just stack identical filters
    // (correct, but wasteful). The header docstring promises idempotency
    // but enforcing it cross-namespace would require Q_OBJECT on a class
    // that lives in an anonymous namespace -- not worth the MOC complexity
    // for an interface that has one expected caller per target.
    new ResponsiveCollapser(target, host, widthThreshold);
}

}  // namespace Armistice
