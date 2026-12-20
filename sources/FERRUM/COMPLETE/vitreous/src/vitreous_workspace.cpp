#include "vitreous_workspace.h"
#include "vitreous_window.h"
#include "format_registry.h"
#include "armistice/armistice_anim.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_chrome.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_toast.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QTabBar>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#include <windowsx.h>
#endif

namespace {
class DocumentTabBar final : public QTabBar {
protected:
    void paintEvent(QPaintEvent* event) override {
        QTabBar::paintEvent(event);
        QPainter painter(this);
        for (int i = 0; i < count(); ++i) {
            auto* fire = qobject_cast<AlchemicalButton*>(tabButton(i, RightSide));
            if (!fire || fire->isHidden()) continue;
            QColor red = fire->interactionBackground();
            if (!red.alpha()) continue;
            QRect edge = tabRect(i).adjusted(0, 0, 0, -2); // Keep the active underline.
            edge.setLeft(qMax(edge.left(), fire->geometry().center().x() - 51));
            QLinearGradient wash(edge.left(), 0, edge.right(), 0);
            QColor clear = red;
            clear.setAlpha(0);
            wash.setColorAt(0, clear);
            wash.setColorAt(0.70, red);
            red.setAlpha(qMin(255, red.alpha() * 2));
            wash.setColorAt(1, red);
            painter.fillRect(edge, wash);
        }
    }
};

class DocumentTabs final : public QTabWidget {
public:
    explicit DocumentTabs(QWidget* parent) : QTabWidget(parent) {
        setTabBar(new DocumentTabBar);
    }
};
}

VitreousWorkspace::VitreousWorkspace(QWidget* parent)
    : QMainWindow(parent)
{
    setObjectName(QStringLiteral("vitreousWorkspace"));
    setWindowTitle(QStringLiteral("VITREOUS // The Interpreter"));
    setAccessibleName(QStringLiteral("Vitreous document workspace"));
    applyWindowPreset(this, WindowPreset::Canvas);
    armisticeFramelessSetup(this);
    setStatusBar(nullptr);
    setAcceptDrops(true);
    setStyleSheet(Armistice::mainWindowCss());

    m_body = new QWidget(this);
    setCentralWidget(m_body);
    auto* layout = new QVBoxLayout(m_body);
    layout->setContentsMargins(1, 0, 1, 1);
    layout->setSpacing(0);

    m_titleBar = new ArmisticeTitleBar(this, QStringLiteral("VITREOUS"),
                                      QStringLiteral("INTERPRES"));
    m_titleBar->setObjectName(QStringLiteral("vitreousWorkspaceTitleBar"));
    layout->addWidget(m_titleBar);
    connect(m_titleBar, &ArmisticeTitleBar::minimizeClicked, this,
            [this] { ArmisticeAnim::minimize(this); });
    connect(m_titleBar, &ArmisticeTitleBar::maximizeClicked,
            this, &VitreousWorkspace::toggleExpanded);
    connect(m_titleBar, &ArmisticeTitleBar::closeClicked, this,
            [this] { ArmisticeAnim::closeFade(this); });

    m_tabs = new DocumentTabs(m_body);
    m_tabs->setObjectName(QStringLiteral("vitreousDocumentTabs"));
    m_tabs->setAccessibleName(QStringLiteral("Open documents"));
    m_tabs->setDocumentMode(true);
    m_tabs->setMovable(true);
    m_tabs->setTabsClosable(false); // Each tab uses the shared FIRE close control below.
    m_tabs->setElideMode(Qt::ElideMiddle);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->tabBar()->setExpanding(false);
    m_tabs->tabBar()->setDrawBase(false);
    m_tabs->tabBar()->setObjectName(QStringLiteral("vitreousDocumentTabBar"));
    const auto identity = Armistice::identityColors(QStringLiteral("INTERPRES"));
    QFont tabFont(QString::fromLatin1(Armistice::Fonts::MONO));
    tabFont.setPixelSize(12);
    m_tabs->tabBar()->setFont(tabFont);
    m_tabs->setStyleSheet(QStringLiteral(
        "QTabWidget#vitreousDocumentTabs::pane { border: 0; background: %1; }"
        "QTabBar#vitreousDocumentTabBar { background: %2; }"
        "QTabBar#vitreousDocumentTabBar::tab {"
        " background: %2; color: %3; border: 0; border-bottom: 2px solid transparent;"
        " min-width: 72px; max-width: 230px; padding: 0px 10px; margin: 0; }"
        "QTabBar#vitreousDocumentTabBar::tab:selected {"
        " background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 %6,stop:1 %7);"
        " color: %4; border-bottom-color: %5; }"
        "QTabBar#vitreousDocumentTabBar::tab:hover { color: %4; border-bottom-color: %5; }"
        "QToolButton#ScrollLeftButton, QToolButton#ScrollRightButton {"
        " background: %2; color: %4; border: 0; }")
        .arg(Armistice::Theme::BG_VOID.name(), Armistice::Theme::PAPER.name(),
             Armistice::Theme::DIM.name(), Armistice::Palette::ARGENT.name(),
             identity.first.name(),
             Armistice::blend(Armistice::Theme::PAPER, identity.first, 0.10).name(),
             Armistice::blend(Armistice::Theme::PAPER, identity.second, 0.08).name()));
    layout->addWidget(m_tabs, 1);

    m_welcome = new QWidget(m_body);
    m_welcome->setObjectName(QStringLiteral("vitreousWorkspaceWelcome"));
    m_welcome->setStyleSheet(QStringLiteral("color: %1; background: %2;")
        .arg(Armistice::Theme::DIM.name(), Armistice::Theme::BG_VOID.name()));
    auto* welcomeLayout = new QVBoxLayout(m_welcome);
    welcomeLayout->setContentsMargins(0, 0, 0, 0);
    welcomeLayout->setSpacing(0);
    auto* message = new QLabel(QStringLiteral("Drop files here\nCtrl+O to open"), m_welcome);
    message->setObjectName(QStringLiteral("vitreousWorkspaceWelcomeText"));
    message->setAlignment(Qt::AlignCenter);
    message->setFont(tabFont);
    welcomeLayout->addWidget(message, 1);
    auto* rail = new QWidget(m_welcome);
    rail->setObjectName(QStringLiteral("vitreousEmptyRail"));
    rail->setFixedHeight(42);
    rail->setStyleSheet(QStringLiteral(
        "QWidget#vitreousEmptyRail {background:rgba(5,4,4,216); border:0;}"));
    auto* railLayout = new QHBoxLayout(rail);
    railLayout->setContentsMargins(12, 8, 12, 8);
    railLayout->setSpacing(0);
    auto* stroke = new QWidget(rail);
    stroke->setObjectName(QStringLiteral("vitreousEmptyStroke"));
    stroke->setFixedHeight(26);
    stroke->setStyleSheet(QStringLiteral(
        "QWidget#vitreousEmptyStroke {background:transparent; border:0; border-top:1px solid %1;}")
        .arg(Armistice::Palette::ARGENT.name()));
    railLayout->addWidget(stroke, 1);
    railLayout->addSpacing(12);
    auto* openButton = new QPushButton(QStringLiteral("OPEN…"), rail);
    openButton->setObjectName(QStringLiteral("vitreousOpenButton"));
    openButton->setToolTip(QStringLiteral("Open files (Ctrl+O)"));
    openButton->setAccessibleName(QStringLiteral("Open files"));
    openButton->setFixedHeight(26);
    openButton->setStyleSheet(QStringLiteral(
        "QPushButton { font-family:%1; font-size:10px; letter-spacing:1px; color:%2;"
        " background:rgba(5,4,4,216); border:1px solid %2; border-radius:0; padding:0 12px; }"
        "QPushButton:hover, QPushButton:focus { background:rgba(255,255,255,0.03); }")
        .arg(Armistice::Fonts::MONO_CHAIN, Armistice::Palette::ARGENT.name()));
    connect(openButton, &QPushButton::clicked, this,
            [this] { if (!shortcutsBlocked()) openFileDialog(); });
    railLayout->addWidget(openButton);
    welcomeLayout->addWidget(rail);
    layout->addWidget(m_welcome, 1);
    m_tabs->hide();

    connect(m_tabs, &QTabWidget::tabCloseRequested,
            this, &VitreousWorkspace::closeDocument);
    connect(m_tabs, &QTabWidget::currentChanged, this,
            [this](int) { updateActiveDocument(); });

    auto* open = new QShortcut(QKeySequence(QKeySequence::Open), this);
    open->setAutoRepeat(false);
    connect(open, &QShortcut::activated, this,
            [this] { if (!shortcutsBlocked()) openFileDialog(); });
    auto* closeTab = new QShortcut(QKeySequence(QStringLiteral("Ctrl+W")), this);
    closeTab->setAutoRepeat(false);
    connect(closeTab, &QShortcut::activated, this,
            [this] { if (!shortcutsBlocked()) closeDocument(m_tabs->currentIndex()); });
    auto* nextTab = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Tab")), this);
    connect(nextTab, &QShortcut::activated, this, [this] { cycleDocument(1); });
    auto* previousTab = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Tab")), this);
    connect(previousTab, &QShortcut::activated, this, [this] { cycleDocument(-1); });

    ArmisticeGeometry::restore(this);
}

VitreousWorkspace::~VitreousWorkspace()
{
    // A document destructor pumps completion events while draining render workers.
    // Tear it down while the shell members still exist, with re-entry disabled.
    m_shuttingDown = true;
    m_pendingOpenFiles.clear();
    m_tabs->blockSignals(true);
    while (m_tabs->count() > 0) {
        QWidget* document = m_tabs->widget(0);
        m_tabs->removeTab(0);
        document->disconnect(this);
        delete document;
    }
}

QString VitreousWorkspace::pathIdentity(const QString& path)
{
    if (path.isEmpty()) return {};
    const QFileInfo info(path);
    QString identity = info.canonicalFilePath();
    if (identity.isEmpty()) identity = info.absoluteFilePath();
    identity = QDir::cleanPath(identity);
#ifdef Q_OS_WIN
    identity = identity.toCaseFolded();
#endif
    return identity;
}

int VitreousWorkspace::indexOfPath(const QString& path) const
{
    const QString identity = pathIdentity(path);
    if (identity.isEmpty()) return -1;
    for (int i = 0; i < documentCount(); ++i) {
        if (auto* document = documentAt(i)) {
            if (pathIdentity(document->currentFilePath()) == identity) return i;
        }
    }
    return -1;
}

void VitreousWorkspace::openFiles(const QStringList& paths)
{
    if (!acceptWorkspaceRequest()) return;
    // Decoder drains can process events. An IPC open arriving then joins this
    // queue instead of constructing another document inside the first load.
    m_pendingOpenFiles.append(paths);
    if (m_openingFiles) return;
    QScopedValueRollback<bool> opening(m_openingFiles, true);
    while (!m_pendingOpenFiles.isEmpty() && !m_shuttingDown && !m_closingWindow) {
        const QFileInfo info(m_pendingOpenFiles.takeFirst());
        if (!info.isFile()) continue;
        const QString path = info.absoluteFilePath();
        const int existing = indexOfPath(path);
        if (existing >= 0) {
            setCurrentDocument(existing);
            continue;
        }

        auto* document = new VitreousWindow(path, m_tabs, true);
        connect(document, &VitreousWindow::filesOpenRequested,
                this, &VitreousWorkspace::openFiles);
        const QPointer<VitreousWindow> guarded(document);
        connect(document, &VitreousWindow::closeRequested, this, [this, guarded] {
            if (!m_shuttingDown && !m_closingWindow && guarded)
                closeDocument(m_tabs->indexOf(guarded.data()));
        }, Qt::QueuedConnection);
        connect(document, &VitreousWindow::expandRequested,
                this, &VitreousWorkspace::toggleExpanded);
        connect(document, &VitreousWindow::artifactChanged, this,
                [this, guarded](const QString&) {
            if (guarded) updateDocument(guarded.data());
        });
        connect(document, &QWidget::windowTitleChanged, this,
                [this, guarded](const QString&) {
            if (guarded) updateDocument(guarded.data());
        });
        const int index = m_tabs->addTab(document, QString());
        auto* closeButton = new AlchemicalButton(AlchemicalButton::FIRE, m_tabs->tabBar(),
                                                AlchemicalButton::Backdrop::Parent);
        closeButton->setObjectName(QStringLiteral("vitreousTabCloseButton"));
        closeButton->setIdentity(Armistice::identityColors(QStringLiteral("INTERPRES")).first);
        closeButton->setText(QStringLiteral("Close tab"));
        closeButton->setAccessibleDescription(QStringLiteral("Close this file tab, not the other open files"));
        m_tabs->tabBar()->setTabButton(index, QTabBar::RightSide, closeButton);
        connect(closeButton, &QToolButton::clicked, this, [this, guarded] {
            if (!m_shuttingDown && !m_closingWindow && guarded)
                closeDocument(m_tabs->indexOf(guarded.data()));
        }, Qt::QueuedConnection);
        updateDocument(document);
        m_welcome->hide();
        m_tabs->show();
        setCurrentDocument(index);
    }
}

void VitreousWorkspace::openFileDialog()
{
    if (m_shuttingDown || m_closingWindow) return;
    const QString directory = currentDocument()
        ? QFileInfo(currentDocument()->currentFilePath()).absolutePath() : QString();
    openFiles(QFileDialog::getOpenFileNames(this,
        QStringLiteral("VITREOUS // SELECT ARTIFACTS"), directory,
        Formats::allFilters().join(QStringLiteral(";;"))));
}

void VitreousWorkspace::activateWorkspace()
{
    if (!acceptWorkspaceRequest()) return;
    if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
#ifdef Q_OS_WIN
    SetForegroundWindow(reinterpret_cast<HWND>(winId()));
#endif
    focusActiveDocument();
}

int VitreousWorkspace::documentCount() const
{
    return m_tabs ? m_tabs->count() : 0;
}

VitreousWindow* VitreousWorkspace::documentAt(int index) const
{
    return m_tabs && index >= 0 && index < m_tabs->count()
        ? qobject_cast<VitreousWindow*>(m_tabs->widget(index)) : nullptr;
}

VitreousWindow* VitreousWorkspace::currentDocument() const
{
    return m_tabs ? documentAt(m_tabs->currentIndex()) : nullptr;
}

void VitreousWorkspace::setCurrentDocument(int index)
{
    if (m_shuttingDown || m_closingWindow || !documentAt(index)) return;
    m_tabs->setCurrentIndex(index);
    updateActiveDocument();
}

void VitreousWorkspace::closeDocument(int index)
{
    if (m_shuttingDown || m_closingWindow) return;
    VitreousWindow* document = documentAt(index);
    if (!document) return;
    // Remove it from lookup before its worker drain can dispatch another open.
    m_tabs->removeTab(index);
    document->disconnect(this);
    delete document;
    if (documentCount() == 0) close();
    else updateActiveDocument();
}

void VitreousWorkspace::updateDocument(VitreousWindow* document)
{
    if (m_shuttingDown || m_closingWindow || !document) return;
    const int index = m_tabs->indexOf(document);
    if (index < 0) return;
    const QString path = document->currentFilePath();
    QString label = QFileInfo(path).fileName();
    if (label.isEmpty()) label = QStringLiteral("Untitled");
    label.replace(QLatin1Char('&'), QStringLiteral("&&"));
    m_tabs->setTabText(index, label);
    m_tabs->setTabToolTip(index, QDir::toNativeSeparators(path));
    if (auto* closeButton = m_tabs->tabBar()->tabButton(index, QTabBar::RightSide)) {
        const QString description = QStringLiteral("Close tab: %1").arg(QFileInfo(path).fileName());
        closeButton->setAccessibleName(description);
        closeButton->setToolTip(description + QStringLiteral(" (Ctrl+W)"));
    }
    if (currentDocument() == document) {
        setWindowTitle(document->windowTitle());
        m_titleBar->setTitle(document->windowTitle());
    }
}

void VitreousWorkspace::updateActiveDocument()
{
    if (m_shuttingDown || m_closingWindow) return;
    if (auto* document = currentDocument()) {
        updateDocument(document);
        focusActiveDocument();
    } else {
        setWindowTitle(QStringLiteral("VITREOUS // The Interpreter"));
        m_titleBar->setTitle(QStringLiteral("VITREOUS"));
        m_tabs->hide();
        m_welcome->show();
    }
}

void VitreousWorkspace::cycleDocument(int direction)
{
    const int count = documentCount();
    if (count < 2 || m_shuttingDown || m_closingWindow || shortcutsBlocked()) return;
    setCurrentDocument((m_tabs->currentIndex() + direction + count) % count);
}

bool VitreousWorkspace::shortcutsBlocked() const
{
    if (m_shuttingDown || m_closingWindow) return true;
    auto* document = currentDocument();
    auto* help = document
        ? document->findChild<HelpPanel*>(QStringLiteral("vitreousHelpOverlay")) : nullptr;
    return help && help->isVisible();
}

bool VitreousWorkspace::acceptWorkspaceRequest()
{
    if (m_shuttingDown) return false;
    if (m_closingWindow) {
        // A retained (for example stack-owned) workspace can be reopened after
        // close() has completed. Never revive an in-flight close or an object
        // awaiting Qt's delete-on-close destruction.
        if (isVisible() || testAttribute(Qt::WA_DeleteOnClose)) return false;
        m_closingWindow = false;
    }
    return true;
}

void VitreousWorkspace::focusActiveDocument()
{
    auto* document = currentDocument();
    if (!document || QApplication::activeModalWidget()) return;
    auto* help = document->findChild<HelpPanel*>(QStringLiteral("vitreousHelpOverlay"));
    if (help && help->isVisible()) {
        // Switching back to a help-open tab must restore its focus isolation.
        auto* scroll = help->findChild<QWidget*>(QStringLiteral("vitreousHelpScroll"));
        (scroll ? scroll : static_cast<QWidget*>(help))->setFocus(Qt::OtherFocusReason);
    } else {
        document->setFocus(Qt::OtherFocusReason);
    }
}

void VitreousWorkspace::toggleExpanded()
{
    if (m_shuttingDown || m_closingWindow || property("_maximizing").toBool() ||
        property("_unmaximizing").toBool()) return;
    if (isMaximized()) ArmisticeAnim::unmaximize(this);
    else ArmisticeAnim::maximize(this);
}

void VitreousWorkspace::closeEvent(QCloseEvent* event)
{
    m_closingWindow = true;
    m_pendingOpenFiles.clear();
    QMainWindow::closeEvent(event);
}

void VitreousWorkspace::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange && m_body && m_body->layout()) {
        const int margin = isMaximized() || isFullScreen() ? 0 : 1;
        m_body->layout()->setContentsMargins(margin, 0, margin, margin);
    }
}

void VitreousWorkspace::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), Armistice::Theme::BG_VOID);
    if (!isMaximized() && !isFullScreen()) {
        painter.setPen(Armistice::Theme::BORDER);
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

void VitreousWorkspace::dragEnterEvent(QDragEnterEvent* event)
{
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) {
            event->acceptProposedAction();
            return;
        }
    }
}

void VitreousWorkspace::dropEvent(QDropEvent* event)
{
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
            paths.append(url.toLocalFile());
    }
    if (!paths.isEmpty()) {
        openFiles(paths);
        event->acceptProposedAction();
    }
}

#ifdef Q_OS_WIN
bool VitreousWorkspace::nativeEvent(const QByteArray& eventType, void* message,
                                    qintptr* result)
{
    auto* msg = static_cast<MSG*>(message);
    if (msg->message == WM_NCHITTEST) {
        if (isMaximized() || isFullScreen()) {
            *result = HTCLIENT;
            return true;
        }
        POINT point {GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &point);
        RECT client;
        GetClientRect(msg->hwnd, &client);
        const int titleHeight = m_titleBar ? m_titleBar->height() : 35;
        constexpr int border = 6;
        const bool left = point.x < border;
        const bool right = point.x >= client.right - border;
        const bool bottom = point.y >= client.bottom - border;
        if (point.y < titleHeight) *result = HTCLIENT;
        else if (bottom && left) *result = HTBOTTOMLEFT;
        else if (bottom && right) *result = HTBOTTOMRIGHT;
        else if (bottom) *result = HTBOTTOM;
        else if (left && point.y > titleHeight + border) *result = HTLEFT;
        else if (right && point.y > titleHeight + border) *result = HTRIGHT;
        else *result = HTCLIENT;
        return true;
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif
