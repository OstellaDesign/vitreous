/*
 * ARMISTICE TOAST -- Full implementation
 * Port of armistice_toast.py.
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_toast.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_motion.h"
#include "armistice/armistice_runtime.h"
#include <QApplication>
#include <QDateTime>
#include <QFocusFrame>
#include <QKeyEvent>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QTextEdit>
#include <cmath>

using namespace Armistice;

// ══════════════════════════════════════════════════════════════════════════
// TOAST
// ══════════════════════════════════════════════════════════════════════════

Toast::Toast(QWidget* parent) : QLabel(parent)
{
    setAlignment(Qt::AlignCenter);
    updateThemeColor(Palette::OPHANIM);

    m_opacity = new QGraphicsOpacityEffect(this);
    m_opacity->setOpacity(0.0);
    setGraphicsEffect(m_opacity);
    hide();

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this, &Toast::fadeOut);
}

void Toast::updateThemeColor(const QColor& accent)
{
    setStyleSheet(QString(
        "QLabel { color: %1; background-color: rgba(10,9,8,220); "
        "font-family: %2; font-size: 13px; font-weight: bold; "
        "letter-spacing: 1px; padding: 10px 20px; "
        "border: 1px solid %3; border-radius: 6px; }"
    ).arg(toHex(accent), Fonts::MONO_CHAIN, toHex(Theme::BORDER)));
}

void Toast::show(const QString& message, int durationMs)
{
    setText(message);
    adjustSize();

    // Center over parent, 40px above bottom
    if (parentWidget()) {
        int px = (parentWidget()->width() - width()) / 2;
        int py = parentWidget()->height() - height() - 40;
        move(px, py);
    }

    QLabel::show();
    raise();

    /* Cancel any in-flight animation before spawning a new one —
       without this, overlapping show()/fadeOut() calls leave orphaned
       QPropertyAnimation objects fighting over the same opacity
       effect, producing visible flicker and a dangling `finished →
       hide` connection that can hide a now-visible toast. */
    if (m_fadeOut) { m_fadeOut->stop(); m_fadeOut = nullptr; }
    if (m_fadeIn)  { m_fadeIn->stop();  m_fadeIn  = nullptr; }

    if (Armistice::prefersReducedMotion()) {
        m_opacity->setOpacity(1.0);
        if (durationMs > 0) m_hideTimer->start(durationMs);
        return;
    }

    // Fade in (200ms, OutCubic)
    m_fadeIn = new QPropertyAnimation(m_opacity, "opacity");
    m_fadeIn->setDuration(200);
    m_fadeIn->setStartValue(0.0);
    m_fadeIn->setEndValue(1.0);
    m_fadeIn->setEasingCurve(QEasingCurve::OutCubic);
    /* Null the member when the animation self-destructs so later calls
       don't observe a dangling pointer as "in flight". */
    connect(m_fadeIn, &QPropertyAnimation::destroyed, this,
            [this]() { m_fadeIn = nullptr; });
    m_fadeIn->start(QAbstractAnimation::DeleteWhenStopped);

    if (durationMs > 0)
        m_hideTimer->start(durationMs);
}

void Toast::fadeOut()
{
    /* Same defense as show() — cancel the prior fade if any, so a
       second fadeOut() during the first's OutCubic doesn't double up. */
    if (m_fadeOut) { m_fadeOut->stop(); m_fadeOut = nullptr; }
    if (m_fadeIn)  { m_fadeIn->stop();  m_fadeIn  = nullptr; }

    if (Armistice::prefersReducedMotion()) {
        m_opacity->setOpacity(0.0);
        hide();
        return;
    }

    m_fadeOut = new QPropertyAnimation(m_opacity, "opacity");
    m_fadeOut->setDuration(500);
    m_fadeOut->setStartValue(m_opacity->opacity());
    m_fadeOut->setEndValue(0.0);
    m_fadeOut->setEasingCurve(QEasingCurve::InCubic);
    connect(m_fadeOut, &QPropertyAnimation::finished, this, &QLabel::hide);
    connect(m_fadeOut, &QPropertyAnimation::destroyed, this,
            [this]() { m_fadeOut = nullptr; });
    m_fadeOut->start(QAbstractAnimation::DeleteWhenStopped);
}

// ══════════════════════════════════════════════════════════════════════════
// KEYBINDING OVERLAY -- chip-flow two-column layout
// ══════════════════════════════════════════════════════════════════════════

#include <QPainter>
#include <QPainterPath>

KeybindingOverlay::KeybindingOverlay(QWidget* parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    if (parent) parent->installEventFilter(this);
    hide();
}

KeybindingOverlay::~KeybindingOverlay()
{
    /* Remove the parent-installed event filter explicitly. Qt cleans
       up filters on QObject destruction normally, but if this overlay
       is destroyed before its parent (rare reparent / dynamic overlay
       removal), the filter list leaks. */
    if (QWidget* p = parentWidget()) p->removeEventFilter(this);
}

void KeybindingOverlay::setBindings(const QList<Binding>& bindings)
{
    m_bindings = bindings;
    rebuild();
}

void KeybindingOverlay::setBindings(const QMap<QString, QString>& bindings)
{
    m_bindings.clear();
    for (auto it = bindings.begin(); it != bindings.end(); ++it)
        m_bindings.append({it.key(), it.value()});
    rebuild();
}

void KeybindingOverlay::toggle()
{
    if (isVisible()) {
        hide();
    } else {
        relayout();
        show();
        raise();
    }
}

void KeybindingOverlay::relayout()
{
    if (!parentWidget()) return;
    rebuild();
    /* m_buffer is rendered at max(parent.width, contentW) — see
       rebuild() — but resize the overlay to span the parent's full
       width unconditionally so the chip-flow content stays centered
       even after the parent grows. devicePixelRatio cancels itself
       out: we always go to logical parent width. */
    const int logW = parentWidget()->width();
    const int logH = int(m_buffer.height() / m_buffer.devicePixelRatio());
    setGeometry(0, (parentWidget()->height() - logH) / 2, logW, logH);
}

bool KeybindingOverlay::eventFilter(QObject* obj, QEvent* event)
{
    // toggle() always rebuilds against the latest size before showing.
    if (obj == parentWidget() && isVisible()) {
        switch (event->type()) {
        case QEvent::Resize:
        case QEvent::Move:
        case QEvent::Show:
        case QEvent::WindowStateChange:
            // Defer to the next event-loop tick so any in-flight layout
            // pass on the parent has fully settled before we read its size.
            QTimer::singleShot(0, this, [this] { if (isVisible()) relayout(); });
            break;
        default:
            break;
        }
    }
    return false;
}

void KeybindingOverlay::paintEvent(QPaintEvent*)
{
    if (!m_buffer.isNull()) {
        QPainter p(this);
        p.drawPixmap(0, 0, m_buffer);
    }
}

void KeybindingOverlay::rebuild()
{
    using namespace Armistice;

    // ── Fonts ──────────────────────────────────────────────────────────
    QFont titleFont(Fonts::DISPLAY_CHAIN);
    titleFont.setPixelSize(11);
    titleFont.setBold(true);
    titleFont.setLetterSpacing(QFont::AbsoluteSpacing, 6.0);

    QFont sectionFont(Fonts::MONO_CHAIN);
    sectionFont.setPixelSize(9);
    sectionFont.setLetterSpacing(QFont::AbsoluteSpacing, 3.0);

    QFont keyFont(Fonts::MONO_CHAIN);
    keyFont.setPixelSize(11);

    QFont descFont(Fonts::BODY_CHAIN);
    descFont.setPixelSize(9);

    QFontMetrics titleFm(titleFont);
    QFontMetrics sectionFm(sectionFont);
    QFontMetrics keyFm(keyFont);
    QFontMetrics descFm(descFont);

    // ── Colors ─────────────────────────────────────────────────────────
    const QColor bgColor(8, 6, 8, 238);
    const QColor borderColor(255, 255, 255, 20);
    const QColor titleColor  = Theme::ACCENT;
    const QColor sectionColor(255, 255, 255, 40);
    const QColor chipBg(255, 255, 255, 7);
    const QColor chipBorder(255, 255, 255, 14);
    const QColor keyColor    = Palette::FULMEN;
    const QColor sepColor(255, 255, 255, 20);
    const QColor descColor   = Theme::DIM;
    const QColor dividerColor(255, 255, 255, 13);
    const QColor footerRule(255, 255, 255, 10);

    // ── Constants ──────────────────────────────────────────────────────
    constexpr int PAD_H     = 56;   // outer horizontal padding
    constexpr int PAD_V     = 48;   // outer vertical padding
    constexpr int COL_GAP   = 48;   // gap between columns (incl. divider)
    constexpr int CHIP_PH   = 12;   // chip horizontal padding
    constexpr int CHIP_PV   = 7;    // chip vertical padding
    constexpr int CHIP_IGAP = 9;    // gap inside chip: key - sep - desc
    constexpr int CHIP_GAP  = 6;    // gap between adjacent chips
    constexpr int SEC_GAP   = 22;   // gap between sections
    constexpr int SEC_LABEL_MB = 10; // margin-bottom for section label
    constexpr int TITLE_MB  = 40;   // margin-bottom for title
    constexpr int FOOTER_MT = 28;   // margin-top before footer rule
    constexpr int FOOTER_GAP = 20;  // gap between footer rule and chips
    constexpr int COL_WIDTH = 300;  // per-column content width

    // ── Parse bindings ─────────────────────────────────────────────────
    struct Chip { QString key, desc; };
    struct Section { QString name; QList<Chip> chips; };

    QList<Section> leftSections, rightSections;
    QList<Chip> footerChips;

    enum Zone { Left, Right, Footer };
    Zone zone = Left;
    Section cur;

    auto flushSection = [&]() {
        if (cur.chips.isEmpty() && cur.name.isEmpty()) return;
        switch (zone) {
        case Left:   leftSections.append(cur); break;
        case Right:  rightSections.append(cur); break;
        case Footer: break;  // footer has no sections
        }
        cur = {};
    };

    for (const auto& b : m_bindings) {
        // Column break
        if (b.first == QLatin1String("---") && b.second.isEmpty()) {
            flushSection();
            zone = Right;
            continue;
        }
        // Footer break
        if (b.first == QLatin1String("...") && b.second.isEmpty()) {
            flushSection();
            zone = Footer;
            continue;
        }
        // Section header (empty key, non-empty desc)
        if (b.first.isEmpty() && !b.second.isEmpty()) {
            flushSection();
            cur.name = b.second;
            continue;
        }
        // Unnamed section break (legacy spacer)
        if (b.first.isEmpty() && b.second.isEmpty()) {
            flushSection();
            continue;
        }
        // Regular binding
        if (zone == Footer)
            footerChips.append({b.first, b.second});
        else
            cur.chips.append({b.first, b.second});
    }
    flushSection();

    const bool twoColumn = !rightSections.isEmpty();

    // ── Measure chips ──────────────────────────────────────────────────
    auto measureChip = [&](const Chip& c) -> QSizeF {
        float kw = float(keyFm.horizontalAdvance(c.key));
        float dw = float(descFm.horizontalAdvance(c.desc));
        float w = CHIP_PH + kw + CHIP_IGAP + 1 + CHIP_IGAP + dw + CHIP_PH;
        float h = CHIP_PV + qMax(keyFm.height(), descFm.height()) + CHIP_PV;
        return QSizeF(w, h);
    };

    // ── Flow-layout a section's chips within `colW` pixels ─────────
    // Returns total height consumed. Populates rects in `out`.
    auto flowSection = [&](const Section& sec, float colW,
                           QList<QRectF>& outRects) -> float {
        float y = 0;
        // Section header
        if (!sec.name.isEmpty())
            y += sectionFm.height() + SEC_LABEL_MB;
        // Chips
        float x = 0, rowH = 0;
        for (int i = 0; i < sec.chips.size(); ++i) {
            QSizeF cs = measureChip(sec.chips[i]);
            if (x + cs.width() > colW && x > 0) {
                x = 0;
                y += rowH + CHIP_GAP;
                rowH = 0;
            }
            outRects.append(QRectF(x, y, cs.width(), cs.height()));
            x += cs.width() + CHIP_GAP;
            rowH = qMax(rowH, float(cs.height()));
        }
        return y + rowH;
    };

    // ── Layout columns ─────────────────────────────────────────────────
    struct SectionLayout {
        float yOffset;
        QList<QRectF> chipRects;
    };

    auto layoutColumn = [&](const QList<Section>& secs, float colW)
        -> QPair<QList<SectionLayout>, float> {
        QList<SectionLayout> layouts;
        float y = 0;
        for (int s = 0; s < secs.size(); ++s) {
            if (s > 0) y += SEC_GAP;
            SectionLayout sl;
            sl.yOffset = y;
            float h = flowSection(secs[s], colW, sl.chipRects);
            y += h;
            layouts.append(sl);
        }
        return {layouts, y};
    };

    float colW = COL_WIDTH;
    auto [leftLayouts, leftH]   = layoutColumn(leftSections, colW);
    auto [rightLayouts, rightH] = layoutColumn(rightSections, colW);

    // Footer layout
    QList<QRectF> footerRects;
    float footerW = 0;
    {
        float x = 0;
        for (const auto& fc : footerChips) {
            QSizeF cs = measureChip(fc);
            footerRects.append(QRectF(x, 0, cs.width(), cs.height()));
            x += cs.width() + CHIP_GAP;
        }
        footerW = x > 0 ? x - CHIP_GAP : 0;
    }

    // ── Compute total dimensions ───────────────────────────────────────
    float contentH = qMax(leftH, rightH);
    float contentInnerW = twoColumn ? colW * 2 + COL_GAP : colW;
    float contentW = PAD_H * 2 + contentInnerW;  // natural content width
    float totalH = PAD_V + titleFm.height() + TITLE_MB + contentH;
    if (!footerChips.isEmpty())
        totalH += FOOTER_MT + 1 + FOOTER_GAP +
                  (footerRects.isEmpty() ? 0 : footerRects[0].height());
    totalH += PAD_V;

    // Full bleed: stretch to parent width, center content within.
    float totalW = parentWidget() ? float(parentWidget()->width()) : contentW;
    if (totalW < contentW) totalW = contentW;
    float cx = (totalW - contentInnerW) / 2.0f;  // content origin X

    // ── Paint ──────────────────────────────────────────────────────────
    const qreal dpr = devicePixelRatioF();
    m_buffer = QPixmap(int(std::ceil(totalW * dpr)),
                       int(std::ceil(totalH * dpr)));
    m_buffer.setDevicePixelRatio(dpr);
    m_buffer.fill(Qt::transparent);
    QPainter p(&m_buffer);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    // Background — full bleed, no rounded corners on left/right edges
    p.fillRect(QRectF(0, 0, totalW, totalH), bgColor);
    // Subtle top + bottom rules
    p.setPen(QPen(borderColor, 1));
    p.drawLine(QPointF(0, 0), QPointF(totalW, 0));
    p.drawLine(QPointF(0, totalH - 1), QPointF(totalW, totalH - 1));

    // Title — centered in full width
    float titleY = PAD_V + titleFm.ascent();
    p.setFont(titleFont);
    p.setPen(titleColor);
    QString titleText = ":: KEYBINDINGS ::";
    float titleTextW = float(titleFm.horizontalAdvance(titleText));
    p.drawText(QPointF((totalW - titleTextW) / 2.0, titleY), titleText);

    float bodyTop = PAD_V + titleFm.height() + TITLE_MB;

    // ── Helper: draw a chip ────────────────────────────────────────
    auto drawChip = [&](const Chip& chip, QRectF rect) {
        QPainterPath cp;
        cp.addRoundedRect(rect, 3, 3);
        p.fillPath(cp, chipBg);
        p.setPen(QPen(chipBorder, 1));
        p.drawPath(cp);

        float kw = float(keyFm.horizontalAdvance(chip.key));
        float cy = float(rect.center().y());

        p.setFont(keyFont);
        p.setPen(keyColor);
        float kx = float(rect.left()) + CHIP_PH;
        p.drawText(QPointF(kx, cy + keyFm.ascent() / 2.0 - 1), chip.key);

        float sx = kx + kw + CHIP_IGAP;
        p.setPen(QPen(sepColor, 1));
        p.drawLine(QPointF(sx, cy - 6), QPointF(sx, cy + 6));

        p.setFont(descFont);
        p.setPen(descColor);
        float dx = sx + 1 + CHIP_IGAP;
        p.drawText(QPointF(dx, cy + descFm.ascent() / 2.0 - 1), chip.desc);
    };

    // ── Helper: draw a column ──────────────────────────────────────
    auto drawColumn = [&](const QList<Section>& secs,
                          const QList<SectionLayout>& layouts,
                          float originX) {
        for (int s = 0; s < secs.size(); ++s) {
            float secY = bodyTop + layouts[s].yOffset;
            if (!secs[s].name.isEmpty()) {
                p.setFont(sectionFont);
                p.setPen(sectionColor);
                p.drawText(QPointF(originX + 2, secY + sectionFm.ascent()),
                           secs[s].name);
            }
            for (int c = 0; c < secs[s].chips.size(); ++c) {
                QRectF cr = layouts[s].chipRects[c];
                cr.translate(originX, secY);
                drawChip(secs[s].chips[c], cr);
            }
        }
    };

    // Left column (content centered via cx)
    drawColumn(leftSections, leftLayouts, cx);

    // Right column + divider
    if (twoColumn) {
        float divX = cx + colW + COL_GAP / 2.0f;
        p.setPen(QPen(dividerColor, 1));
        p.drawLine(QPointF(divX, bodyTop), QPointF(divX, bodyTop + contentH));

        drawColumn(rightSections, rightLayouts, cx + colW + COL_GAP);
    }

    // Footer — centered in full width
    if (!footerChips.isEmpty()) {
        float fRuleY = bodyTop + contentH + FOOTER_MT;
        p.setPen(QPen(footerRule, 1));
        p.drawLine(QPointF(cx, fRuleY),
                   QPointF(cx + contentInnerW, fRuleY));

        float fChipsY = fRuleY + 1 + FOOTER_GAP;
        float fOriginX = (totalW - footerW) / 2.0f;
        for (int i = 0; i < footerChips.size(); ++i) {
            QRectF cr = footerRects[i];
            cr.translate(fOriginX, fChipsY);
            drawChip(footerChips[i], cr);
        }
    }

    p.end();
    resize(int(totalW), int(totalH));
}

// ══════════════════════════════════════════════════════════════════════════
// GEOMETRY PERSISTENCE
// ══════════════════════════════════════════════════════════════════════════

namespace ArmisticeGeometry {

static constexpr auto geometryRestored = "_armistice_geometry_restored";
static constexpr auto customGeometrySettings = "_armistice_custom_geometry_settings";

static QString settingsKey(QMainWindow* w) {
    /* Prefer the QObject objectName as the stable identity — it's set
       deliberately by each app and survives title changes. Fall back
       to the title with safe-character substitution for the small
       number of legacy widgets that don't set objectName. Always
       sanitize: Windows registry keys reject `\ / : * ? " < > |`. */
    QString key = w->objectName();
    if (key.isEmpty()) key = w->windowTitle();
    static const QRegularExpression kBadChars(
        QStringLiteral("[\\\\/:*?\"<>|\\s]"));
    key.replace(kBadChars, QStringLiteral("_"));
    if (key.isEmpty()) key = QStringLiteral("Window");
    return key;
}

void save(QMainWindow* window) {
    if (window->property(customGeometrySettings).toBool()
        || qEnvironmentVariable("ARMISTICE_NO_PERSIST_GEOMETRY") == QStringLiteral("1")) return;
    auto settings = Armistice::Runtime::settings(QStringLiteral("Armistice"), settingsKey(window));
    if (settings) settings->setValue("geometry", window->saveGeometry());
}

static bool restoreGeometryOnce(QMainWindow* window, const QByteArray& geometry) {
    const bool restored = !geometry.isEmpty() && window->restoreGeometry(geometry);
    window->setProperty(geometryRestored, restored);
    return restored;
}

bool restore(QMainWindow* window) {
    const QVariant previous = window->property(geometryRestored);
    if (previous.isValid()) return previous.toBool();
    auto settings = Armistice::Runtime::settings(QStringLiteral("Armistice"), settingsKey(window));
    const QByteArray geo = settings ? settings->value("geometry").toByteArray() : QByteArray();
    return restoreGeometryOnce(window, geo);
}

bool restore(QMainWindow* window, const QByteArray& geometry) {
    window->setProperty(customGeometrySettings, true);
    return restoreGeometryOnce(window, geometry);
}

}  // namespace ArmisticeGeometry

// ══════════════════════════════════════════════════════════════════════════
// STANDARD KEY HANDLER
// ══════════════════════════════════════════════════════════════════════════

// ══════════════════════════════════════════════════════════════════════════
// COMPUTING GUARD (RAII) — Spinner overlay
// ══════════════════════════════════════════════════════════════════════════

#include "armistice/armistice_spinner.h"
#include <QVBoxLayout>

ComputingGuard::ComputingGuard(QWidget* parent, const QString& message)
{
    Armistice::startCosmoBusyCursor();

    /* Null-parent bail: the guard is a pure visual overlay; with no
       parent there is nothing to cover, and dereferencing `parent`
       below (for rect() and the overlay parent) would segfault. Leave
       m_overlay/m_spinner/m_label null so the destructor is a no-op
       beyond restoring the busy cursor. */
    if (!parent) return;

    // Create translucent overlay covering the parent
    m_overlay = new QWidget(parent);
    m_overlay->setStyleSheet("background: rgba(5,4,4,0.85);");
    m_overlay->setGeometry(parent->rect());

    auto* layout = new QVBoxLayout(m_overlay);
    layout->setAlignment(Qt::AlignCenter);
    layout->setSpacing(16);

    // Spinner
    auto [c1, c2] = Armistice::identityColors(
        Armistice::resolveIdentityLat("INTERPRES"));
    m_spinner = new Armistice::CosmoGlyphSpinner(48, c1, c2, m_overlay);
    layout->addWidget(m_spinner, 0, Qt::AlignCenter);

    // Label
    m_label = new QLabel(message, m_overlay);
    m_label->setStyleSheet(QString(
        "color: %1; font-family: %2; font-size: 12px; font-weight: bold; "
        "letter-spacing: 2px; background: transparent; border: none;")
        .arg(Armistice::toHex(Armistice::Theme::DIM),
             Armistice::Fonts::MONO_CHAIN));
    m_label->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_label, 0, Qt::AlignCenter);

    m_overlay->show();
    m_overlay->raise();
    m_spinner->start();
    // The normal event loop paints the overlay. Pumping events here allowed
    // the owning window to disappear before its caller finished admission.
}

ComputingGuard::~ComputingGuard()
{
    Armistice::stopCosmoBusyCursor();
    if (m_spinner) m_spinner->stop();
    if (m_overlay) {
        m_overlay->hide();
        if (m_overlay) m_overlay->deleteLater();
    }
}

// ══════════════════════════════════════════════════════════════════════════
// STANDARD KEY HANDLER
// ══════════════════════════════════════════════════════════════════════════

bool handleStandardKeys(QMainWindow* window, QKeyEvent* event,
                        KeybindingOverlay* overlay,
                        int* escCount, qint64* lastEscTime, bool closeOnX)
{
    const int key = event->key();
    const bool question = key == Qt::Key_Question && overlay;
    if (!question && key != Qt::Key_F && key != Qt::Key_F11 &&
        key != Qt::Key_Escape && !(key == Qt::Key_X && closeOnX)) return false;
    const auto mods = event->modifiers();
    if (mods != Qt::NoModifier && !(question && mods == Qt::ShiftModifier)) return false;

    // Editors can ignore a key at their input limit. Never let that
    // propagated keystroke close or maximize their containing window.
    if (question || key == Qt::Key_F || key == Qt::Key_X) {
        for (auto *fw = window->focusWidget(); fw && fw != window; fw = fw->parentWidget()) {
            auto *combo = qobject_cast<QComboBox *>(fw);
            if (qobject_cast<QLineEdit *>(fw) || qobject_cast<QTextEdit *>(fw) ||
                qobject_cast<QPlainTextEdit *>(fw) || qobject_cast<QAbstractSpinBox *>(fw) ||
                (combo && combo->isEditable()) || fw->testAttribute(Qt::WA_InputMethodEnabled))
                return false;
        }
    }
    if (event->isAutoRepeat()) return true;
    if (question) {
        overlay->toggle();
        return true;
    }

    // 'F' or F11 → toggle "fullscreen". For frameless windows (every
    // canonical ARMISTICE app), showFullScreen() hangs on Windows --
    // Qt can't reconcile WS_POPUP + FramelessWindowHint + the native
    // fullscreen path, and the event loop freezes mid-transition. Use
    // maximize for frameless apps instead, which covers the same screen
    // area the user wants while staying inside Qt's happy path.
    if (key == Qt::Key_F || key == Qt::Key_F11) {
        const bool frameless =
            window->windowFlags().testFlag(Qt::FramelessWindowHint);
        if (frameless) {
            if (window->isMaximized()) window->showNormal();
            else                        window->showMaximized();
        } else {
            if (window->isFullScreen()) window->showNormal();
            else                         window->showFullScreen();
        }
        return true;
    }

    if (key == Qt::Key_X && closeOnX) {
        window->close();
        return true;
    }

    // Esc → close help overlay first, then exit fullscreen/maximize,
    // then double-Esc close
    if (key == Qt::Key_Escape) {
        if (overlay && overlay->isVisible()) {
            overlay->toggle();
            return true;
        }
        if (window->isFullScreen()) {
            window->showNormal();
            return true;
        }
        if (window->isMaximized()) {
            window->showNormal();
            return true;
        }
        // Double-Esc close (within 500ms)
        if (escCount && lastEscTime) {
            qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (now - *lastEscTime < 500) {
                *escCount += 1;
            } else {
                *escCount = 1;
            }
            *lastEscTime = now;
            if (*escCount >= 2) {
                *escCount = 0;
                window->close();
                return true;
            }
        }
        return true;
    }

    return false;
}
