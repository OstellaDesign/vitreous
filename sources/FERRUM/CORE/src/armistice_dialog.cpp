/*
 * ARMISTICE DIALOG -- implementation
 *
 * Frameless modal dialog that matches the ArmisticeTitleBar chrome:
 *   - Ebony oak grain title bar with a moss vine along the lower edge,
 *     seeded from the identity hash (same renderGrain as the main title bar)
 *   - Real AlchemicalButton(FIRE) for close, with RUBEDO hover/press
 *     matching the title bar close affordance
 *   - Tighter hierarchical body layout: glyph + title line + detail
 *     block + button strip, with reduced padding between zones
 *
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_dialog.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_chrome.h"   // AlchemicalButton

#include <QApplication>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QCloseEvent>
#include <QFont>
#include <QFontMetrics>
#include <random>
#include <cmath>

using namespace Armistice;

// ── Layout constants ──────────────────────────────────────────────────
// BAR_H MUST equal BTN_BOX (= AlchemicalButton::BTN_SIZE in chrome.cpp)
// otherwise the Fire close button overflows the title bar area.
static constexpr int BAR_H        = 35;    // title bar height (matches ArmisticeTitleBar)
static constexpr int BTN_BOX      = 35;    // alchemical close button size
static constexpr int MARGIN_X     = 22;    // horizontal body padding
static constexpr int MARGIN_TOP   = 14;    // top padding under title bar
static constexpr int MARGIN_BOT   = 14;    // bottom padding over button strip
static constexpr int GLYPH_SIZE   = 32;    // kind glyph on the left
static constexpr int BUTTON_H     = 32;
static constexpr int DIALOG_MIN_W = 480;   // wide enough for CANCEL + OK + spacing
static constexpr int DIALOG_MIN_H = 160;

// Grain rendering is now shared via Armistice::renderWoodGrain (see
// armistice_chrome.h). The local static version this file used to
// carry has been removed -- a single canonical implementation lives
// in chrome.cpp so the whole suite renders the same wood.

// ══════════════════════════════════════════════════════════════════════
// CONSTRUCTOR
// ══════════════════════════════════════════════════════════════════════

ArmisticeDialog::ArmisticeDialog(QWidget* parent,
                                 const QString& title,
                                 const QString& identityLat,
                                 Kind kind)
    : QDialog(parent)
    , m_kind(kind)
    , m_identityLat(identityLat.isEmpty() ? resolveIdentityLat("MERCURIUS")
                                          : identityLat)
    , m_title(title)
{
    setWindowFlags(Qt::FramelessWindowHint | Qt::Dialog);
    setAttribute(Qt::WA_TranslucentBackground, false);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
    setModal(true);
    setWindowTitle(m_title);
    setAccessibleName(m_title);

    m_accent = accentForKind();
    setMinimumSize(DIALOG_MIN_W, DIALOG_MIN_H);
    setupUi();
}

ArmisticeDialog::~ArmisticeDialog() = default;

// ══════════════════════════════════════════════════════════════════════
// KIND -> visuals
// ══════════════════════════════════════════════════════════════════════

QString ArmisticeDialog::glyphForKind() const
{
    // Alchemical symbols from the Liber Alchymiae:
    switch (m_kind) {
    case Question: return QStringLiteral("\u263F");  // ☿  Mercury (inquiry, the messenger)
    case Info:     return QStringLiteral("\u2609");  // ☉  Sol (illumination, knowledge)
    case Warning:  return QStringLiteral("\u2644");  // ♄  Saturn (lead, caution, gravitas)
    case Error:    return QStringLiteral("\u2720");  // ✠  Maltese cross (dissolution, failure)
    }
    return QStringLiteral("\u263F");
}

QColor ArmisticeDialog::accentForKind() const
{
    switch (m_kind) {
    case Warning: return Palette::OPHANIM;
    case Error:   return Palette::RUBEDO;
    case Question:
    case Info:
    default:      return identityColors(m_identityLat).first;
    }
}

// ══════════════════════════════════════════════════════════════════════
// UI
// ══════════════════════════════════════════════════════════════════════

void ArmisticeDialog::setupUi()
{
    // Global sheet pulls theme + identity accent for buttons.
    setStyleSheet(mainWindowCss() + buttonCss(m_accent));

    // Root layout: reserve title bar strip via top margin, then body.
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(1, BAR_H, 1, 1);   // title bar is painted in paintEvent
    root->setSpacing(0);

    // --- Body container ---
    auto *body = new QWidget(this);
    body->setObjectName("dialogBody");
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(MARGIN_X, MARGIN_TOP, MARGIN_X, MARGIN_BOT);
    bodyLayout->setSpacing(12);

    // --- Text area (glyph removed — watermark in paintEvent replaces it) ---

    m_textLabel = new QLabel(body);
    m_textLabel->setWordWrap(true);
    m_textLabel->setTextFormat(Qt::RichText);
    m_textLabel->setStyleSheet(
        QString("color: %1; background: transparent; "
                "font-family: %2; font-size: 13px; line-height: 140%%; "
                "padding: 2px 0 0 0;")
            .arg(toHex(Theme::TEXT), Fonts::BODY_CHAIN));
    m_textLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    bodyLayout->addWidget(m_textLabel);

    // Thin divider between body and buttons -- visual hierarchy anchor
    auto *divider = new QWidget(body);
    divider->setFixedHeight(1);
    divider->setStyleSheet(QString("background: %1;")
        .arg(toHex(Expansion::FILUM())));
    bodyLayout->addSpacing(4);
    bodyLayout->addWidget(divider);
    bodyLayout->addSpacing(2);

    // --- Button strip ---
    m_buttonStrip = new QWidget(body);
    m_buttonLayout = new QHBoxLayout(m_buttonStrip);
    m_buttonLayout->setContentsMargins(0, 0, 0, 0);
    m_buttonLayout->setSpacing(10);
    m_buttonLayout->addStretch(1);
    bodyLayout->addWidget(m_buttonStrip);

    root->addWidget(body, 1);

    // --- Close button: real AlchemicalButton(FIRE) matching title bar ---
    // Parented directly on the dialog (not inside body) so it can float
    // over the painted title bar strip.
    auto *btnClose = new AlchemicalButton(AlchemicalButton::FIRE, this);
    // Identity-derived resting patina, matches title bar
    btnClose->setIdentity(identityColors(m_identityLat).first);
    btnClose->setGeometry(width() - BTN_BOX, 0, BTN_BOX, BAR_H);
    btnClose->raise();
    connect(btnClose, &AlchemicalButton::clicked, this, &QDialog::reject);
    btnClose->setObjectName("dialogCloseBtn");
}

// ══════════════════════════════════════════════════════════════════════
// API
// ══════════════════════════════════════════════════════════════════════

void ArmisticeDialog::setText(const QString& html)
{
    if (m_textLabel) {
        m_textLabel->setText(html);
        m_textLabel->adjustSize();
    }
    adjustSize();
}

QPushButton* ArmisticeDialog::addButton(const QString& label, Role role, bool primary)
{
    auto *btn = new QPushButton(label, m_buttonStrip);
    btn->setMinimumHeight(BUTTON_H);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setAccessibleName(label);

    // Dialog-specific button style: smaller font (11px) + tighter padding
    // and letter-spacing than the global buttonCss, so labels like CANCEL
    // don't need a huge min-width to avoid clipping.
    static constexpr int DIALOG_BTN_FONT_PX = 11;
    static constexpr int DIALOG_BTN_PAD_H   = 14;
    static constexpr double DIALOG_BTN_LETTER_SP = 1.0;

    const QColor baseAccent = primary ? m_accent : Palette::CINIS;
    const QString dialogBtnCss =
        buttonCss(baseAccent)
      + QString("QPushButton { font-size: %1px; padding: 8px %2px; "
                "letter-spacing: %3px; }")
            .arg(DIALOG_BTN_FONT_PX)
            .arg(DIALOG_BTN_PAD_H)
            .arg(DIALOG_BTN_LETTER_SP);
    btn->setStyleSheet(dialogBtnCss);
    if (primary) {
        m_primaryBtns.append(btn);
        btn->setDefault(true);
        btn->setAutoDefault(true);
    } else {
        btn->setAutoDefault(false);
    }

    // Width floor: compute enough room for the label with the button font,
    // letter-spacing, and both sides of horizontal padding, plus a generous
    // safety margin because QSS-applied font metrics don't perfectly match
    // QFont-measured metrics.
    QFont measureFont = btn->font();
    measureFont.setPixelSize(DIALOG_BTN_FONT_PX);
    QFontMetrics fm(measureFont);
    int textW = fm.horizontalAdvance(label);
    int spaces = qMax(0, label.size() - 1);
    int needed = textW
               + spaces * static_cast<int>(DIALOG_BTN_LETTER_SP)
               + DIALOG_BTN_PAD_H * 2
               + 28;  // safety margin
    btn->setMinimumWidth(qMax(100, needed));

    switch (role) {
    case Accept:
        connect(btn, &QPushButton::clicked, this, &QDialog::accept);
        break;
    case Reject:
        connect(btn, &QPushButton::clicked, this, &QDialog::reject);
        break;
    case Neutral:
        break;
    }

    m_buttonLayout->addWidget(btn);
    return btn;
}

// ══════════════════════════════════════════════════════════════════════
// PAINT -- ebony grain title bar + outer accent border
// ══════════════════════════════════════════════════════════════════════

void ArmisticeDialog::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const int w = width();
    const int h = height();

    // Body fill below the title bar
    p.fillRect(QRect(0, BAR_H, w, h - BAR_H), Theme::PAPER);

    // --- Watermark: alchemical glyph, oversized, bleeding off the left edge.
    // Slightly smaller than full dialog height, anchored bottom-left so the
    // right portion is visible behind the text as an embossed watermark. ---
    {
        p.save();
        p.setClipRect(QRect(0, BAR_H, w, h - BAR_H));
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const QString glyph = glyphForKind();
        // 80% of body height — slightly larger, centered in body
        const int bodyH = h - BAR_H;
        const int glyphPx = int(bodyH * 0.8);

        QFont gf(Fonts::ALCHEMICAL);
        gf.setPixelSize(glyphPx);
        gf.setBold(true);
        p.setFont(gf);

        QColor watermark = m_accent;
        watermark.setAlphaF(0.03f);
        p.setPen(watermark);

        // Centered vertically in the body area (below title bar),
        // 1/3 bled off the left edge.
        QFontMetrics wfm(gf);
        int gw = wfm.horizontalAdvance(glyph);
        int gh = wfm.ascent();
        int bodyCenterY = BAR_H + bodyH / 2;
        int gx = -gw / 3;                          // 1/3 off left edge
        int gy = bodyCenterY + gh / 2;              // vertically centered

        p.drawText(gx, gy, glyph);
        p.restore();
    }

    // --- Title bar: cached grain pixmap ---
    /* Compare against m_grainCacheW (logical-px) instead of
       m_grainCache.width() which returns *device* pixels on HiDPI —
       on a 200% display the compare would always miss and we'd
       regenerate the whole grain pixmap every single paint. */
    if (m_grainCache.isNull() || m_grainCacheW != w) {
        // Seed from identity (same approach as ArmisticeTitleBar)
        int asciiSum = 0;
        for (const QChar& ch : m_identityLat)
            asciiSum += ch.unicode();
        double raw_a = (asciiSum % 256) / 255.0;
        double raw_m = ((asciiSum * 137) % 256) / 255.0;
        // Sacred-constant coefficients: F_FERRITE structural = 1.1065
        // (1/2 + 1/sqrt(e)). Shift from legacy 1.1065 is within 200 ppm —
        // dialog ebony-grain seeds are deterministic-from-identity, not
        // canon-entity lookups, so the grain pattern shifts imperceptibly.
        double alpha = ((raw_a * 0.6620 * 1.1065 / 0.6065) * (1 + 0.011503) * 10) - 5.0;
        double mu = (raw_m * 15.0) * 0.3678 + 1.1065;
        // Compute in unsigned space to avoid implementation-defined
        // overflow on the literal 0x9E3779B1 (which exceeds INT_MAX).
        // Cast to int only at the end where renderEbonyGrain expects.
        quint32 seedU = static_cast<quint32>(std::abs(alpha) * 10000)
                      + static_cast<quint32>(std::abs(mu) * 1000);
        // Patch-in: mix dialog-kind so Error/Warning dialogs have
        // distinct grain signatures from Question/Info.
        seedU ^= (static_cast<quint32>(m_kind) * 0x9E3779B1u);
        int rngSeed = static_cast<int>(seedU & 0x7FFFFFFFu);   // positive int

        auto pat = identityPatina(identityColors(m_identityLat).first);
        m_grainCache = renderEbonyGrain(w, BAR_H, rngSeed,
                                        pat.mid, pat.light, pat.dim);
        m_grainCacheW = w;
    }
    p.drawPixmap(0, 0, m_grainCache);

    // Title text -- Consolas 12px bold DIM, matching ArmisticeTitleBar.
    // No "ARMISTICE //" prefix inside a dialog (redundant -- we're already
    // inside an Armistice app window).
    QFont tf("Consolas");
    tf.setPixelSize(12);
    tf.setBold(true);
    tf.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
    p.setFont(tf);
    p.setPen(Theme::DIM);
    QFontMetrics fm(tf);
    const int ty = (BAR_H + fm.ascent() - fm.descent()) / 2;
    p.drawText(14, ty, m_title.toUpper());

    // Outer 1px border in accent for the whole dialog
    p.setPen(QPen(m_accent, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(0, 0, w - 1, h - 1);
}

// ══════════════════════════════════════════════════════════════════════
// Keep the close button glued to the upper-right on resize
// ══════════════════════════════════════════════════════════════════════

void ArmisticeDialog::resizeEvent(QResizeEvent* event)
{
    /* Keep the close button glued to the upper-right corner at every
       size. setupUi positions it once from the pre-show width (often
       the minimum-size placeholder), so without this any adjustSize()
       triggered by setText() / addButton() leaves the button floating
       in the wrong spot until the user happens to click in the dialog.
    */
    if (auto *btn = findChild<AlchemicalButton*>("dialogCloseBtn"))
        btn->setGeometry(width() - BTN_BOX, 0, BTN_BOX, BAR_H);
    QDialog::resizeEvent(event);
}

void ArmisticeDialog::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && event->position().y() < BAR_H
        && event->position().x() < width() - BTN_BOX)
    {
        m_dragging = true;
        m_dragPos = event->globalPosition().toPoint() - frameGeometry().topLeft();
        event->accept();
        return;
    }
    QDialog::mousePressEvent(event);
}

void ArmisticeDialog::mouseMoveEvent(QMouseEvent* event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPosition().toPoint() - m_dragPos);
        event->accept();
        return;
    }
    QDialog::mouseMoveEvent(event);
}

// ══════════════════════════════════════════════════════════════════════
// INPUT
// ══════════════════════════════════════════════════════════════════════

void ArmisticeDialog::keyPressEvent(QKeyEvent* event)
{
    const int k = event->key();
    if (k == Qt::Key_Escape) {
        reject();
        return;
    }
    if ((k == Qt::Key_Return || k == Qt::Key_Enter) && !m_primaryBtns.isEmpty()) {
        m_primaryBtns.first()->click();
        return;
    }
    QDialog::keyPressEvent(event);
}

// ══════════════════════════════════════════════════════════════════════
// Convenience functions (Armistice:: namespace)
// ══════════════════════════════════════════════════════════════════════

namespace Armistice {

/* Resolve the dialog parent — fall back to the application's active
   window so a `nullptr` caller still gets a properly-positioned modal
   that inherits the icon and modal-block behavior from the app's
   primary window. Without this fallback, an orphan dialog appears at
   a random screen origin and the parent-modal block silently degrades
   to application-modal. */
static QWidget* resolveDialogParent(QWidget* p) {
    if (p) return p;
    if (auto *w = QApplication::activeWindow()) return w;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget *w : tops) if (w->isVisible() && !w->isHidden()) return w;
    return nullptr;
}

bool question(QWidget* parent, const QString& title, const QString& text,
              const QString& identityLat)
{
    ArmisticeDialog dlg(resolveDialogParent(parent), title, identityLat, ArmisticeDialog::Question);
    dlg.setText(text);
    dlg.addButton("CANCEL", ArmisticeDialog::Reject, /*primary*/ false);
    dlg.addButton("OK",     ArmisticeDialog::Accept, /*primary*/ true);
    return dlg.exec() == QDialog::Accepted;
}

bool confirmDestructiveAction(QWidget* parent,
                              const DestructiveActionRequest& request)
{
    if (request.severity == DestructiveActionSeverity::Reversible)
        return true;

    // A destructive confirmation must name both what will be affected and
    // what the user will lose. An incomplete request is a programming error;
    // fail closed instead of presenting a vague permission prompt.
    if (request.target.trimmed().isEmpty()
        || request.consequence.trimmed().isEmpty()) {
        qWarning("ARMISTICE destructive action rejected: target/consequence missing");
        return false;
    }

    const bool irreversible =
        request.severity == DestructiveActionSeverity::Irreversible;
    const QString title = request.title.trimmed().isEmpty()
        ? QStringLiteral("Confirm destructive action") : request.title;
    const QString action = request.actionLabel.trimmed().isEmpty()
        ? (irreversible ? QStringLiteral("DELETE PERMANENTLY")
                        : QStringLiteral("CONTINUE"))
        : request.actionLabel;
    const QString warningLine = irreversible
        ? QStringLiteral("<b>This action cannot be undone.</b>")
        : QStringLiteral("<b>This action may cause data loss.</b>");
    const QString body = QStringLiteral(
        "%1<br><br><b>Target:</b> %2<br><b>Consequence:</b> %3")
        .arg(warningLine,
             request.target.toHtmlEscaped(),
             request.consequence.toHtmlEscaped());

    ArmisticeDialog dlg(resolveDialogParent(parent), title,
                        request.identityLat,
                        irreversible ? ArmisticeDialog::Error
                                     : ArmisticeDialog::Warning);
    dlg.setText(body);

    // Safety invariant: Cancel is visually prominent, focused, and the
    // primary Enter action. The destructive choice requires navigation or a
    // deliberate click; Escape and the title-bar close also reject.
    QPushButton* cancel = dlg.addButton(
        QStringLiteral("CANCEL"), ArmisticeDialog::Reject, /*primary*/ true);
    QPushButton* destructive = dlg.addButton(
        action, ArmisticeDialog::Accept, /*primary*/ false);
    cancel->setAccessibleDescription(
        QStringLiteral("Cancel and preserve the named data"));
    destructive->setAccessibleDescription(
        irreversible
            ? QStringLiteral("Permanently perform the named destructive action")
            : QStringLiteral("Perform the named destructive action"));
    cancel->setFocus(Qt::OtherFocusReason);

    return dlg.exec() == QDialog::Accepted;
}

void info(QWidget* parent, const QString& title, const QString& text,
          const QString& identityLat)
{
    ArmisticeDialog dlg(resolveDialogParent(parent), title, identityLat, ArmisticeDialog::Info);
    dlg.setText(text);
    dlg.addButton("OK", ArmisticeDialog::Accept, /*primary*/ true);
    dlg.exec();
}

void warning(QWidget* parent, const QString& title, const QString& text,
             const QString& identityLat)
{
    ArmisticeDialog dlg(resolveDialogParent(parent), title, identityLat, ArmisticeDialog::Warning);
    dlg.setText(text);
    dlg.addButton("OK", ArmisticeDialog::Accept, /*primary*/ true);
    dlg.exec();
}

void error(QWidget* parent, const QString& title, const QString& text,
           const QString& identityLat)
{
    ArmisticeDialog dlg(resolveDialogParent(parent), title, identityLat, ArmisticeDialog::Error);
    dlg.setText(text);
    dlg.addButton("OK", ArmisticeDialog::Accept, /*primary*/ true);
    dlg.exec();
}

}  // namespace Armistice
