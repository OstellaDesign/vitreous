#include "help_panel.h"
#include <armistice/armistice_theme.h>
#include <QApplication>
#include <QFrame>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace {
QFont helpFont(int pixels, bool mono = false, QFont::Weight weight = QFont::Normal) {
    QFont font;
    font.setFamilies(mono
        ? QStringList{Armistice::Fonts::MONO, "Consolas"}
        : QStringList{Armistice::Fonts::BODY, "Segoe UI"});
    font.setPixelSize(pixels);
    font.setWeight(weight);
    return font;
}

struct Binding { QString key; QString label; QString detail; };
void section(QWidget* column, const QString& title, const QList<Binding>& bindings,
             bool fullWidth = false) {
    using namespace Armistice;
    auto* stack = qobject_cast<QVBoxLayout*>(column->layout());
    if (stack->count()) stack->addSpacing(18);
    auto* heading = new QLabel(title, column);
    QFont font = helpFont(12, false, QFont::DemiBold);
    font.setLetterSpacing(QFont::AbsoluteSpacing, 2.2);
    heading->setFont(font);
    heading->setStyleSheet(QString("color: %1;").arg(Palette::PRUINA.name()));
    stack->addWidget(heading);
    stack->addSpacing(9);
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    for (int i = 0; i < bindings.size(); ++i) {
        const Binding& binding = bindings.at(i);
        auto* chip = new QFrame(column);
        chip->setObjectName(QStringLiteral("vitreousHelpBinding"));
        chip->setFixedHeight(34);
        chip->setMinimumWidth(0);
        chip->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        chip->setAccessibleName(binding.key + ": " + binding.label);
        chip->setToolTip(binding.detail);
        chip->setStyleSheet(QString(
            "QFrame#vitreousHelpBinding { background: %1; border: 1px solid %2; border-radius: 3px; }")
            .arg(blend(Palette::STYGIAN, Palette::EIGENGRAU, 0.60).name(),
                 blend(Palette::EIGENGRAU, Palette::OBOLUS, 0.40).name()));
        auto* line = new QHBoxLayout(chip);
        line->setContentsMargins(9, 0, 9, 0);
        line->setSpacing(8);
        auto* key = new QLabel(binding.key, chip);
        key->setFont(helpFont(13, true));
        key->setStyleSheet(QString("color: %1; font-family: %2;")
            .arg(blend(Palette::FULMEN, Palette::STASIS, 0.40).name(), Fonts::MONO_CHAIN));
        line->addWidget(key);
        auto* divider = new QFrame(chip);
        divider->setFixedSize(1, 14);
        divider->setStyleSheet(QString("background: %1;").arg(Expansion::NERVUS().name()));
        line->addWidget(divider);
        auto* label = new QLabel(binding.label, chip);
        label->setFont(helpFont(13));
        label->setStyleSheet(QString("color: %1;").arg(Palette::ARGENT.name()));
        line->addWidget(label, 1);
        grid->addWidget(chip, fullWidth ? i : i / 2, fullWidth ? 0 : i % 2,
                        1, fullWidth ? 2 : 1);
    }
    stack->addLayout(grid);
}
}

HelpPanel::HelpPanel(QWidget* parent) : QWidget(parent) {
    using namespace Armistice;
    setObjectName(QStringLiteral("vitreousHelpOverlay"));
    setAccessibleName(QStringLiteral("Keybindings"));
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_NoMousePropagation);
    if (parent) parent->installEventFilter(this);
    m_card = new QFrame(this);
    m_card->setObjectName(QStringLiteral("vitreousHelpCard"));
    m_card->setStyleSheet(QString(
        "QFrame#vitreousHelpCard { background: rgba(8,6,8,247); border: none;"
        "border-top: 1px solid %1; border-bottom: 1px solid %1; border-radius: 0px; }"
        "QLabel { background: transparent; border: none; }"
        "QScrollArea { border: none; background: transparent; }"
        "QScrollBar:vertical { background: transparent; width: 7px; }"
        "QScrollBar::handle:vertical { background: %2; border-radius: 3px; min-height: 24px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }")
        .arg(Expansion::NERVUS().name(), Palette::ACHERON.name()));
    auto* card = new QVBoxLayout(m_card);
    card->setSizeConstraint(QLayout::SetNoConstraint);
    card->setContentsMargins(30, 22, 30, 18);
    card->setSpacing(20);
    auto* header = new QHBoxLayout;
    auto* balance = new QWidget(m_card);
    balance->setFixedWidth(74);
    header->addWidget(balance);
    auto* title = new QLabel(QStringLiteral(":: KEYBINDINGS ::"), m_card);
    auto titleFont = helpFont(15, false, QFont::DemiBold);
    titleFont.setLetterSpacing(QFont::AbsoluteSpacing, 4.0);
    title->setFont(titleFont);
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet(QString("color: %1;").arg(Palette::FULMEN.name()));
    header->addWidget(title, 1);
    m_close = new QPushButton(QStringLiteral("CLOSE"), m_card);
    m_close->setObjectName(QStringLiteral("vitreousHelpClose"));
    m_close->setAccessibleName(QStringLiteral("Close keybindings"));
    m_close->setFont(helpFont(11));
    m_close->setFixedSize(74, 30);
    m_close->setStyleSheet(QString(
        "QPushButton { color: %1; background: transparent; border: 1px solid %2; border-radius: 3px; }"
        "QPushButton:hover, QPushButton:focus { color: %3; border-color: %3; }")
        .arg(Palette::PRUINA.name(), Expansion::FILUM().name(), Palette::FULMEN.name()));
    connect(m_close, &QPushButton::clicked, this, &HelpPanel::dismiss);
    header->addWidget(m_close);
    card->addLayout(header);

    m_scroll = new QScrollArea(m_card);
    m_scroll->setObjectName(QStringLiteral("vitreousHelpScroll"));
    m_scroll->setAccessibleName(QStringLiteral("All keyboard and pointer controls"));
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setFocusPolicy(Qt::StrongFocus);
    m_scroll->setMinimumSize(0, 0);
    m_scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    m_scroll->viewport()->setAutoFillBackground(false);
    auto* content = new QWidget;
    content->setAutoFillBackground(false);
    auto* outer = new QVBoxLayout(content);
    outer->setContentsMargins(0, 0, 4, 0);
    outer->setSpacing(0);
    m_columns = new QGridLayout;
    m_columns->setHorizontalSpacing(36);
    m_columns->setVerticalSpacing(20);
    auto* left = new QWidget(content);
    m_rightColumn = new QWidget(content);
    for (QWidget* column : {left, m_rightColumn}) {
        auto* stack = new QVBoxLayout(column);
        stack->setContentsMargins(0, 0, 0, 0);
        stack->setSpacing(0);
        stack->setAlignment(Qt::AlignTop);
    }
    m_columns->addWidget(left, 0, 0);
    m_columns->addWidget(m_rightColumn, 0, 1);
    outer->addLayout(m_columns);
    outer->addStretch();
    m_scroll->setWidget(content);
    // QScrollArea::setWidget enables auto-fill; keep the tablet's backing visible.
    content->setAutoFillBackground(false);
    m_scroll->viewport()->setAutoFillBackground(false);
    card->addWidget(m_scroll, 1);

    const bool tabbed = parent && parent->property("vitreousEmbedded").toBool();
    if (tabbed) {
        section(left, "TABS", {
            {"Ctrl O / F5", "OPEN FILES", "Select one or more files to open in tabs."},
            {"Ctrl Tab", "NEXT TAB", "Switch to the next open file without resetting its view."},
            {"Ctrl Shift Tab", "PREVIOUS TAB", "Switch to the previous open file."},
            {"Ctrl W", "CLOSE TAB", "Close this tab, or click its fire symbol. The last tab closes the window."},
            {"Drag tab", "REORDER", "Drag a tab along the strip to change its position."},
            {"Explorer", "OPEN HERE", "Double-click a file in Explorer to add it here. A file already open selects its existing tab."}
        }, true);
    }
    section(left, "NAVIGATE", {
        {"\u2190 / \u2192", "PREV / NEXT", "Previous or next file; PDF arrows turn pages first."},
        {"Shift \u2190/\u2192", "FILES", "Always change files, including while reading a PDF."},
        {"Ctrl \u2190/\u2192", "FOLDERS", "Previous or next sibling folder."},
        {"Ctrl \u2191/\u2193", "DIR LEVEL", "Parent folder or first child folder."},
        {"Tab", "FILMSTRIP", "Show or hide the file filmstrip."},
        {"F5", "OPEN FILE", tabbed ? "Open more files in tabs." : "Open another file."}});
    section(left, "VIEWPORT", {
        {"+ / -", "ZOOM", "Zoom image, text preview, or page. Ctrl wheel also zooms."},
        {"Home / End", "FIRST / LAST", "Jump to the first or last page or file."},
        {"Ctrl G", "GO TO PAGE", "Jump to a page by number."},
        {"Wheel", "SCROLL / ZOOM", "Scroll a page; zoom a 3D model."},
        {"Space drag", "PAN 2D", "Pan the image or rendered page."},
        {"[ / ]", "ROTATE", "Rotate still images left or right."},
        {"R / 0", "RESET VIEW", "Reset zoom and rotation without changing pages."},
        {"F / F11", "EXPAND", "Maximize or restore the viewer."}});
    section(left, "INSPECT", {
        {"I", "SHOW / HIDE HUD", "Show or hide the floating filename and status overlay; the bottom bar stays available."},
        {"E", "METADATA", "Show image metadata and file information."},
        {"H", "HISTOGRAM", "Show the image histogram."},
        {"Alt hover", "PIXEL COLOR", "Inspect the image color under the pointer."},
        {"V", "A/B COMPARE", "Press V on A, choose B, then V again; V or Escape exits."}});
    section(m_rightColumn, "DOCUMENT / PDF", {
        {"Ctrl F", "FIND", "Find text in the PDF."},
        {"F3", "NEXT HIT", "Next PDF search result."},
        {"Shift F3", "PREV HIT", "Previous PDF search result."},
        {"O", "OUTLINE", "Show the PDF document outline."},
        {"C", "CONTINUOUS", "Toggle continuous or single-page PDF viewing."},
        {"Drag", "SELECT TEXT", "Select text in single-page PDF mode; double-click selects a word."}});
    section(m_rightColumn, "META", {
        {"1\u20135", "RATE", "Rate the current file."},
        {"Ctrl 0", "CLEAR RATING", "Remove the current rating. Writes require folder permission."},
        {"L", "TEXT THEME", "Light or dark background for text previews."},
        {"W / G", "WIRE / GRID", "Toggle 3D wireframe or reference grid."},
        {"Left drag", "3D ORBIT", "Orbit the 3D model."},
        {"Right drag", "3D PAN", "Pan the 3D model with right or middle drag."}});
    section(m_rightColumn, "OUTPUT", {
        {"Ctrl C", "COPY", "Copy PDF text selection when present; otherwise copy the current rendered content."},
        {"Ctrl P", "PRINT", "Print the current content."},
        {"Ctrl W", tabbed ? "CLOSE TAB" : "CLOSE VIEWER", tabbed
            ? "Close this tab after dismissing help; the last tab closes the window."
            : "Close the viewer when help is dismissed."},
        {"?", "HELP", "Show or dismiss this help overlay."}});

    auto* footer = new QWidget(m_card);
    auto* footerLayout = new QVBoxLayout(footer);
    footerLayout->setContentsMargins(0, 12, 0, 0);
    footerLayout->setSpacing(8);
    footer->setStyleSheet(QString("QWidget { border-top: 1px solid %1; }").arg(Expansion::FILUM().name()));
    m_context = new QLabel(footer);
    m_context->setFont(helpFont(12));
    m_context->setAlignment(Qt::AlignCenter);
    m_context->setStyleSheet(QString("color: %1; border: none;").arg(Palette::PRUINA.name()));
    m_context->setWordWrap(true);
    footerLayout->addWidget(m_context);
    auto* dismissHint = new QLabel(QStringLiteral("? / ESC   CLOSE HELP     \u00b7     CLICK OUTSIDE TO DISMISS"), footer);
    dismissHint->setFont(helpFont(11, true));
    dismissHint->setAlignment(Qt::AlignCenter);
    dismissHint->setStyleSheet(QString("color: %1; border: none;").arg(Palette::STASIS.name()));
    footerLayout->addWidget(dismissHint);
    card->addWidget(footer);
    for (QWidget* child : findChildren<QWidget*>()) child->installEventFilter(this);
    setContext(Context::Other);
    hide();
}

void HelpPanel::setContext(Context context) {
    const char* hint = context == Context::Image
        ? "COMPARE  /  V on A, choose B, then V again. V or Esc exits."
        : context == Context::Document
        ? "PDF  /  Arrows turn pages. Text selection uses single-page mode."
        : context == Context::Model
        ? "3D  /  Left drag orbits. Right or middle drag pans. Wheel zooms."
        : context == Context::Text
        ? "TEXT  /  L changes the theme. Copy captures the rendered page."
        : "BROWSE  /  Controls apply to the corresponding image, PDF, text, or model view.";
    m_context->setText(QString::fromLatin1(hint));
}
void HelpPanel::showHelp() {
    if (isVisible()) return;
    m_previousFocus = QApplication::focusWidget();
    m_scroll->verticalScrollBar()->setValue(0);
    alignToParent();
    show();
    raise();
    m_scroll->setFocus(Qt::OtherFocusReason);
}
void HelpPanel::dismiss() {
    if (!isVisible()) return;
    hide();
    if (m_previousFocus && m_previousFocus->isVisible() && m_previousFocus->isEnabled())
        m_previousFocus->setFocus(Qt::OtherFocusReason);
    else if (parentWidget()) parentWidget()->setFocus(Qt::OtherFocusReason);
    m_previousFocus.clear();
    emit dismissed();
}
void HelpPanel::alignToParent() {
    if (parentWidget()) {
        const int inset = parentWidget()->property("vitreousEmbedded").toBool() ? 0 : 34;
        setGeometry(0, inset, parentWidget()->width(), qMax(0, parentWidget()->height() - inset));
    }
    layoutCard();
}
void HelpPanel::layoutCard() {
    if (!m_card) return;
    const int cardWidth = qMax(1, width());
    const int cardHeight = qMin(580, qMax(1, height() - 48));
    m_card->setGeometry(0, (height() - cardHeight) / 2, cardWidth, cardHeight);
    // The backing spans the window; keep the control reference centered at its readable width.
    const int contentWidth = qMin(900, qMax(1, cardWidth - 60));
    const int inset = (cardWidth - contentWidth) / 2;
    m_card->layout()->setContentsMargins(inset, 22, inset, 18);
    const bool twoColumns = contentWidth >= 810;
    m_columns->removeWidget(m_rightColumn);
    m_columns->addWidget(m_rightColumn, twoColumns ? 0 : 1, twoColumns ? 1 : 0);
    m_columns->setColumnStretch(0, 1);
    m_columns->setColumnStretch(1, twoColumns ? 1 : 0);
}
bool HelpPanel::handleHelpKey(QKeyEvent* event) {
    const int key = event->key();
    if (key == Qt::Key_Escape || key == Qt::Key_Question ||
        (key == Qt::Key_Slash && (event->modifiers() & Qt::ShiftModifier))) {
        if (key == Qt::Key_Escape || !event->isAutoRepeat()) dismiss();
        event->accept();
        return true;
    }
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
        QWidget* focus = QApplication::focusWidget();
        QWidget* next = focus == m_scroll || m_scroll->isAncestorOf(focus)
            ? static_cast<QWidget*>(m_close) : static_cast<QWidget*>(m_scroll);
        next->setFocus(Qt::TabFocusReason);
        event->accept();
        return true;
    }
    return false;
}
bool HelpPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        alignToParent();
    auto* widget = qobject_cast<QWidget*>(watched);
    if (isVisible() && widget && isAncestorOf(widget)) {
        if (event->type() == QEvent::KeyPress && handleHelpKey(static_cast<QKeyEvent*>(event))) return true;
        if (event->type() == QEvent::ShortcutOverride) { event->accept(); return true; }
    }
    return QWidget::eventFilter(watched, event);
}
void HelpPanel::paintEvent(QPaintEvent*) { QPainter(this).fillRect(rect(), QColor(0, 0, 0, 125)); }
void HelpPanel::resizeEvent(QResizeEvent* event) { QWidget::resizeEvent(event); layoutCard(); }
void HelpPanel::mousePressEvent(QMouseEvent* event) {
    if (!m_card->geometry().contains(event->pos())) dismiss();
    event->accept();
}
void HelpPanel::wheelEvent(QWheelEvent* event) { event->accept(); }
void HelpPanel::keyPressEvent(QKeyEvent* event) { handleHelpKey(event); event->accept(); }
void HelpPanel::keyReleaseEvent(QKeyEvent* event) { event->accept(); }
