/*
 * VITREOUS WINDOW -- Implementation
 * Carbon copy of vitreous.py VitreousWindow (1678 lines -> C++ Qt6)
 *
 * AUTHOR: Star Seeker
 * IDENTITY: Interpres
 */

#include "armistice/armistice_dialog.h"
#include "armistice/armistice_runtime.h"
#include <QFutureWatcher>
#include <QPromise>
#include <QThreadPool>
#include <QSettings>
#include <QInputDialog>
#include "vitreous_window.h"
#include "armistice/armistice_theme.h"
#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_accessibility.h"
#include "armistice/armistice_anim.h"
#include "armistice/armistice_async.h"
#include "armistice/armistice_logging.h"
#include "armistice/armistice_toast.h"   // ArmisticeGeometry::restore
#include "chameleon.h"
#include "format_registry.h"
#include "external_link_policy.h"
#include "syntax_highlighter.h"
#include "text_preview.h"
#include "stb_loader.h"
#include "raw_renderer_bridge.h"
#include "avif_renderer_bridge.h"
#include <QKeyEvent>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QUrl>
#include <QTimer>
#include <QImageReader>
#include <QSvgRenderer>
#include <QPainter>
#include <QFontMetrics>
#include <QPrinter>
#include "print_output.h"
#include <QPrintDialog>
#include <QAbstractPrintDialog>
#include <QDateTime>
#include <QPolygonF>
#include <cmath>
#include <memory>
#include <QLineEdit>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QGraphicsRectItem>
#include <QGraphicsPixmapItem>
#include <QPushButton>
#include <QDesktopServices>
#include <QScrollBar>
#include <QFile>
#include <QDir>
#include <QTextStream>
// PDF rendering via MuPDF (works in both static and dynamic builds)
#include <QScreen>
#include <QPropertyAnimation>
#include <QEasingCurve>
#include <QWindowStateChangeEvent>
#include <QStyle>
#include <QElapsedTimer>
#include <QPointer>
#include <QMenu>
#include <QToolButton>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

VitreousWindow::VitreousWindow(const QString& filepath, QWidget* parent, bool embedded)
    : QMainWindow(parent), m_embedded(embedded)
{
    LOG_INFO("VitreousWindow constructor: filepath='%s'",
             qUtf8Printable(filepath));
    setWindowTitle("VITREOUS // The Interpreter");
    // Canvas, not Hub -- vitreous auto-resizes to content via
    // fitToImageSize(); the Hub preset's maximized state would silently
    // swallow those resize() calls.
    if (!m_embedded) applyWindowPreset(this, WindowPreset::Canvas);
    else setWindowFlags(Qt::Widget);
    setProperty("vitreousEmbedded", m_embedded);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);

    // max_dim: 2x largest screen dimension (matches Python line 689)
    QScreen* screen = QApplication::primaryScreen();
    if (screen)
        m_maxDim = qMax(screen->size().width(), screen->size().height()) * 2;

    // Canonical frameless chrome
    if (!m_embedded) armisticeFramelessSetup(this);
    setStatusBar(nullptr);
    setStyleSheet(Armistice::mainWindowCss());

    // Central container
    m_centralContainer = new QWidget(this);
    setCentralWidget(m_centralContainer);
    auto* mainLayout = new QVBoxLayout(m_centralContainer);
    mainLayout->setContentsMargins(m_embedded ? 0 : 1, 0,
                                   m_embedded ? 0 : 1, m_embedded ? 0 : 1);
    mainLayout->setSpacing(0);

    // Title bar
    m_titleBar = new ArmisticeTitleBar(this, "VITREOUS", "INTERPRES");
    m_titleBar->setObjectName(QStringLiteral("vitreousTitleBar"));
    mainLayout->addWidget(m_titleBar);
    m_titleBar->setVisible(!m_embedded);

    connect(m_titleBar, &ArmisticeTitleBar::minimizeClicked, this, [this]() {
        ArmisticeAnim::minimize(this);
    });
    connect(m_titleBar, &ArmisticeTitleBar::maximizeClicked, this, &VitreousWindow::toggleExpanded);
    connect(m_titleBar, &ArmisticeTitleBar::closeClicked, this, [this]() {
        ArmisticeAnim::closeFade(this);   // fade-to-void, mirror of minimize
    });

    // View stack: single canvas (default) or compare view
    m_viewStack = new QStackedWidget(this);
    m_viewStack->setObjectName(QStringLiteral("vitreousViewStack"));
    m_canvas = new ImageCanvas(this);
    m_canvas->setObjectName(QStringLiteral("vitreousImageCanvas"));
    m_canvas->setMinimumSize(400, 300);
    m_compareView = new CompareView(this);
    m_viewStack->addWidget(m_canvas);       // index 0 = single view
    m_viewStack->addWidget(m_compareView);  // index 1 = compare view
    // Adding even a hidden QOpenGLWidget opts the whole window into GL
    // composition. Create the model view only after a real 3D open and a
    // successful graphics preflight, so raster/document use remains portable.
    m_viewStack->setCurrentIndex(0);
    mainLayout->addWidget(m_viewStack, 1);

    // PDF re-raster wiring: the canvas emits zoomChanged on every wheel
    // event; we debounce by 150ms so rapid scrolling coalesces into one
    // re-render at the final zoom.
    m_pdfRerasterTimer = new QTimer(this);
    m_pdfRerasterTimer->setSingleShot(true);
    m_pdfRerasterTimer->setInterval(150);
    connect(m_canvas, &ImageCanvas::zoomChanged,
            this, &VitreousWindow::onCanvasZoomChanged);
    connect(m_pdfRerasterTimer, &QTimer::timeout,
            this, &VitreousWindow::onPdfRerasterDebounced);

    // PDF link click / selection clear: scene left-click (non-drag)
    connect(m_canvas, &ImageCanvas::sceneLeftClicked, this,
            [this](const QPointF& pt) {
        if (!maybeFollowLinkClick(pt))
            clearTextSelection();
    });

    // Text selection: drag and word-select
    connect(m_canvas, &ImageCanvas::textSelectionDrag, this,
            &VitreousWindow::onTextSelectionDrag);
    connect(m_canvas, &ImageCanvas::textSelectionWord, this,
            &VitreousWindow::onTextSelectionWord);

    // Idle-time neighbor prerender: 250ms after any zoom/render settles,
    // kick off a background render of the next/previous page at the
    // current zoom so page turns at high magnification are instant.
    m_prerenderIdleTimer = new QTimer(this);
    m_prerenderIdleTimer->setSingleShot(true);
    m_prerenderIdleTimer->setInterval(250);
    connect(m_prerenderIdleTimer, &QTimer::timeout,
            this, &VitreousWindow::prerenderNeighbor);

    // Continuous-scroll visibility debounce: fires 100ms after the last
    // scroll/zoom event in continuous mode, triggers lazy-rendering of
    // whatever pages are currently in the viewport.
    m_continuousVisTimer = new QTimer(this);
    m_continuousVisTimer->setSingleShot(true);
    m_continuousVisTimer->setInterval(100);
    connect(m_continuousVisTimer, &QTimer::timeout,
            this, &VitreousWindow::updateVisiblePageRenders);

    // Hook the canvas's vertical scrollbar so the continuous-mode
    // visibility timer kicks on each scroll.
    connect(m_canvas->verticalScrollBar(), &QScrollBar::valueChanged,
            this, [this](int) {
        if (m_continuousMode && m_continuousVisTimer)
            m_continuousVisTimer->start();
    });

    // Original Chameleon HUD; additions must preserve its established styling.
    m_hud = new QLabel(this);
    m_hud->setObjectName(QStringLiteral("vitreousHud"));
    m_hud->setStyleSheet(Armistice::hudCss(Armistice::Palette::ARGENT));
    m_hud->setTextFormat(Qt::PlainText);
    m_hud->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_hud->hide();
    m_hud->raise();

    // Orthus GIF player
    m_orthus = new OrthusPlayer(this);
    connect(m_orthus, &OrthusPlayer::frameReady, this,
            &VitreousWindow::commitOrthusFrame);
    connect(m_orthus, &OrthusPlayer::statusChanged, this,
            [this](int loaded, int total, bool complete, quint64 generation) {
        if (generation != m_artifactGeneration || !m_isGif) return;
        QFileInfo fi(m_playlist.current());
        QString status = complete ? "READY" : "BUFFERING";
        m_hud->setText(QString(">> %1 | FILE %2/%3 | [RAM: %4 FRAMES (%5)]")
            .arg(fi.fileName())
            .arg(m_playlist.index() + 1).arg(m_playlist.count())
            .arg(loaded).arg(status));
        m_hud->adjustSize();
        m_hud->setToolTip(m_hud->text());
    });

    // Filmstrip (toggle with Tab key)
    m_filmstrip = new Filmstrip(this);
    mainLayout->addWidget(m_filmstrip);
    connect(m_filmstrip, &Filmstrip::fileSelected, this, [this](int index) {
        // Jump to the selected file
        while (m_playlist.index() < index) { if (!m_playlist.next()) break; }
        while (m_playlist.index() > index) { if (!m_playlist.prev()) break; }
        loadCurrent();
        m_filmstrip->setCurrentIndex(m_playlist.index());
    });

    // Double-click: routed exclusively through onTextSelectionWord
    // (which handles both image-expand and PDF word-select). The
    // ImageCanvas::doubleClicked signal was a duplicate dispatch path
    // that caused toggleExpanded to fire twice per gesture, producing
    // overlapping maximize/unmaximize animations and occasional crashes
    // in the subsequent recoverViewport->fitView race. Retired 2026-04-16.

    // Toast notification (animated fade overlay)
    m_toast = new Toast(this);

    // Help is an interactive, bounded surface with its own focus and dismissal.
    m_hotkeyOverlay = new HelpPanel(this);
    // Original 26px Chameleon key-hint bar, with the new actions alongside it.
    m_legend = new QLabel(this);
    m_legend->setObjectName(QStringLiteral("vitreousLegend"));
    m_legend->setStyleSheet(Armistice::legendCss(Armistice::Palette::ARGENT));
    m_legend->setFixedHeight(26);
    m_legend->setAlignment(Qt::AlignCenter);
    m_legend->setMinimumWidth(0);
    m_legend->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_legend->hide();
    buildBottomBar();
    mainLayout->addWidget(m_bottomBar);
    connect(m_hotkeyOverlay, &HelpPanel::dismissed, this, [this] {
        m_legend->show();
        m_bottomBar->show();
    });
    connect(this, &VitreousWindow::artifactChanged, this,
            [this](const QString&) { refreshReaderActions(); });
    QTimer::singleShot(0, this, &VitreousWindow::refreshReaderActions);

    // Load file if provided (dialog handled by caller after show())
    if (!qApp->property("vitreousTestMode").toBool()) {
        if (auto prefs = Armistice::Runtime::settings("Armistice", "Vitreous")) {
            m_hudVisible = prefs->value("viewer/hud", true).toBool();
            m_lightMode = prefs->value("viewer/light", false).toBool();
            m_preferContinuous = prefs->value("viewer/continuous", false).toBool();
            if (prefs->value("viewer/filmstrip", false).toBool()) m_filmstrip->toggle();
        }
    }
    bool fileProvided = false;
    if (!filepath.isEmpty() && QFileInfo::exists(filepath)) {
        m_playlist.expand(filepath);
        m_pendingLoad = m_embedded;
        if (!m_pendingLoad) loadCurrent();
        else setProperty("vitreousArtifactState", "pending");
        fileProvided = true;
    }

    /* Restore persisted geometry only when no file was provided. Direct
       file open (Explorer "Open With", drag-drop on the icon, command-
       line argv) means the user wants the window snapped to the image,
       not whatever size they left it at last session. snapToImage()
       already ran inside loadCurrent() — restoring here would clobber
       it with stale dimensions and the image would render centered with
       a top-heavy gap. */
    if (!fileProvided && !m_embedded) {
        ArmisticeGeometry::restore(this);
    }

    /* VITREOUS owns the unmodified arrow keys at window scope.  Once the
       shared title-bar controls became keyboard-accessible, Qt otherwise
       chose the first glyph as the initial focus target and arrow presses
       walked the chrome instead of the playlist.  Keep launch/open focus on
       the viewer itself; the glyphs remain reachable through normal Tab
       traversal. */
    setFocus(Qt::OtherFocusReason);
}

void VitreousWindow::buildBottomBar()
{
    m_bottomBar = new QWidget(this);
    m_bottomBar->setObjectName(QStringLiteral("vitreousBottomBar"));
    m_bottomBar->setFixedHeight(42);
    auto* row = new QHBoxLayout(m_bottomBar);
    row->setContentsMargins(12, 8, 12, 8);
    row->setSpacing(0);
    m_legendBalance = new QWidget(m_bottomBar);
    m_legendBalance->setObjectName(QStringLiteral("vitreousLegendBalance"));
    m_legendBalance->setFixedHeight(26);
    row->addWidget(m_legendBalance);
    row->addWidget(m_legend, 1);
    m_legend->show();
    m_readerActions = new QWidget(m_bottomBar);
    m_readerActions->setObjectName(QStringLiteral("vitreousReaderActions"));
    m_readerActions->setFixedHeight(26);
    auto* actions = new QHBoxLayout(m_readerActions);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(0);
    row->addWidget(m_readerActions);
    auto add = [&](const QString& text, const QString& hint, auto callback) {
        auto* button = new QPushButton(text, m_readerActions);
        button->setFixedHeight(26);
        button->setToolTip(hint);
        button->setAccessibleName(hint);
        connect(button, &QPushButton::clicked, this, callback);
        actions->addWidget(button);
        return button;
    };
    add(QStringLiteral("‹"), QStringLiteral("Previous page or file (Left)"),
        [this] { invokeViewerKey(Qt::Key_Left); });
    add(QStringLiteral("›"), QStringLiteral("Next page or file (Right)"),
        [this] { invokeViewerKey(Qt::Key_Right); });
    m_fitButton = add(QStringLiteral("FIT"), QStringLiteral("Fit the current image or page"), [this] {
        if (m_hotkeyOverlay->isVisible()) return;
        if (m_is3d && m_modelCanvas) m_modelCanvas->resetCamera();
        else fitView();
    });
    m_infoButton = add(QStringLiteral("INFO"), QStringLiteral("Artifact information (E)"),
        [this] { invokeViewerKey(Qt::Key_E); });
    m_compareButton = add(QStringLiteral("COMPARE"), QStringLiteral("Compare two images (V)"),
        [this] { invokeViewerKey(Qt::Key_V); });
    m_compareButton->setCheckable(true);
    m_filmstripButton = add(QStringLiteral("FILMSTRIP"), QStringLiteral("Show thumbnails (Tab)"),
        [this] { invokeViewerKey(Qt::Key_Tab); });
    m_filmstripButton->setCheckable(true);
    m_findButton = add(QStringLiteral("FIND"), QStringLiteral("Find text in this PDF (Ctrl+F)"),
        [this] { invokeViewerKey(Qt::Key_F, Qt::ControlModifier); });
    m_outlineButton = add(QStringLiteral("OUTLINE"), QStringLiteral("PDF outline (O)"),
        [this] { invokeViewerKey(Qt::Key_O); });
    actions->addSpacing(12);
    auto* open = add(QStringLiteral("OPEN…"), QStringLiteral("Open files (Ctrl+O or F5)"),
        [this] { invokeViewerKey(Qt::Key_F5); });
    open->setObjectName(QStringLiteral("vitreousOpenButton"));
    styleBottomBar(Armistice::Palette::ARGENT);

    m_canvas->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_canvas, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        showArtifactMenu(m_canvas->viewport()->mapToGlobal(position));
    });
    m_compareView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_compareView, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        showArtifactMenu(m_compareView->mapToGlobal(position));
    });
    m_bottomBar->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_bottomBar, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        showArtifactMenu(m_bottomBar->mapToGlobal(position));
    });
}

void VitreousWindow::styleBottomBar(const QColor& accent)
{
    if (!m_bottomBar) return;
    // Preserve the original shared HUD and legend styles verbatim.
    m_bottomBar->setProperty("chameleonAccent", accent.name());
    m_bottomBar->setStyleSheet(QStringLiteral(
        "QWidget#vitreousBottomBar {background:rgba(5,4,4,216); border:0;}"));
    m_hud->setStyleSheet(Armistice::hudCss(accent));
    m_legend->setStyleSheet(Armistice::legendCss(accent));
    m_legendBalance->setStyleSheet(QStringLiteral(
        "QWidget#vitreousLegendBalance {background:transparent; border:0; border-top:1px solid %1;}")
        .arg(accent.name()));
    const QString wash = QStringLiteral("rgba(%1,%2,%3,0.06)")
        .arg(accent.red()).arg(accent.green()).arg(accent.blue());
    const QString controls = QStringLiteral(
        "QPushButton {font-family:%1; font-size:10px; letter-spacing:1px; color:%2;"
        " background:rgba(5,4,4,216); border:0; border-top:1px solid %3; border-radius:0; padding:0 7px;}"
        "QPushButton:hover, QPushButton:focus {color:%3; background:%4;}"
        "QPushButton:checked {color:%3; background:%4;}"
        "QPushButton:disabled {color:%5;}")
        .arg(Armistice::Fonts::MONO_CHAIN).arg(Armistice::Theme::DIM.name()).arg(accent.name()).arg(wash)
        .arg(Armistice::Theme::BORDER.name());
    const QString open = QStringLiteral(
        "QPushButton {font-family:%1; font-size:10px; letter-spacing:1px; color:%2;"
        " background:rgba(5,4,4,216); border:1px solid %2; border-radius:0; padding:0 12px;}"
        "QPushButton:hover, QPushButton:focus {background:%3;}")
        .arg(Armistice::Fonts::MONO_CHAIN, accent.name(), wash);
    for (auto* button : m_bottomBar->findChildren<QPushButton*>()) {
        button->setStyleSheet(button->objectName() == QStringLiteral("vitreousOpenButton")
                                 ? open : controls);
    }
}

void VitreousWindow::invokeViewerKey(int key, Qt::KeyboardModifiers modifiers)
{
    if (m_hotkeyOverlay->isVisible()) return;
    QPointer<VitreousWindow> guard(this);
    QKeyEvent event(QEvent::KeyPress, key, modifiers);
    keyPressEvent(&event);
    if (!guard) return;
    refreshReaderActions();
    // A command such as Find or Outline may deliberately focus its own input.
    // Only return focus from a rail button that still owns it after dispatch.
    QWidget* focused = QApplication::focusWidget();
    if (!m_hotkeyOverlay->isVisible() && focused && m_bottomBar->isAncestorOf(focused))
        setFocus(Qt::OtherFocusReason);
}

void VitreousWindow::refreshReaderActions()
{
    if (!m_bottomBar) return;
    const bool pdf = m_isDoc && m_pdf.isOpen();
    const bool image = !m_isDoc && !m_is3d;
    m_infoButton->setVisible(image);
    m_compareButton->setVisible(image && !m_isGif);
    const bool comparing = m_viewStack->currentWidget() == m_compareView;
    m_compareButton->setChecked(m_compareMode || comparing);
    m_compareButton->setToolTip(comparing ? QStringLiteral("Return to one image (V or Escape)")
        : m_compareMode ? QStringLiteral("Navigate to another image, then compare (V)")
                       : QStringLiteral("Select the first image for comparison (V)"));
    m_filmstripButton->setVisible(image);
    m_filmstripButton->setChecked(m_filmstrip->isActive());
    m_findButton->setVisible(pdf);
    m_outlineButton->setVisible(pdf);
    m_fitButton->setText(m_is3d ? QStringLiteral("RESET VIEW") : QStringLiteral("FIT"));
    m_fitButton->setToolTip(m_is3d ? QStringLiteral("Reset model camera")
                                        : QStringLiteral("Fit the current image or page"));
    m_fitButton->setEnabled(m_viewStack->currentWidget() != m_compareView);
    // Mirror the action group's width on the left so the hints stay centered
    // against the complete window as image/PDF/model controls change.
    m_legendBalance->setFixedWidth(m_readerActions->sizeHint().width());
}

QString VitreousWindow::contextMenuCss() const
{
    using namespace Armistice;
    QColor accent(m_bottomBar->property("chameleonAccent").toString());
    if (!accent.isValid()) accent = Palette::ARGENT;
    return QStringLiteral(
        "QMenu {background:%1; color:%2; border:1px solid %3; border-left:3px solid %3;"
        " border-radius:0; padding:6px; font-family:%4; font-size:11px;}"
        "QMenu::item {padding:7px 20px 7px 12px; margin:1px 0; border:1px solid transparent;}"
        "QMenu::item:selected {background:%3; color:%1;}"
        "QMenu::item:disabled {color:%5;}"
        "QMenu::separator {height:1px; background:%6; margin:5px 8px;}"
        "QMenu::indicator {width:10px; height:10px; border:1px solid %5; background:transparent;}"
        "QMenu::indicator:checked {background:%3; border-color:%3;}"
        "QMenu::indicator:checked:selected {background:%1; border-color:%1;}"
        "QMenu::indicator:unchecked:selected {border-color:%1;}")
        .arg(Palette::STYGIAN.name(), Palette::PRUINA.name(), accent.name(), Fonts::MONO_CHAIN,
             Palette::CINIS.name(), blend(Palette::STYGIAN, accent, 0.25).name());
}

void VitreousWindow::showArtifactMenu(const QPoint& globalPosition)
{
    if (m_hotkeyOverlay->isVisible()) return;
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("vitreousContextMenu"));
    menu->setStyleSheet(contextMenuCss());
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    auto command = [&](const QString& text, int key,
                       Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        return menu->addAction(text, this, [this, key, modifiers] { invokeViewerKey(key, modifiers); });
    };
    command(QStringLiteral("Open files…"), Qt::Key_F5);
    command(QStringLiteral("Copy"), Qt::Key_C, Qt::ControlModifier);
    auto* hud = command(QStringLiteral("Show HUD (I)"), Qt::Key_I);
    hud->setCheckable(true);
    hud->setChecked(m_hudVisible);
    menu->addSeparator();
    if (m_isDoc && m_pdf.isOpen()) {
        command(QStringLiteral("Artifact information"), Qt::Key_E);
        command(QStringLiteral("Find in document"), Qt::Key_F, Qt::ControlModifier);
        command(QStringLiteral("Document outline"), Qt::Key_O);
        auto* reading = command(QStringLiteral("Continuous reading"), Qt::Key_C);
        reading->setCheckable(true);
        reading->setChecked(m_continuousMode);
    } else if (m_is3d) {
        auto* wire = command(QStringLiteral("Wireframe"), Qt::Key_W);
        wire->setCheckable(true);
        wire->setChecked(m_modelCanvas && m_modelCanvas->isWireframe());
        command(QStringLiteral("Ground grid"), Qt::Key_G);
    } else if (m_isText) {
        auto* light = command(QStringLiteral("Light mode"), Qt::Key_L);
        light->setCheckable(true);
        light->setChecked(m_lightMode);
    } else if (!m_isDoc) {
        command(QStringLiteral("Artifact information"), Qt::Key_E);
        command(QStringLiteral("Histogram"), Qt::Key_H);
        command(QStringLiteral("Filmstrip"), Qt::Key_Tab);
        if (!m_isGif) {
            command(QStringLiteral("Rotate left"), Qt::Key_BracketLeft);
            command(QStringLiteral("Rotate right"), Qt::Key_BracketRight);
            command(QStringLiteral("Compare images"), Qt::Key_V);
        }
    }
    menu->addSeparator();
    command(QStringLiteral("Print current view…"), Qt::Key_P, Qt::ControlModifier);
    command(QStringLiteral("Keyboard and viewer help"), Qt::Key_Question);
    menu->popup(globalPosition);
}

VitreousWindow::~VitreousWindow()
{
    LOG_INFO("VitreousWindow destructor: reraster=%d continuous=%d path='%s'",
             int(m_pdfRerasterInFlight), int(m_continuousRenderBusy),
             qUtf8Printable(m_playlist.current()));

    // Flip the closing flag so any worker finished() callbacks that land
    // during teardown bail instead of rescheduling new work.
    m_closing = true;
    if (m_cancelImages) m_cancelImages->store(true);
    ++m_artifactGeneration;

    // Halt every timer that could spawn a new worker while we drain.
    if (m_pdfRerasterTimer)   m_pdfRerasterTimer->stop();
    if (m_continuousVisTimer) m_continuousVisTimer->stop();
    if (m_prerenderIdleTimer) m_prerenderIdleTimer->stop();

    // Armistice::Worker parents its QThread to `this`; if the thread is
    // still running when Qt tears down our children, QThread asserts
    // "destroyed while running" (debug) or silently corrupts (release).
    // Drain synchronously with NO deadline -- the destructor cannot
    // safely proceed past this point while a worker is still inside
    // m_pdf.renderPage (it dereferences this->m_pdf in the worker
    // lambda, and this->m_canvas / m_pdfCache in the finished
    // callback). If MuPDF wedges on a malformed PDF the user sees the
    // window not closing and can force-kill from the OS -- worse than
    // a graceful exit but better than a UAF-on-shutdown crash.
    drainRenderWorkers(/*deadlineMs=*/-1);
    m_pdf.close();
    m_gs.clearTemporaryFiles();
    LOG_INFO("VitreousWindow destructor: drain complete");
}

// ═══════════════════════════════════════════════════════════════════════
//  UNIVERSAL PIXMAP LOADER -- matches Python get_universal_pixmap()
// ═══════════════════════════════════════════════════════════════════════

namespace {
struct DecodedImage {
    QImage pixels;
    QString diagnostic;
    bool animated = false;
};

QImage decodeImage(const QString& path, int maxDim, bool& animated, QString& diagnostic) {
    const auto ext = QFileInfo(path).suffix().toLower();
    static const QSet<QString> rawExts = {
        "cr2", "cr3", "nef", "nrw", "arw", "srf", "sr2",
        "dng", "raf", "orf", "rw2", "pef", "srw", "x3f",
        "erf", "mef", "mos", "mrw", "kdc", "dcr", "raw", "3fr",
        "iiq", "rwl", "fff"
    };
    if (rawExts.contains(ext)) return RawRenderer().decode(path);
    if (ext == "jxl") return JxlRenderer().decode(path);
    if (ext == "avif") return AvifRenderer().decode(path);
    if (ext == "heif" || ext == "heic") return HeifRenderer::decodeImage(path, &diagnostic);
    if (StbLoader::canHandle(ext)) return StbLoader::load(path);
    if (ext == "ico" || ext == "cur") {
        QImageReader reader(path);
        QImage best;
        int bestArea = 0;
        // Qt6 reads ICO frames via jumpToImage
        for (int i = 0; i < reader.imageCount(); ++i) {
            if (reader.jumpToImage(i)) {
                QImage frame = reader.read();
                int area = frame.width() * frame.height();
                if (area > bestArea) {
                    bestArea = area;
                    best = frame;
                }
            }
        }
        if (!best.isNull())
            return best;
    }

    // SVG: render onto ARGENT background for transparency (Python lines 867-873)
    if (ext == "svg" || ext == "svgz") {
        QSvgRenderer renderer(path);
        if (renderer.isValid()) {
            QSize s = renderer.defaultSize();
            if (s.width() > maxDim || s.height() > maxDim)
                s.scale(maxDim, maxDim, Qt::KeepAspectRatio);
            QImage bgPix(s, QImage::Format_ARGB32_Premultiplied);
            bgPix.fill(Armistice::Palette::ARGENT);
            QPainter painter(&bgPix);
            renderer.render(&painter);
            painter.end();
            return bgPix;
        }
    }

    // Standard Qt loading (handles PNG, JPG, BMP, WebP, TIFF, etc.)
    QImageReader reader(path);
    reader.setAutoTransform(true);
    if (ext == "gif") animated = reader.imageCount() > 1;
    return reader.read();
}

QThreadPool& imagePool() {
    static QThreadPool pool;
    static const bool ready = [] { pool.setMaxThreadCount(2); return true; }();
    Q_UNUSED(ready);
    return pool;
}
}

void VitreousWindow::requestImage(const QString& path, bool snapWindow, bool prefetch) {
    const QFileInfo file(path);
    if (prefetch && (Formats::classify(file.suffix().toLower()) != Formats::Kind::IMAGE
        || file.suffix().compare("gif", Qt::CaseInsensitive) == 0 || file.size() > 32 * 1024 * 1024)) return;
    const auto key = path + '\n' + QString::number(file.size()) + '/' + QString::number(file.lastModified().toMSecsSinceEpoch());
    if (const auto* cached = m_neighbors.object(key)) {
        if (!prefetch) displayImage(*cached, false, snapWindow);
        return;
    }
    const auto generation = m_artifactGeneration;
    auto* watcher = new QFutureWatcher<DecodedImage>(this);
    connect(watcher, &QFutureWatcher<DecodedImage>::finished, this, [this, watcher, key, generation, prefetch, snapWindow] {
        watcher->deleteLater();
        if (!acceptsArtifactGeneration(generation) || watcher->future().resultCount() == 0) return;
        const auto result = watcher->result();
        if (prefetch) {
            if (!result.pixels.isNull() && result.pixels.sizeInBytes() <= 32 * 1024 * 1024)
                m_neighbors.insert(key, new QImage(result.pixels), int((result.pixels.sizeInBytes() + 1023) / 1024));
            return;
        }
        displayImage(result.pixels, result.animated, snapWindow, result.diagnostic);
    });
    QPromise<DecodedImage> promise;
    watcher->setFuture(promise.future());
    imagePool().start([path, maxDim = m_maxDim, cancel = m_cancelImages, promise = std::move(promise)]() mutable {
        promise.start();
        if (!cancel->load()) {
            DecodedImage result;
            try { result.pixels = decodeImage(path, maxDim, result.animated, result.diagnostic); }
            catch (...) { result.pixels = {}; }
            if (!cancel->load()) promise.addResult(std::move(result));
        }
        promise.finish();
    }, prefetch ? -1 : 1);
}

bool VitreousWindow::acceptsArtifactGeneration(quint64 generation) const
{
    return !m_closing && generation != 0 &&
           generation == m_artifactGeneration;
}

bool VitreousWindow::releasePdfWorkerSlot(quint64 serial)
{
    if (serial == 0 || serial != m_pdfBusySerial) return false;
    m_pdfRerasterInFlight = false;
    m_pdfBusySerial = 0;
    return true;
}

bool VitreousWindow::releaseContinuousWorkerSlot(quint64 serial)
{
    if (serial == 0 || serial != m_continuousBusySerial) return false;
    m_continuousRenderBusy = false;
    m_continuousBusySerial = 0;
    return true;
}

bool VitreousWindow::releasePageNavWorkerSlot(quint64 serial)
{
    if (serial == 0 || serial != m_pageNavBusySerial) return false;
    m_pageNavInFlight = false;
    m_pageNavBusySerial = 0;
    return true;
}

void VitreousWindow::commitOrthusFrame(const QPixmap& pixmap,
                                       quint64 generation)
{
    if (!acceptsArtifactGeneration(generation) || !m_isGif || pixmap.isNull())
        return;

    // Swap without refitting after frame zero so variable-sized animation
    // frames do not make the window jitter.
    m_canvas->setPixmapNoFit(pixmap);
}

void VitreousWindow::commitPageNavigationRender(const QImage& image,
                                                int page,
                                                int bucket,
                                                quint64 generation)
{
    if (!acceptsArtifactGeneration(generation) || !m_isDoc ||
        !m_pdf.isOpen() || page != m_pageNum || image.isNull()) {
        return;
    }

    const QPixmap pixmap = QPixmap::fromImage(image);
    if (pixmap.isNull()) return;
    m_pdfCache.put(page, bucket, pixmap);
    m_canvas->displayPixmap(pixmap);
    refreshOverlays();
    loadPageLinks();
    rebuildFindHighlights();
    schedulePrerender();
}

static const QSet<QString> BLOCKED_EXTENSIONS = {
    "exe", "dll", "msi", "sys", "com", "scr", "pif", "cmd",
    "zip", "7z", "rar", "tar", "gz", "iso", "bin", "dat",
    "cab", "drv", "ocx", "cpl", "lib", "o", "a",
    "so", "dylib", "class", "jar", "pyc", "pyo", "whl",
    "deb", "rpm", "appimage", "snap", "dmg", "pkg"
};

void VitreousWindow::loadCurrent(bool snapWindow) {
    m_pendingLoad = false;
    if (m_cancelImages) m_cancelImages->store(true);
    m_cancelImages = std::make_shared<std::atomic_bool>(false);
    QString path = m_playlist.current();
    if (path.isEmpty()) return;

    // Explicit opens (picker/drop) resume artifact navigation rather than
    // restoring focus to whichever title-bar control preceded the action.
    if (snapWindow)
        setFocus(Qt::OtherFocusReason);

    // A load attempt owns a fresh generation before it touches the prior
    // artifact. Any queued Orthus frame or PDF completion from the preceding
    // artifact is now stale even if both artifacts happen to use page zero.
    ++m_artifactGeneration;
    if (m_artifactGeneration == 0) ++m_artifactGeneration;
    ++m_rerasterGen;
    ++m_continuousGen;
    setProperty("vitreousArtifactGeneration",
                QVariant::fromValue<qulonglong>(m_artifactGeneration));
    if (m_pdfRerasterTimer) m_pdfRerasterTimer->stop();
    if (m_prerenderIdleTimer) m_prerenderIdleTimer->stop();
    if (m_continuousVisTimer) m_continuousVisTimer->stop();

    QFileInfo fi(path);
    LOG_INFO("loadCurrent: snap=%d idx=%d/%d path='%s' "
             "(was_doc=%d was_gif=%d was_3d=%d pdf_open=%d)",
             int(snapWindow), m_playlist.index() + 1, m_playlist.count(),
             qUtf8Printable(fi.fileName()),
             int(m_isDoc), int(m_isGif), int(m_is3d),
             int(m_pdf.isOpen()));

    // An explicit open action (F5 / drag-drop / first launch) supersedes
    // an existing compare-mode slot. m_compareSlotA would otherwise keep
    // a pixmap from the prior, now-unrelated file and surface it the next
    // time V is pressed.
    if (snapWindow && m_compareMode) {
        m_compareMode = false;
        m_compareSlotA = QPixmap();
        if (m_viewStack) m_viewStack->setCurrentIndex(0);
    }

    m_rotation = 0;

    // Critical: any in-flight MuPDF/DJVU worker is still dereferencing
    // m_pdf / m_djvu on its worker thread. Tearing them down now would
    // pull the fz_context out from under the worker -> crash. Drain
    // first. For the common case (no worker running) this returns
    // immediately.
    if (m_pdfRerasterInFlight || m_continuousRenderBusy || m_pageNavInFlight) {
        if (m_activeReraster) m_activeReraster->cancel();
        setProperty("vitreousArtifactState", QStringLiteral("loading"));
        // Never close a document still in use. Retry without blocking input.
        const auto generation = m_artifactGeneration;
        QTimer::singleShot(20, this, [this, generation, snapWindow] {
            if (acceptsArtifactGeneration(generation)) loadCurrent(snapWindow);
        });
        return;
    }

    // If the previous file left us in continuous mode, exit it NOW --
    // before any new-file rendering touches the scene. Otherwise the
    // old 32 (or N) page-placeholder items remain live and composite
    // with whatever the new file draws (seen as a text file rendered
    // on top of a ghost PDF page). exitContinuousMode also bumps
    // m_continuousGen so any straggler worker bails on stale. Skip
    // the single-page restore -- the new file is about to render.
    if (m_continuousMode) exitContinuousMode(/*restoreSinglePage=*/false);

    // Reset all mode flags
    m_orthus->stop();
    m_isGif = false;
    m_isDoc = false;
    m_isText = false;
    m_is3d = false;
    m_viewStack->setCurrentIndex(0);  // default to image canvas
    releaseModelCanvas();
    setProperty("vitreousArtifactState", QStringLiteral("loading"));
    m_canvas->setProperty("vitreousArtifactState", QStringLiteral("loading"));
    m_canvas->setAccessibleName(QStringLiteral("Artifact canvas"));
    m_canvas->setAccessibleDescription(QString());
    m_hud->setAccessibleName(QStringLiteral("Artifact status"));
    m_hud->setAccessibleDescription(QString());
    styleBottomBar(Armistice::Palette::ARGENT);
    m_pageNum = 0;
    m_printSource.clear();
    clearTextSelection();
    m_pdf.close();
    m_gs.clearTemporaryFiles();
    m_djvu.close();

    if (m_filmstrip->isActive()) {
        if (snapWindow || !m_initialFitDone)
            m_filmstrip->setPlaylist(m_playlist.allPaths(), m_playlist.index());
        else
            m_filmstrip->setCurrentIndex(m_playlist.index());
    }

    // Failed explicit opens own the same complete state transition as a
    // decoder failure. Drain old workers first, then replace prior pixels,
    // title and HUD with an error naming the file the user actually chose.
    const QString extCheck = fi.suffix().toLower();
    if (BLOCKED_EXTENSIONS.contains(extCheck) || !Formats::isSupported(extCheck)) {
        LOG_WARN("loadCurrent: unsupported extension '%s'",
                 qUtf8Printable(extCheck));
        showLoadFailure(fi.fileName(), QStringLiteral("UNSUPPORTED FORMAT"),
                        QStringLiteral("THIS FILE TYPE IS NOT SUPPORTED"));
        return;
    }

    // Detect animated GIF
    QString ext = fi.suffix().toLower();
    if (ext == "ps" || ext == "eps") {
        QString tmpPdf = m_gs.convertToTempPdf(path);
        m_printSource = tmpPdf;
        if (!tmpPdf.isEmpty() && m_pdf.load(tmpPdf) && m_pdf.pageCount() > 0) {
            m_isDoc = true;
            m_pageNum = 0;
            m_pdfRenderZoom = 2.0f;   // reset raster baseline
            m_pdfCache.clear();
            clearFindHighlights();
            clearTextSelection();
            m_findHits.clear();
            QImage img = m_pdf.renderPage(0);
            if (img.isNull()) {
                m_pdf.close();
                m_gs.clearTemporaryFiles();
                showLoadFailure(fi.fileName(),
                    QStringLiteral("PS RENDER FAILED"),
                    QStringLiteral("FIRST PAGE RENDER RETURNED NO PIXELS"));
                return;
            }
            QPixmap pix = QPixmap::fromImage(img);
            if (pix.isNull()) {
                showLoadFailure(fi.fileName(),
                    QStringLiteral("PS RENDER FAILED"),
                    QStringLiteral("FIRST PAGE COULD NOT ENTER DISPLAY SURFACE"));
                return;
            }
            m_canvas->displayPixmap(pix);
            applyChameleon(pix);
            m_pdfCache.put(0, PdfPageCache::bucketFor(2.0f), pix);
            loadPageLinks();
            updateHud();
            schedulePrerender();
            setArtifactTitle(fi.fileName());
            return;
        }
        m_pdf.close();
        m_gs.clearTemporaryFiles();
        showLoadFailure(fi.fileName(),
            QStringLiteral("PS CONVERSION FAILED"),
            QStringLiteral("GHOSTSCRIPT PRODUCED NO READABLE DOCUMENT"));
        return;
    }

    // Detect DJVU document
    if (ext == "djvu" || ext == "djv") {
        if (m_djvu.load(path) && m_djvu.pageCount() > 0) {
            m_isDoc = true;
            m_pageNum = 0;
            QImage pageImg = m_djvu.renderPage(0);
            if (pageImg.isNull()) {
                m_djvu.close();
                showLoadFailure(fi.fileName(),
                    QStringLiteral("DJVU RENDER FAILED"),
                    QStringLiteral("FIRST PAGE RENDER RETURNED NO PIXELS"));
                return;
            }
            const QPixmap pix = QPixmap::fromImage(pageImg);
            if (pix.isNull()) {
                showLoadFailure(fi.fileName(),
                    QStringLiteral("DJVU RENDER FAILED"),
                    QStringLiteral("FIRST PAGE COULD NOT ENTER DISPLAY SURFACE"));
                return;
            }
            m_canvas->displayPixmap(pix);
            applyChameleon(pix);
            updateHud();
            setArtifactTitle(fi.fileName());
            return;
        }
        m_djvu.close();
        showLoadFailure(fi.fileName(), QStringLiteral("DJVU LOAD FAILED"),
                        QStringLiteral("DOCUMENT COULD NOT BE OPENED"));
        return;
    }

    // Detect PDF / MuPDF document (pdf + epub/xps/cbz/fb2 + office docx/xlsx/pptx)
    // -- all opened uniformly by fz_open_document inside the PDF bridge.
    if (ext == "pdf" || ext == "epub" || ext == "xps" || ext == "cbz" ||
        ext == "fb2" || ext == "docx" || ext == "xlsx" || ext == "pptx") {
        m_printSource = path;
        const bool loaded = m_pdf.load(path);
        LOG_INFO("pdf.load: path='%s' ok=%d pages=%d",
                 qUtf8Printable(fi.fileName()), int(loaded),
                 loaded ? m_pdf.pageCount() : 0);
        if (loaded && m_pdf.pageCount() > 0) {
            m_isDoc = true;
            m_pageNum = 0;
            m_pdfRenderZoom = 2.0f;   // reset raster baseline
            m_pdfCache.clear();
            clearFindHighlights();
            clearTextSelection();
            m_findHits.clear();
            // Render first page
            LOG_DEBUG("pdf render page 0 begin (pages=%d)", m_pdf.pageCount());
            QImage pageImg = m_pdf.renderPage(0);
            LOG_DEBUG("pdf render page 0 end: null=%d size=%dx%d",
                      int(pageImg.isNull()),
                      pageImg.width(), pageImg.height());
            if (pageImg.isNull()) {
                m_pdf.close();
                showLoadFailure(fi.fileName(),
                    QStringLiteral("DOCUMENT RENDER FAILED"),
                    QStringLiteral("FIRST PAGE RENDER RETURNED NO PIXELS"));
                return;
            }
            QPixmap pix = QPixmap::fromImage(pageImg);
            if (pix.isNull()) {
                showLoadFailure(fi.fileName(),
                    QStringLiteral("DOCUMENT RENDER FAILED"),
                    QStringLiteral("FIRST PAGE COULD NOT ENTER DISPLAY SURFACE"));
                return;
            }
            m_canvas->displayPixmap(pix);
            applyChameleon(pix);
            m_pdfCache.put(0, PdfPageCache::bucketFor(2.0f), pix);
            loadPageLinks();
            updateHud();
            schedulePrerender();
            setArtifactTitle(fi.fileName());
            LOG_DEBUG("pdf load complete: page0 displayed");
            return;
        } else {
            m_pdf.close();
            showLoadFailure(fi.fileName(),
                QStringLiteral("DOCUMENT LOAD FAILED"),
                QStringLiteral("DOCUMENT COULD NOT BE OPENED"));
            return;
        }
    }

    // Detect text/code files -- render as styled text page
    auto kind = Formats::classify(ext);
    if (kind == Formats::Kind::TEXT) {
        const VitreousTextPreview::Document preview =
            VitreousTextPreview::load(path);
        if (preview) {
            // Render text onto a pixmap (dark background, styled monospace)
            QFont textFont(QStringList{QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas")}, 10);
            QFontMetrics fm(textFont);
            const int lineH = qMax(1, fm.height());
            qint64 widestLine = 0;
            QStringList lines = preview.lines;
            for (const auto& line : lines)
                widestLine = qMax(widestLine,
                                  qint64(fm.horizontalAdvance(line)));
            const QSize canvasSize = VitreousTextPreview::boundedCanvasSize(
                lines.size(), widestLine, lineH);
            lines = VitreousTextPreview::fitLinesToCanvas(
                lines, lineH, canvasSize.height());

            // Detect language for syntax highlighting
            LexerType lang = SyntaxHighlighter::detectLanguage(fi.fileName());

            QPixmap textPix(canvasSize);
            if (textPix.isNull()) {
                showLoadFailure(fi.fileName(),
                    QStringLiteral("TEXT PREVIEW FAILED"),
                    QStringLiteral("BOUNDED DISPLAY SURFACE COULD NOT BE ALLOCATED"));
                return;
            }
            textPix.fill(m_lightMode ? QColor("#F5F5F0") : QColor("#0A0908"));
            QPainter tp(&textPix);
            tp.setRenderHint(QPainter::Antialiasing);
            tp.setFont(textFont);

            int y = 40;
            for (int i = 0; i < lines.size(); i++) {
                // Line number
                tp.setPen(m_lightMode ? QColor("#BBBBBB") : QColor("#464B50"));
                tp.drawText(10, y, QString::number(i + 1));

                // Syntax-highlighted code
                auto spans = SyntaxHighlighter::tokenize(lines[i], lang);
                int x = 50;
                for (const auto& span : spans) {
                    QFont sf = textFont;
                    if (span.bold) sf.setBold(true);
                    if (span.italic) sf.setItalic(true);
                    tp.setFont(sf);
                    tp.setPen(m_lightMode ? span.color.darker(150) : span.color);
                    tp.drawText(x, y, span.text);
                    x += QFontMetrics(sf).horizontalAdvance(span.text);
                }
                y += lineH;
            }
            tp.end();

            m_canvas->displayPixmap(textPix);
            m_isDoc = true;   // page-like display
            m_isText = true;  // text-specific keys (L toggle)
            updateHud();
            setArtifactTitle(fi.fileName());
            return;
        }
        showLoadFailure(fi.fileName(), QStringLiteral("TEXT LOAD FAILED"),
                        preview.error.isEmpty()
                            ? QStringLiteral("FILE COULD NOT BE READ")
                            : preview.error.toUpper());
        return;
    }

    // Detect 3D model files
    if (kind == Formats::Kind::MODEL_3D) {
        // Parse while unparented: malformed models never add a GL child to
        // the window, and unsupported GL leaves a normal raster error slate.
        auto* model = new ModelCanvas;
        model->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(model, &QWidget::customContextMenuRequested, this, [this, model](const QPoint& position) {
            showArtifactMenu(model->mapToGlobal(position));
        });
        if (model->loadMesh(path)) {
            QString graphicsError;
            if (!ModelCanvas::graphicsAvailable(&graphicsError)) {
                delete model;
                showLoadFailure(fi.fileName(), QStringLiteral("3D UNAVAILABLE"),
                                graphicsError);
                return;
            }
            m_modelCanvas = model;
            model->setObjectName(QStringLiteral("vitreousModelCanvas"));
            const QPointer<ModelCanvas> guardedModel(model);
            const quint64 modelGeneration = m_artifactGeneration;
            // Offscreen preflight cannot guarantee the widget receives the
            // same capabilities. Defer teardown until initializeGL returns,
            // and ignore failures queued by an already-replaced artifact.
            connect(model, &ModelCanvas::graphicsInitializationFailed, this,
                    [this, guardedModel, modelGeneration](const QString& diagnostic) {
                if (!guardedModel || m_closing ||
                    modelGeneration != m_artifactGeneration ||
                    m_modelCanvas != guardedModel.data()) return;
                m_is3d = false;
                m_viewStack->setCurrentWidget(m_canvas);
                releaseModelCanvas();
                showLoadFailure(QFileInfo(m_playlist.current()).fileName(),
                                QStringLiteral("3D UNAVAILABLE"), diagnostic);
            }, Qt::QueuedConnection);
            m_viewStack->addWidget(model);
            if (!m_modelCanvas->lastDiagnostic().isEmpty()) {
                LOG_WARN("3D loader diagnostic: %s",
                         qUtf8Printable(m_modelCanvas->lastDiagnostic()));
            }
            m_is3d = true;
            m_canvas->displayPixmap(QPixmap());
            m_viewStack->setCurrentWidget(model);
            setProperty("vitreousArtifactState", QStringLiteral("ready_model"));
            m_modelCanvas->setAccessibleName(
                QStringLiteral("3D model: %1").arg(fi.fileName()));
            updateHud();
            setArtifactTitle(fi.fileName());
            return;
        } else {
            const QString error = model->lastError();
            delete model;
            showLoadFailure(fi.fileName(), QStringLiteral("3D LOAD FAILED"),
                            error);
            return;
        }
    }

    m_canvas->displayPixmap({});
    m_hud->setText(fi.fileName());
    m_hud->adjustSize();
    setWindowTitle(QStringLiteral("ARMISTICE // %1").arg(fi.fileName()));
    requestImage(path, snapWindow);
}

void VitreousWindow::displayImage(const QImage& image, bool animated, bool snapWindow, const QString& diagnostic) {
    const QFileInfo fi(m_playlist.current());
    const QPixmap pix = QPixmap::fromImage(image);
    if (pix.isNull()) {
        showLoadFailure(fi.fileName(), fi.suffix().toLower() == "gif" ? QStringLiteral("GIF LOAD FAILED")
                          : QStringLiteral("IMAGE LOAD FAILED"), diagnostic.isEmpty() ? QStringLiteral("DECODER PRODUCED NO PIXELS") : diagnostic);
        return;
    }
    m_isGif = animated;
    if (animated) m_orthus->load(fi.absoluteFilePath(), m_artifactGeneration);
    m_canvas->displayPixmap(pix);
    applyChameleon(pix);
    // Snap the window around the image on first load OR any explicit
    // open (F5 / drop). Arrow-key nav keeps the viewport stable so the
    // window doesn't dance around while flipping a folder.
    if (!m_initialFitDone || snapWindow) {
        m_initialFitDone = true;
        snapToImage(pix.width(), pix.height());
    }

    updateHud();
    setArtifactTitle(fi.fileName());

    // Sync filmstrip
    if (m_filmstrip->isActive()) m_filmstrip->setCurrentIndex(m_playlist.index());
    if (!animated) {
        const auto generation = m_artifactGeneration;
        QTimer::singleShot(100, this, [this, generation] {
            if (!acceptsArtifactGeneration(generation) || !isVisible()) return;
            const auto& files = m_playlist.allPaths();
            for (int i : {m_playlist.index() + 1, m_playlist.index() - 1})
                if (i >= 0 && i < files.size()) requestImage(files.at(i), false, true);
        });
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  CHAMELEON PROTOCOL -- matches Python apply_chameleon_protocol()
// ═══════════════════════════════════════════════════════════════════════

void VitreousWindow::applyChameleon(const QPixmap& pixmap) {
    QColor accent = Chameleon::extractAccent(pixmap);
    if (Armistice::luminance(accent) < 40)
        accent = Armistice::Palette::ARGENT;
    styleBottomBar(accent);
    m_canvas->viewport()->update();
    repositionOverlays();
    m_legend->show();
    if (!m_hotkeyOverlay->isVisible()) m_bottomBar->show();
}

// ═══════════════════════════════════════════════════════════════════════
//  HUD & LEGEND -- matches Python update_hud() / update_legend()
// ═══════════════════════════════════════════════════════════════════════

void VitreousWindow::setArtifactTitle(const QString& fileName, bool loadFailed)
{
    QString title = QStringLiteral("ARMISTICE // %1").arg(fileName);
    if (loadFailed) title += QStringLiteral(" // LOAD FAILED");
    if (m_titleBar) m_titleBar->setTitle(title);
    setWindowTitle(title);
    if (!loadFailed &&
        property("vitreousArtifactState").toString() == QStringLiteral("loading")) {
        setProperty("vitreousArtifactState", QStringLiteral("ready"));
        m_canvas->setProperty("vitreousArtifactState", QStringLiteral("ready"));
    }
    setAccessibleName(loadFailed
        ? QStringLiteral("Vitreous load failed: %1").arg(fileName)
        : QStringLiteral("Vitreous: %1").arg(fileName));
    if (!loadFailed) {
        refreshOverlays();
        if (m_preferContinuous && m_pdf.isOpen() && !m_continuousMode) enterContinuousMode();
    }
    emit artifactChanged(m_playlist.current());
}

void VitreousWindow::showLoadFailure(const QString& fileName,
                                     const QString& summary,
                                     const QString& diagnostic)
{
    const QString detail = diagnostic.isEmpty()
        ? QStringLiteral("NO RENDERABLE CONTENT WAS PRODUCED")
        : diagnostic;

    // Tear down every previous-format surface before publishing the failed
    // filename. The error slate is the complete active artifact state, not an
    // overlay on cached pages, selection geometry, animation, or metadata.
    m_orthus->stop();
    m_pdf.close();
    m_djvu.close();
    m_gs.clearTemporaryFiles();
    m_pdfCache.clear();
    clearFindHighlights();
    clearTextSelection();
    m_findHits.clear();
    m_currentPageLinks.clear();
    m_compareMode = false;
    m_compareSlotA = QPixmap();
    if (m_compareView) {
        m_compareView->leftCanvas()->displayPixmap(QPixmap());
        m_compareView->rightCanvas()->displayPixmap(QPixmap());
    }
    if (m_findBar) m_findBar->hide();
    if (m_outlinePanel) m_outlinePanel->hide();
    if (m_exifHud) m_exifHud->hide();
    if (m_histogramOverlay) m_histogramOverlay->hide();

    // Replace the image surface as one transaction before advertising the
    // failed filename. Old pixels can never survive under a new title/HUD.
    const QSize slateSize(qMax(640, m_canvas->viewport()->width()),
                          qMax(360, m_canvas->viewport()->height()));
    QPixmap slate(slateSize);
    slate.fill(Armistice::Theme::BG_VOID);
    QPainter painter(&slate);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QFont heading(QStringLiteral("Inter"), 18, QFont::DemiBold);
    heading.setLetterSpacing(QFont::AbsoluteSpacing, 2.0);
    painter.setFont(heading);
    painter.setPen(Armistice::Theme::ALERT);
    painter.drawText(QRect(36, slate.height() / 2 - 72,
                           slate.width() - 72, 42),
                     Qt::AlignCenter, summary);

    QFont body(QStringList{QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas")}, 10);
    painter.setFont(body);
    painter.setPen(Armistice::Theme::TEXT);
    painter.drawText(QRect(36, slate.height() / 2 - 18,
                           slate.width() - 72, 28),
                     Qt::AlignCenter,
                     QFontMetrics(body).elidedText(
                         fileName, Qt::ElideMiddle, slate.width() - 96));
    painter.setPen(Armistice::Theme::DIM);
    painter.drawText(QRect(48, slate.height() / 2 + 18,
                           slate.width() - 96, 56),
                     Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                     detail);
    painter.end();

    m_viewStack->setCurrentIndex(0);
    m_isDoc = false;
    m_isText = false;
    m_isGif = false;
    m_is3d = false;
    m_canvas->displayPixmap(slate);
    setProperty("vitreousArtifactState", QStringLiteral("load_error"));
    m_canvas->setProperty("vitreousArtifactState", QStringLiteral("load_error"));
    m_canvas->setAccessibleName(
        QStringLiteral("Load failed: %1").arg(fileName));
    m_canvas->setAccessibleDescription(detail);

    const QString indexText = QStringLiteral("FILE %1/%2")
        .arg(m_playlist.index() + 1).arg(m_playlist.count());
    styleBottomBar(Armistice::Theme::ALERT);
    m_hud->setText(QStringLiteral(">> %1 | %2 | %3")
        .arg(fileName, summary, indexText));
    m_hud->setAccessibleName(
        QStringLiteral("%1: %2").arg(summary, fileName));
    m_hud->setAccessibleDescription(detail);
    m_hud->adjustSize();
    m_hud->setToolTip(m_hud->text());
    m_hud->setVisible(m_hudVisible);

    m_legend->setStyleSheet(Armistice::legendCss(Armistice::Theme::ALERT));
    m_legend->setText(
        QStringLiteral(" [F5] OPEN ANOTHER ARTIFACT  ::  [?] KEYS "));
    m_legend->show();
    repositionOverlays();

    setArtifactTitle(fileName, true);
    showMsg(QStringLiteral("%1 // %2").arg(summary, detail));
}

void VitreousWindow::updateHud() {
    QFileInfo fi(m_playlist.current());
    QString fname = fi.fileName();
    QString idxStr = QString("FILE %1/%2").arg(m_playlist.index() + 1).arg(m_playlist.count());

    // Rating
    const Armistice::AtomicWriteResult ratingsLoad =
        m_ratings.loadForDirectory(m_playlist.current());
    int stars = ratingsLoad ? m_ratings.getRating(fi.fileName()) : 0;
    QString starsStr = stars > 0 ? QString(" %1").arg(Ratings::starsString(stars)) : "";

    if (m_is3d) {
        QString wire = m_modelCanvas->isWireframe() ? " [WIRE]" : "";
        m_hud->setText(QString(">> %1 | %2 verts  %3 faces%4 | %5%6")
            .arg(fname)
            .arg(m_modelCanvas->vertexCount())
            .arg(m_modelCanvas->faceCount())
            .arg(wire, idxStr, starsStr));
    } else if (m_isDoc && m_pdf.isOpen()) {
        m_hud->setText(QString(">> %1 | PG %2/%3 | %4%5")
            .arg(fname).arg(m_pageNum + 1).arg(m_pdf.pageCount())
            .arg(idxStr, starsStr));
    } else if (m_isGif) {
        int loaded = m_orthus->frameCount();
        QString status = m_orthus->isLoading() ? "BUFFERING" : "READY";
        m_hud->setText(QString(">> %1 | %2 | [RAM: %3 FRAMES (%4)]%5")
            .arg(fname, idxStr).arg(loaded).arg(status).arg(starsStr));
    } else {
        m_hud->setText(QString(">> %1 | %2%3").arg(fname, idxStr, starsStr));
    }
    m_hud->adjustSize();
    m_hud->setToolTip(m_hud->text());
    updateLegend();
    repositionOverlays();
    m_hud->setVisible(m_hudVisible);
    refreshReaderActions();
}

void VitreousWindow::refreshOverlays() {
    if (m_exifHud && !m_exifHud->isHidden()) buildExifHudContent();
    if (m_histogramOverlay && !m_histogramOverlay->isHidden()) buildHistogramPixmap();
    repositionOverlays();
}

void VitreousWindow::rememberOption(const QString& key, bool value) {
    if (qApp->property("vitreousTestMode").toBool()) return;
    if (auto prefs = Armistice::Runtime::settings("Armistice", "Vitreous"))
        prefs->setValue("viewer/" + key, value);
}

void VitreousWindow::toggleHud() {
    m_hudVisible = !m_hudVisible;
    rememberOption("hud", m_hudVisible);
    m_hud->setVisible(m_hudVisible && !m_hud->text().isEmpty());
}

void VitreousWindow::updateLegend() {
    // A-team keys only — the bare minimum per file type. Everything
    // else lives in [?]. Keeping it tight so it reads like a status
    // line, not a help manual.
    const QString lr  = QString::fromUtf8("\u2190/\u2192");
    const QString sep = "  ::  ";
    if (m_is3d) {
        m_legend->setText(" [DRAG] ORBIT" + sep + "[^SCROLL] ZOOM" + sep + "[?] KEYS ");
    } else if (m_isDoc) {
        if (m_continuousMode) {
            m_legend->setText(" [C] SINGLE PAGE" + sep +
                "TEXT SELECT: SINGLE-PAGE ONLY" + sep + "[?] KEYS ");
        } else {
            m_legend->setText(" [" + lr + "] PAGE" + sep +
                "[^F] FIND" + sep + "[?] KEYS ");
        }
    } else if (m_isGif) {
        m_legend->setText(" [" + lr + "] NAV" + sep + "[SPACE] PAN" + sep + "[?] KEYS ");
    } else {
        m_legend->setText(" [" + lr + "] NAV" + sep + "[^SCROLL] ZOOM" + sep + "[?] KEYS ");
    }
}

void VitreousWindow::showMsg(const QString& text) {
    // Toast with animated fade (replaces plain HUD flash)
    m_toast->show(text, 2000);
    Armistice::announceStatus(this, text);
    refreshReaderActions();
}

void VitreousWindow::onPrint() {
    const QString state = property("vitreousArtifactState").toString();
    if (state != QStringLiteral("ready") && state != QStringLiteral("ready_model")) {
        showMsg("Nothing to print");
        return;
    }
    const bool comparing = m_viewStack->currentWidget() == m_compareView;
    const bool pdfDoc = !comparing && m_pdf.isOpen() && m_pdf.pageCount() > 0;
    const bool djvuDoc = !comparing && m_djvu.isOpen() && m_djvu.pageCount() > 0;
    const QImage view = (pdfDoc || djvuDoc) ? QImage() : snapshotForOutput().toImage();
    if (!pdfDoc && !djvuDoc && view.isNull()) {
        showMsg("Nothing to print");
        return;
    }

    if (m_printing) { showMsg("PRINT IN PROGRESS"); return; }
    auto job = std::make_shared<QPrinter>(QPrinter::HighResolution);
    QPrinter& printer = *job;
    {
    QPrintDialog dlg(&printer, this);
    dlg.setWindowTitle(QStringLiteral("Print \u2014 Vitreous"));
    const int total = pdfDoc ? m_pdf.pageCount() : djvuDoc ? m_djvu.pageCount() : 1;
    if (pdfDoc || djvuDoc) {
        dlg.setOption(QAbstractPrintDialog::PrintPageRange, true);
        dlg.setMinMax(1, total);
    }
    if (dlg.exec() != QDialog::Accepted) return;
    }

    VitreousPrint::Result result;
    const int pageCount = pdfDoc ? m_pdf.pageCount() : djvuDoc ? m_djvu.pageCount() : 1;
    if (pdfDoc || djvuDoc) {
        int from = 1, to = pageCount;
        if (printer.printRange() == QPrinter::PageRange) {
            from = qBound(1, printer.fromPage(), pageCount);
            to = qBound(from, printer.toPage() ? printer.toPage() : pageCount, pageCount);
        }
        if (pdfDoc) {
            // Hold an independent open document and printer for the job. Tab
            // navigation and destruction cannot replace pages under the painter.
            auto source = std::make_shared<PdfRenderer>();
            if (!source->load(m_printSource)) { showMsg("PRINT FAILED // CANNOT OPEN DOCUMENT"); return; }
            m_printing = true;
            auto* watcher = new QFutureWatcher<VitreousPrint::Result>(this);
            connect(watcher, &QFutureWatcher<VitreousPrint::Result>::finished, this, [this, watcher] {
                m_printing = false;
                const auto report = watcher->result();
                watcher->deleteLater();
                showMsg(report ? QStringLiteral("Sent %1 page(s) to printer").arg(report.pages)
                               : QStringLiteral("PRINT FAILED // %1").arg(report.error));
            });
            QPromise<VitreousPrint::Result> task;
            watcher->setFuture(task.future());
            QThreadPool::globalInstance()->start([source, job, from, to, task = std::move(task)]() mutable {
                task.start();
                task.addResult(VitreousPrint::printPages(*job, from - 1, to - 1,
                    [&source](int page) { return source->renderPage(page, 3.5f); }));
                task.finish();
            });
            showMsg("PRINT IN PROGRESS");
            return;
        }
        result = VitreousPrint::printPages(printer, from - 1, to - 1, [&](int page) {
            return m_djvu.renderPage(page, 200.0f);
        });
    } else {
        // Text is a tall raster; paginate it at the printable page's aspect ratio.
        // Images, comparison views, and models each fit on one page.
        const QRect page = printer.pageLayout().paintRectPixels(printer.resolution());
        const int sliceHeight = page.width() > 0 && page.height() > 0
            ? qMax(1, int(double(view.width()) * page.height() / page.width()))
            : view.height();
        if (!comparing && m_isText && view.height() > sliceHeight) {
            const int pages = (view.height() - 1) / sliceHeight + 1;
            result = VitreousPrint::printPages(printer, 0, pages - 1, [&](int index) {
                const int top = index * sliceHeight;
                return view.copy(0, top, view.width(), qMin(sliceHeight, view.height() - top));
            });
        } else {
            result = VitreousPrint::printPages(printer, 0, 0, [&](int) { return view; });
        }
    }
    if (!result) {
        showMsg(QStringLiteral("PRINT FAILED // %1").arg(result.error));
        return;
    }
    showMsg(QStringLiteral("Sent %1 page(s) to printer").arg(result.pages));
}
void VitreousWindow::repositionOverlays() {
    const int overlayTop = m_embedded ? 20 : 55;
    m_hud->move(20, overlayTop);
    // Reposition regardless of visibility — callers may invoke this
    // before a show() to place the widget at its correct floating
    // position. The visibility check previously here silently left the
    // histogram at (0,0) on first toggle.
    if (m_exifHud) {
        // Top-right, below title bar, 20px from the right edge
        int x = width() - m_exifHud->width() - 20;
        m_exifHud->move(qMax(20, x), overlayTop);
    }
    if (m_histogramOverlay) {
        // Lower-right, above legend, 20px from the right edge
        int x = width() - m_histogramOverlay->width() - 20;
        int y = height() - m_histogramOverlay->height() - 60;
        m_histogramOverlay->move(qMax(20, x), qMax(55, y));
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  WINDOW INTELLIGENCE
// ═══════════════════════════════════════════════════════════════════════

void VitreousWindow::toggleExpanded() {
    if (m_embedded) { emit expandRequested(); return; }
    // Guard against interleaved calls. ArmisticeAnim::maximize/unmaximize
    // each self-guard against re-entering the same operation, but not
    // against being whipsawed between max <-> unmax while an animation is
    // still in flight. A rapid double-fire here produced racing phantom
    // pixmaps + duplicate recoverViewport timers -> flicker + crash.
    if (property("_maximizing").toBool() || property("_unmaximizing").toBool()) {
        LOG_DEBUG("toggleExpanded: swallowed (animation in flight)");
        return;
    }
    LOG_DEBUG("toggleExpanded: currentlyMaximized=%d", int(isMaximized()));

    if (isMaximized()) {
        ArmisticeAnim::unmaximize(this);
        // Restore 1px border margins for windowed mode
        if (auto* lay = m_centralContainer->layout())
            lay->setContentsMargins(1, 0, 1, 1);
    } else {
        ArmisticeAnim::maximize(this);
        // Remove border margins when maximized -- no sliver
        if (auto* lay = m_centralContainer->layout())
            lay->setContentsMargins(0, 0, 0, 0);
    }
    QTimer::singleShot(300, this, &VitreousWindow::recoverViewport);
}

// (maximize button glyph is toggled inside ArmisticeTitleBar's button handler)

void VitreousWindow::recoverViewport() {
    // Nuclear recovery: re-seat pixmap and force fresh fitInView.
    // Guarded against re-entry because processEvents() below can pump
    // a queued toggleExpanded into flight, which would otherwise corrupt
    // the pixmap/scene we're actively rebuilding.
    if (!m_canvas || m_recoveringViewport) return;
    m_recoveringViewport = true;
    QPixmap pix = m_canvas->currentPixmap();
    if (!pix.isNull()) {
        m_canvas->displayPixmap(pix);
        QWidget* vp = m_canvas->viewport();
        if (vp) {
            vp->resize(m_canvas->size());
            /* Let the resize land on the next event-loop tick, THEN fit.
               Replaces the old synchronous processEvents() pump; the
               re-entry guard stays up across the deferral, which is
               strictly safer than pumping queued toggleExpanded calls
               into the middle of the rebuild. */
            QTimer::singleShot(0, this, [this]() {
                fitView();
                if (m_canvas && m_canvas->viewport())
                    m_canvas->viewport()->update();
                m_recoveringViewport = false;
            });
            return;
        }
    }
    m_recoveringViewport = false;
}

void VitreousWindow::fitView() {
    // Matches Python fit_view (lines 1344-1353)
    if (!m_canvas || !m_canvas->scene()) return;
    QRectF rect = m_canvas->scene()->itemsBoundingRect();
    if (rect.isEmpty()) return;
    QWidget* vp = m_canvas->viewport();
    if (!vp || vp->width() < 10 || vp->height() < 10) return;
    m_canvas->fitInView(rect, Qt::KeepAspectRatio);
    m_canvas->scale(0.95, 0.95);
}

void VitreousWindow::snapToImage(int pixW, int pixH) {
    if (m_embedded) return; // The tab host owns a stable viewport.
    // Matches Python _snap_to_image (lines 1299-1342)
    if (isMaximized()) {
        showNormal();
        /* Finish the snap once the state change has landed -- replaces
           the synchronous processEvents() flush. Re-entry is safe: the
           isMaximized() branch is false on the second pass. */
        QTimer::singleShot(0, this, [this, pixW, pixH]() {
            snapToImage(pixW, pixH);
        });
        return;
    }
    QScreen* scr = screen();
    if (!scr) return;
    QRect avail = scr->availableGeometry();
    int maxW = static_cast<int>(avail.width() * 0.85);
    int maxH = static_cast<int>(avail.height() * 0.85);

    /* Chrome accounting + healthy padding. The +24 / +24 yields roughly
       symmetric breathing room around the canvas inside the window;
       fitView's 0.95 scale provides the inner image-vs-canvas margin.
       Combined this reads as a "framed" image rather than a tight crop. */
    int chromeH = m_titleBar->height();
    if (m_bottomBar) chromeH += m_bottomBar->height();
    chromeH += 24;  // frame border + vine + breathing room
    int chromeW = 24;

    int innerMaxW = maxW - chromeW;
    int innerMaxH = maxH - chromeH;
    int fitW = pixW, fitH = pixH;

    if (pixW > innerMaxW || pixH > innerMaxH) {
        double scale = qMin(
            static_cast<double>(innerMaxW) / qMax(pixW, 1),
            static_cast<double>(innerMaxH) / qMax(pixH, 1));
        fitW = static_cast<int>(pixW * scale);
        fitH = static_cast<int>(pixH * scale);
    }

    int targetW = qMax(fitW + chromeW, minimumWidth());
    int targetH = qMax(fitH + chromeH, minimumHeight());
    resize(targetW, targetH);

    int x = avail.x() + (avail.width() - targetW) / 2;
    int y = avail.y() + (avail.height() - targetH) / 2;
    move(x, y);
}

void VitreousWindow::enforceMinimumSize() {
    if (m_embedded) return;
    // Matches Python _enforce_minimum_size (lines 1453-1465)
    // Queued via QTimer::singleShot(0) from resizeEvent; can fire after
    // the canvas has been reparented/torn down during a rapid close.
    if (!m_canvas) return;
    if (m_canvas->height() < 50) {
        int curW = qMax(width(), minimumWidth());
        int curH = qMax(height(), minimumHeight());
        resize(curW, curH);
        /* Re-check after the resize has propagated (next tick) instead
           of pumping the event loop synchronously here. */
        QTimer::singleShot(0, this, [this]() {
            if (m_canvas && m_canvas->height() < 50)
                resize(minimumWidth(), minimumHeight());
        });
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  ROTATION & CLIPBOARD
// ═══════════════════════════════════════════════════════════════════════

void VitreousWindow::applyRotation() {
    // Non-destructive rotation via QGraphicsItem transform (matches Python).
    // Does NOT rebake pixels -- preserves original pixmap quality on repeated rotations.
    if (!m_canvas) return;
    QGraphicsScene* sc = m_canvas->scene();
    if (!sc) return;
    const QList<QGraphicsItem*> items = sc->items();
    if (items.isEmpty()) return;
    QPixmap pix = m_canvas->currentPixmap();
    if (pix.isNull()) return;
    QTransform t;
    t.translate(pix.width() / 2.0, pix.height() / 2.0);
    t.rotate(m_rotation);
    t.translate(-pix.width() / 2.0, -pix.height() / 2.0);
    items.first()->setTransform(t);
    sc->setSceneRect(sc->itemsBoundingRect());
    fitView();
    if (m_rotation)
        showMsg(QString("ROTATED %1").arg(m_rotation));
}

void VitreousWindow::releaseModelCanvas()
{
    if (!m_modelCanvas) return;
    m_viewStack->removeWidget(m_modelCanvas);
    delete m_modelCanvas;
    m_modelCanvas = nullptr;
}

QPixmap VitreousWindow::snapshotForOutput()
{
    const QString state = property("vitreousArtifactState").toString();
    if (state != QStringLiteral("ready") && state != QStringLiteral("ready_model"))
        return {};
    if (!m_viewStack) return {};
    if (m_viewStack->currentWidget() == m_modelCanvas && m_modelCanvas) {
        if (!m_modelCanvas->isValid() || !m_modelCanvas->graphicsReady()) return {};
        return QPixmap::fromImage(m_modelCanvas->grabFramebuffer());
    }
    if (m_viewStack->currentWidget() == m_compareView)
        return m_compareView->grab();
    if (m_viewStack->currentWidget() == m_canvas) {
        const QPixmap image = m_canvas->currentPixmap();
        return m_rotation ? image.transformed(QTransform().rotate(m_rotation),
                                              Qt::SmoothTransformation) : image;
    }
    return {};
}

void VitreousWindow::copyToClipboard() {
    // Text selection takes priority over image copy
    if (m_viewStack->currentWidget() == m_canvas && m_isDoc &&
        property("vitreousArtifactState").toString() == QStringLiteral("ready") &&
        !m_selectionText.isEmpty()) {
        QApplication::clipboard()->setText(m_selectionText);
        showMsg("TEXT COPIED");
        return;
    }
    QPixmap pix = snapshotForOutput();
    if (!pix.isNull()) {
        QApplication::clipboard()->setPixmap(pix);
        showMsg("COPIED TO CLIPBOARD");
    } else {
        showMsg("NOTHING TO COPY");
    }
}

void VitreousWindow::openFileDialog() {
    if (m_embedded) {
        const QStringList paths = QFileDialog::getOpenFileNames(
            window(), "VITREOUS // OPEN FILES", QString(),
            Formats::allFilters().join(";;"));
        if (!paths.isEmpty()) emit filesOpenRequested(paths);
        return;
    }
    QString path = QFileDialog::getOpenFileName(
        this, "VITREOUS // SELECT ARTIFACT", QString(),
        Formats::allFilters().join(";;"));
    if (!path.isEmpty()) {
        m_playlist.expand(path);
        loadCurrent(/*snapWindow=*/true);
    }
}

// ═══════════════════════════════════════════════════════════════════════
//  KEYBOARD -- matches Python keyPressEvent (lines 1552-1659)
// ═══════════════════════════════════════════════════════════════════════

void VitreousWindow::keyPressEvent(QKeyEvent* event) {
    QTimer::singleShot(0, this, &VitreousWindow::refreshReaderActions);
    int k = event->key();
    auto mod = event->modifiers();
    bool ctrl = mod & Qt::ControlModifier;
    bool shift = mod & Qt::ShiftModifier;

    const bool helpKey = k == Qt::Key_Question || (k == Qt::Key_Slash && shift);
    if (m_hotkeyOverlay->isVisible()) {
        if ((helpKey && !event->isAutoRepeat()) || k == Qt::Key_Escape)
            m_hotkeyOverlay->dismiss();
        event->accept();
        return;
    }
    if (helpKey) {
        if (!event->isAutoRepeat()) {
            m_hotkeyOverlay->setContext(m_is3d ? HelpPanel::Context::Model :
                m_isText ? HelpPanel::Context::Text :
                m_pdf.isOpen() ? HelpPanel::Context::Document :
                m_isDoc || m_isGif ? HelpPanel::Context::Other : HelpPanel::Context::Image);
            m_legend->hide();
            m_bottomBar->hide();
            m_hotkeyOverlay->showHelp();
        }
        event->accept();
        return;
    }

    if (k == Qt::Key_I && mod == Qt::NoModifier) {
        if (!event->isAutoRepeat()) toggleHud();
        event->accept();
        return;
    }

    // ── Space+Drag pan (forwarded to canvas since canvas has NoFocus) ──
    if (k == Qt::Key_Space && !event->isAutoRepeat()) {
        m_canvas->setDragMode(QGraphicsView::ScrollHandDrag);
        m_canvas->setCursor(Qt::OpenHandCursor);
        return;
    }

    // ── Ctrl+P — print the current view ──
    if (ctrl && k == Qt::Key_P) {
        onPrint();
        return;
    }

    // ── Navigation ──
    // Arrow-key paging and playlist stepping share one lambda so the
    // throttle + in-flight guard covers every path.
    //
    // Cache hit: synchronous swap, instant.
    // Cache miss: kick an async worker so the UI thread doesn't block
    //   on MuPDF (the bridge mutex would otherwise stall every keystroke
    //   and overlay paint for the ~100-300ms a fresh raster takes). The
    //   page counter and HUD update immediately so the keypress feels
    //   responsive; the bitmap swaps when the worker lands. Held-key
    //   auto-repeat under 90ms is swallowed, and m_pageNavInFlight gates
    //   re-entry until the worker exits.
    auto navPdfPage = [this](int delta) {
        if (!m_isDoc || !m_pdf.isOpen()) return false;
        if (m_pageNavInFlight) return true;   // swallow, another nav is running
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastPageNavMs < 90) return true;
        const int target = m_pageNum + delta;
        if (m_continuousMode) {
            if (target >= 0 && target < m_pageItems.size()) {
                m_pageNum = target;
                m_canvas->centerOn(m_pageItems[target]);
                updateVisiblePageRenders();
                updateHud();
            }
            return true;
        }
        if (target < 0 || target >= m_pdf.pageCount()) return false;
        m_lastPageNavMs = now;
        m_pageNum = target;
        const int bucket = PdfPageCache::bucketFor(m_pdfRenderZoom);

        // Cache-hit fast path: everything stays synchronous.
        QPixmap pix = m_pdfCache.get(m_pageNum, bucket);
        if (!pix.isNull()) {
            m_canvas->displayPixmap(pix);
            loadPageLinks();
            clearFindHighlights();
            clearTextSelection();
            rebuildFindHighlights();
            updateHud();
            schedulePrerender();
            return true;
        }

        // Cache miss: update HUD immediately (so the page counter
        // responds to the keypress) and dispatch the render to a
        // worker thread. The previous bitmap stays on-canvas until
        // the new one is ready -- avoids a flash to black.
        updateHud();
        clearFindHighlights();
        clearTextSelection();
        m_pageNavInFlight = true;
        const quint64 artifactGeneration = m_artifactGeneration;
        const quint64 workerSerial = ++m_pageNavWorkerSerial;
        m_pageNavBusySerial = workerSerial;
        const int   pageToRender = m_pageNum;
        const float zoomToRender = m_pdfRenderZoom;
        struct NavStage { QImage img; int page; };
        auto stage = std::make_shared<NavStage>();
        stage->page = pageToRender;

        auto* worker = Armistice::Worker::create(
            [this, stage, pageToRender, zoomToRender]() {
                stage->img = m_pdf.renderPage(pageToRender, zoomToRender);
            },
            this);
        connect(worker, &Armistice::Worker::finished, this,
                [this, stage, bucket, artifactGeneration, workerSerial]() {
            if (!releasePageNavWorkerSlot(workerSerial)) return;
            commitPageNavigationRender(stage->img, stage->page, bucket,
                                       artifactGeneration);
        });
        worker->start();
        return true;
    };

    if (!m_is3d && (k == Qt::Key_Plus || k == Qt::Key_Equal || k == Qt::Key_Minus)) {
        const double f = k == Qt::Key_Minus ? 1 / 1.2 : 1.2;
        const double next = m_canvas->currentScale() * f;
        if (next >= 0.001 && next <= 128) {
            m_canvas->scale(f, f);
            onCanvasZoomChanged();
        }
        return;
    }
    if (ctrl && k == Qt::Key_G && m_pdf.isOpen()) {
        bool ok = false;
        const int page = QInputDialog::getInt(this, tr("Go to page"), tr("Page number"),
            m_pageNum + 1, 1, m_pdf.pageCount(), 1, &ok);
        if (ok) { m_lastPageNavMs = 0; navPdfPage(page - 1 - m_pageNum); }
        return;
    }
    if ((k == Qt::Key_Home || k == Qt::Key_End) && !ctrl) {
        if (m_pdf.isOpen() && !shift) {
            m_lastPageNavMs = 0;
            navPdfPage((k == Qt::Key_Home ? 0 : m_pdf.pageCount() - 1) - m_pageNum);
        } else if (m_playlist.count()) {
            const auto& list = m_playlist.allPaths();
            if (m_playlist.jumpToFile(k == Qt::Key_Home ? list.first() : list.last())) loadCurrent();
        }
        return;
    }
    if (k == Qt::Key_Right) {
        if (ctrl)       { m_playlist.navigateFolder(1); loadCurrent(); }
        else if (shift) { if (m_playlist.next()) loadCurrent(); }
        else if (!navPdfPage(+1)) { if (m_playlist.next()) loadCurrent(); }
        return;
    }
    if (k == Qt::Key_Left) {
        if (ctrl)       { m_playlist.navigateFolder(-1); loadCurrent(); }
        else if (shift) { if (m_playlist.prev()) loadCurrent(); }
        else if (!navPdfPage(-1)) { if (m_playlist.prev()) loadCurrent(); }
        return;
    }
    if (k == Qt::Key_Up && ctrl) { m_playlist.ascend(); loadCurrent(); return; }
    if (k == Qt::Key_Down && ctrl) { m_playlist.descend(); loadCurrent(); return; }

    // ── Rotation (images only -- not GIF, PDF, text) ──
    if (k == Qt::Key_BracketRight && !m_isGif && !m_isDoc) {
        m_rotation = (m_rotation + 90) % 360;
        applyRotation(); return;
    }
    if (k == Qt::Key_BracketLeft && !m_isGif && !m_isDoc) {
        m_rotation = (m_rotation - 90 + 360) % 360;
        applyRotation(); return;
    }

    // ── 3D controls ──
    if (k == Qt::Key_W && m_is3d) {
        m_modelCanvas->toggleWireframe(); updateHud(); return;
    }
    if (k == Qt::Key_G && m_is3d) {
        m_modelCanvas->toggleGrid(); return;
    }

    // ── Light mode toggle (text/code files only -- not PDF) ──
    if (k == Qt::Key_L && m_isText) {
        m_lightMode = !m_lightMode;
        rememberOption("light", m_lightMode);
        loadCurrent();
        showMsg(m_lightMode ? "LIGHT MODE" : "DARK MODE");
        return;
    }

    // ── Copy ──
    if (k == Qt::Key_C && ctrl) { copyToClipboard(); return; }

    // ── Star Ratings (1-5 set, 0 clear) ──
    if ((k >= Qt::Key_1 && k <= Qt::Key_5 && mod == Qt::NoModifier)
        || (k == Qt::Key_0 && mod == Qt::ControlModifier)) {
        if (event->isAutoRepeat() || m_playlist.current().isEmpty()) return;
        const int stars = k - Qt::Key_0;
        const QFileInfo fi(m_playlist.current());
        if (!m_ratings.loadForDirectory(fi.absoluteFilePath())) {
            showMsg("RATINGS SAVE FAILED");
            return;
        }
        if (m_ratings.getRating(fi.fileName()) == stars) return;
        if (m_confirmedRatingDir != fi.absolutePath()) {
            if (!Armistice::question(this, tr("Save ratings"),
                tr("Allow this tab to write .vitreous_ratings.json in this folder?\n%1")
                .arg(QDir::toNativeSeparators(fi.absolutePath())))) return;
            m_confirmedRatingDir = fi.absolutePath();
        }
        m_ratings.setRating(fi.fileName(), stars);
        if (!m_ratings.save()) showMsg("RATING PENDING // SAVE FAILED");
        else showMsg(stars ? QString("RATED %1").arg(Ratings::starsString(stars)) : QStringLiteral("RATING CLEARED"));
        updateHud();
        return;
    }
    if ((k == Qt::Key_0 || k == Qt::Key_R) && !ctrl && !shift) {
        if (m_continuousMode) {
            const auto at = m_canvas->mapToScene(m_canvas->viewport()->rect().center());
            m_canvas->resetTransform();
            m_canvas->centerOn(at);
            updateVisiblePageRenders();
        } else {
            if (m_rotation) { m_rotation = 0; applyRotation(); }
            m_canvas->resetView();
        }
        return;
    }
    if ((k == Qt::Key_F && !ctrl) || k == Qt::Key_F11) { toggleExpanded(); return; }

    // ── Quick-wins toggles ──
    if (k == Qt::Key_E)                          { toggleExifHud();          return; }
    if (k == Qt::Key_H)                          { toggleHistogram();        return; }

    // ── Daily-driver PDF: find, outline, navigate hits ──
    if (k == Qt::Key_F && ctrl) {
        toggleFindBar();
        return;
    }
    if (k == Qt::Key_O && !ctrl && m_isDoc && m_pdf.isOpen()) {
        toggleOutline();
        return;
    }
    if (k == Qt::Key_F3 && !m_findHits.isEmpty()) {
        if (shift) m_findCurrent = (m_findCurrent - 1 + m_findHits.size()) % m_findHits.size();
        else       m_findCurrent = (m_findCurrent + 1) % m_findHits.size();
        jumpToSearchHit(m_findCurrent);
        return;
    }
    // ── Continuous scroll toggle ──
    if (k == Qt::Key_C && !ctrl && m_isDoc && m_pdf.isOpen()) {
        toggleContinuousMode();
        return;
    }

    // ── Exit compare view before V can begin another comparison ──
    if (m_viewStack->currentIndex() == 1 && (k == Qt::Key_Escape || k == Qt::Key_V)) {
        m_viewStack->setCurrentIndex(0);
        m_compareMode = false;
        showMsg("SINGLE VIEW");
        return;
    }

    // ── Compare mode toggle (V key) ──
    if (k == Qt::Key_V && !ctrl && !shift) {
        if (!m_compareMode) {
            // Enter compare: slot A = current image
            m_compareSlotA = m_canvas->currentPixmap();
            if (m_compareSlotA.isNull()) { showMsg("LOAD IMAGE FIRST"); return; }
            m_compareMode = true;
            showMsg("COMPARE: A SET -- navigate to B, press V again");
        } else {
            // Slot B = current image, show compare
            QPixmap slotB = m_canvas->currentPixmap();
            if (slotB.isNull()) { showMsg("LOAD IMAGE FIRST"); return; }
            QFileInfo fiA(m_playlist.current());
            m_compareView->setLeft(m_compareSlotA, "A");
            m_compareView->setRight(slotB, fiA.fileName());
            m_viewStack->setCurrentIndex(1);
            showMsg("COMPARE MODE -- press V to exit");
            m_compareMode = false;  // reset for next toggle
        }
        return;
    }

    // ── Filmstrip toggle ──
    if (k == Qt::Key_Tab) {
        m_filmstrip->toggle();
        rememberOption("filmstrip", m_filmstrip->isActive());
        if (m_filmstrip->isActive()) {
            // Build path list from playlist for filmstrip
            QStringList paths;
            int saved = m_playlist.index();
            // We need all paths -- use the playlist's internal state
            // For now, re-expand to get the full list
            m_filmstrip->setPlaylist(m_playlist.allPaths(), m_playlist.index());
        }
        return;
    }

    // ── Open ──
    if (k == Qt::Key_F5) { openFileDialog(); return; }

    // ── Close ──
    if (ctrl && k == Qt::Key_W && !event->isAutoRepeat()) { close(); return; }
    if (k == Qt::Key_Escape) {
        if (event->isAutoRepeat()) return;
        // First Esc clears text selection if active
        if (m_canvas && m_canvas->hasSelection()) {
            clearTextSelection();
            return;
        }
        QWidget* host = m_embedded ? window() : this;
        if (host->isFullScreen()) {
            host->showNormal();
            return;
        }
        if (host->isMaximized()) {
            toggleExpanded();
        } else {
            m_escCount++;
            if (m_escCount >= 2) close();
            else QTimer::singleShot(500, this, [this]() { m_escCount = 0; });
        }
        return;
    }

    QMainWindow::keyPressEvent(event);
}

void VitreousWindow::mouseMoveEvent(QMouseEvent* event) {
    QMainWindow::mouseMoveEvent(event);
}

void VitreousWindow::closeEvent(QCloseEvent* event) {
    if (m_embedded) {
        event->ignore();
        emit closeRequested();
        return;
    }
    QMainWindow::closeEvent(event);
}

void VitreousWindow::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_canvas->setDragMode(QGraphicsView::NoDrag);
        m_canvas->setCursor(Qt::ArrowCursor);
        return;
    }
    QMainWindow::keyReleaseEvent(event);
}

// ═══════════════════════════════════════════════════════════════════════
//  EVENTS
// ═══════════════════════════════════════════════════════════════════════

void VitreousWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    repositionOverlays();
    // Guard: viewport collapse detection (matches Python lines 1446-1451)
    if (m_canvas->height() < 50)
        QTimer::singleShot(0, this, &VitreousWindow::enforceMinimumSize);
    if (!m_initialFitDone && !m_canvas->currentPixmap().isNull())
        fitView();
}

void VitreousWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    // Multiple tabs may be shown in one openFiles() turn. Load only the
    // final visible tab, and leave the rest untouched until selected.
    if (m_pendingLoad) QTimer::singleShot(0, this, [this] {
        if (isVisible() && m_pendingLoad) loadCurrent(true);
    });
    // Double-click-to-open path: main() runs VitreousWindow(path) + show(),
    // but the ctor's loadCurrent already called fitView against a zero-ish
    // viewport before show(). Result: the pixmap is fit to ~400x300, then
    // the window grows to the snapped size, leaving the image tiny in the
    // middle. Re-fit once here, deferred so Qt finishes post-show layout
    // before we measure the viewport.
    if (!m_firstShowFitDone) {
        m_firstShowFitDone = true;
        QTimer::singleShot(0, this, [this]() {
            if (!m_canvas || m_canvas->currentPixmap().isNull()) return;
            fitView();
        });
    }
}

void VitreousWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setBrush(Armistice::Theme::BG_VOID);
    if (isMaximized() || m_embedded) {
        // No border when maximized -- eliminates the 1px sliver
        p.setPen(Qt::NoPen);
        p.drawRect(rect());
    } else {
        p.setPen(QPen(Armistice::Theme::BORDER, 1));
        p.drawRect(0, 0, width() - 1, height() - 1);
    }
}

void VitreousWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (m_embedded) return;
    if (event->type() == QEvent::WindowStateChange) {
        auto* wsc = static_cast<QWindowStateChangeEvent*>(event);
        // Trigger restore animation when un-minimizing (matches Python changeEvent)
        if ((wsc->oldState() & Qt::WindowMinimized) && !(windowState() & Qt::WindowMinimized)) {
            setWindowOpacity(0.0);
            auto* fadeIn = new QPropertyAnimation(this, "windowOpacity");
            fadeIn->setDuration(280);
            fadeIn->setStartValue(0.0);
            fadeIn->setEndValue(1.0);
            fadeIn->setEasingCurve(QEasingCurve::OutCubic);
            fadeIn->start(QAbstractAnimation::DeleteWhenStopped);
        }
        // Sync margins to window state (no sliver when maximized)
        if (auto* lay = m_centralContainer->layout()) {
            if (windowState() & Qt::WindowMaximized)
                lay->setContentsMargins(0, 0, 0, 0);
            else
                lay->setContentsMargins(1, 0, 1, 1);
        }
    }
}

void VitreousWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void VitreousWindow::dropEvent(QDropEvent* event) {
    auto urls = event->mimeData()->urls();
    if (m_embedded) {
        QStringList paths;
        for (const auto& url : urls) {
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
                paths.append(url.toLocalFile());
        }
        if (!paths.isEmpty()) {
            emit filesOpenRequested(paths);
            event->acceptProposedAction();
        }
        return;
    }
    if (urls.isEmpty()) return;
    QString path = urls.first().toLocalFile();
    if (!QFileInfo(path).isFile()) return;   // reject directories

    LOG_INFO("dropEvent: path='%s'", qUtf8Printable(path));
    // loadCurrent's drain will wait for any in-flight worker before
    // tearing down m_pdf, so we no longer need a pre-load bail.
    m_playlist.expand(path);
    loadCurrent(/*snapWindow=*/true);
}

#ifdef _WIN32
bool VitreousWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    if (m_embedded) return QMainWindow::nativeEvent(eventType, message, result);
    MSG* msg = static_cast<MSG*>(message);
    if (msg->message == WM_NCHITTEST) {
        // When maximized, no resize at all -- everything is client
        if (isMaximized()) {
            *result = HTCLIENT;
            return true;
        }

        POINT pt = {GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &pt);

        // Use physical pixel dimensions from Win32 for consistent coordinates
        RECT rc;
        GetClientRect(msg->hwnd, &rc);
        int w = rc.right;
        int h = rc.bottom;

        // Title bar height in physical pixels
        // Note: m_titleBar->height() is in logical (Qt) pixels.
        // Win32 coordinates from ScreenToClient are also in logical pixels
        // when the process is Per-Monitor DPI Aware v2 (Qt6 default with
        // PassThrough rounding). So do NOT multiply by DPR.
        int titleH = m_titleBar ? m_titleBar->height() : 35;
        int b = RESIZE_BORDER;  // 6 logical pixels

        // Title bar: Qt handles (buttons, drag)
        if (pt.y < titleH) {
            *result = HTCLIENT;
            return true;
        }

        // Edge detection
        bool left   = pt.x < b;
        bool right  = pt.x >= w - b;
        bool bottom = pt.y >= h - b;

        // Bottom corners
        if (bottom && left)  { *result = HTBOTTOMLEFT;  return true; }
        if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }

        // Edges -- left/right only below title bar + buffer
        if (bottom)                        { *result = HTBOTTOM; return true; }
        if (left  && pt.y > titleH + b)    { *result = HTLEFT;   return true; }
        if (right && pt.y > titleH + b)    { *result = HTRIGHT;  return true; }

        // Everything else: normal client area
        *result = HTCLIENT;
        return true;
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif

// ══════════════════════════════════════════════════════════════════════
// PDF RE-RASTER (Chromium-style sharp-on-zoom)
// ══════════════════════════════════════════════════════════════════════
//
// Problem: when a PDF page is rasterized to a QPixmap once, any subsequent
// view zoom scales that pixmap bilinearly, which blurs text. Chromium
// solves this by re-rasterizing from the PDF engine at the new effective
// resolution whenever the user changes zoom, then swapping the backing
// bitmap and compensating the view transform so visual size is unchanged.
//
// Our pipeline:
//   1. Canvas emits zoomChanged() on every wheel event.
//   2. We kick a 150ms debounce timer -- rapid wheel events coalesce.
//   3. On debounce fire, if the content is a PDF and the effective zoom
//      has drifted >30% (up or down) from m_pdfRenderZoom, we call
//      rerasterPdfAtZoom(newZoom).
//   4. rerasterPdfAtZoom asks MuPDF for a fresh raster at the new scale
//      (capped at 12.0f to prevent OOM on huge pages), then invokes
//      ImageCanvas::swapRerasterPixmap() which replaces the pixmap and
//      scales the view transform by 1/ratio so visual size is preserved.
// ══════════════════════════════════════════════════════════════════════

void VitreousWindow::onCanvasZoomChanged()
{
    // Only bother for documents -- regular images have a fixed native
    // resolution and scaling them is fine.
    if (!m_isDoc || !m_pdf.isOpen()) return;
    m_pdfRerasterTimer->start();   // restart debounce
}

void VitreousWindow::onPdfRerasterDebounced()
{
    if (!m_isDoc || !m_pdf.isOpen() || !m_canvas) return;

    // Continuous mode has its OWN multi-page scene (m_pageItems managed by
    // rebuildContinuousScene / updateVisiblePageRenders). Running the
    // single-page reraster pipeline here would call swapRerasterPixmap
    // on m_pixmapItem (which is not the continuous-mode item set) and
    // setSceneRect to a single-page rect -- trampling the scroll scene.
    // The user-visible symptom was: rapid scroll + ctrl-wheel zoom + scroll
    // again -> hang + crash in a later updateVisiblePageRenders because the
    // scene had been silently corrupted.
    //
    // In continuous mode we route zoom drift through a scene rebuild at the
    // new raster zoom instead.
    if (m_continuousMode) {
        const double viewScale = m_canvas->currentScale();
        if (viewScale < 1.30 && viewScale > 0.77) return;
        rebuildContinuousAtZoom(double(m_continuousZoom) * viewScale);
        return;
    }

    // Effective zoom = (MuPDF raster scale) * (view transform scale).
    // If the user hasn't moved far from the current raster scale we do
    // nothing. Threshold: 30% up or 23% down.
    const double viewScale = m_canvas->currentScale();
    const double effective = m_pdfRenderZoom * viewScale;
    const double drift = effective / m_pdfRenderZoom;
    if (drift < 1.30 && drift > 0.77) return;

    // Cancellation: bump the generation counter so any in-flight worker's
    // result is discarded. Start the new render immediately. The cache
    // path is synchronous so the stacking-guard in rerasterPdfAtZoom
    // is still needed only to prevent simultaneous async workers, which
    // the generation check also handles -- but keeping the flag avoids
    // spawning unnecessary work.
    if (m_pdfRerasterInFlight) {
        // Soft-cancel the result, but keep the worker's busy-slot ownership
        // until its thread really exits. This keeps drainRenderWorkers honest
        // and prevents a second render from hiding an older live MuPDF call.
        ++m_rerasterGen;
        m_pdfRerasterTimer->start();
        return;
    }

    rerasterPdfAtZoom(effective);
}

bool VitreousWindow::drainRenderWorkers(int deadlineMs)
{
    // Page-nav workers also call m_pdf.renderPage() on a worker thread; the
    // drain MUST wait on them too, else ~VitreousWindow destroys m_pdf (fz
    // context) while an arrow-key nav render is still in flight -> UAF
    // (QA-swarm critical).
    if (!m_pdfRerasterInFlight && !m_continuousRenderBusy && !m_pageNavInFlight)
        return true;

    // Cancel the active reraster worker so it skips its finished-body
    // side effects even if MuPDF returns mid-render.
    if (m_activeReraster) m_activeReraster->cancel();

    const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
    const bool unbounded = (deadlineMs < 0);
    LOG_WARN("drainRenderWorkers entered: reraster=%d continuous=%d page=%d "
             "deadline=%s",
             int(m_pdfRerasterInFlight), int(m_continuousRenderBusy),
             m_pageNum, unbounded ? "unbounded" : "soft");

    QElapsedTimer drain; drain.start();
    while (m_pdfRerasterInFlight || m_continuousRenderBusy || m_pageNavInFlight) {
        if (!unbounded && drain.elapsed() >= deadlineMs) break;
        QCoreApplication::processEvents(
            QEventLoop::ExcludeUserInputEvents, 50);

        // For unbounded waits, log a heartbeat every 5s so a hung
        // MuPDF render shows up in the log instead of looking like
        // a silent freeze.
        if (unbounded && (drain.elapsed() % 5000) < 60) {
            LOG_WARN("drainRenderWorkers still waiting at %lld ms "
                     "(reraster=%d continuous=%d page_nav=%d)",
                     drain.elapsed(),
                     int(m_pdfRerasterInFlight),
                     int(m_continuousRenderBusy),
                     int(m_pageNavInFlight));
        }
    }

    const bool ok = !m_pdfRerasterInFlight && !m_continuousRenderBusy &&
                    !m_pageNavInFlight;
    if (ok) {
        LOG_INFO("drainRenderWorkers cleared in %lld ms",
                 QDateTime::currentMSecsSinceEpoch() - t0);
    } else {
        // Only reachable in soft-deadline mode. The caller (currently
        // loadCurrent) accepts the risk -- a stale finished() callback
        // landing after the file switch is a visual glitch, not a UAF,
        // because m_pdf.close()/load() acquire the bridge mutex and
        // wait out the worker.
        LOG_ERR("drainRenderWorkers soft-deadline expired after %lld ms "
                "(reraster=%d continuous=%d page_nav=%d) -- caller proceeds with "
                "stale worker still in flight",
                QDateTime::currentMSecsSinceEpoch() - t0,
                int(m_pdfRerasterInFlight), int(m_continuousRenderBusy),
                int(m_pageNavInFlight));
    }
    return ok;
}

void VitreousWindow::rerasterPdfAtZoom(double targetZoom)
{
    if (!m_pdf.isOpen() || !m_canvas) return;
    if (m_pageNum < 0 || m_pageNum >= m_pdf.pageCount()) return;
    if (m_pdfRerasterInFlight) return;   // guard

    // Cap the raster scale so a ridiculous zoom doesn't allocate gigabytes.
    const double cappedZoom = qBound(0.5, targetZoom, 12.0);
    const int bucket = PdfPageCache::bucketFor(float(cappedZoom));

    // 1) Cache hit path: swap in synchronously, skip the worker.
    QPixmap cached = m_pdfCache.get(m_pageNum, bucket);
    if (!cached.isNull()) {
        const double bucketZoom = PdfPageCache::zoomForBucket(bucket);
        const double ratio = bucketZoom / m_pdfRenderZoom;
        m_canvas->swapRerasterPixmap(cached, ratio);
        m_pdfRenderZoom = float(bucketZoom);
        schedulePrerender();
        return;
    }

    // 2) If a worker is already running, DON'T spawn another one. The
    //    bridge mutex (2026-05-10) makes concurrent renderPage safe,
    //    but two simultaneous reraster workers would still produce one
    //    wasted result (the older one would lose the gen check at the
    //    end). The debounce timer re-triggers after the current worker
    //    finishes — drift check in the finished callback catches it —
    //    so we won't miss the zoom.
    if (m_pdfRerasterInFlight) {
        m_pdfRerasterTimer->start();   // re-arm the debounce
        return;
    }

    // 3) Cache miss, no worker running: kick off async render.
    m_pdfRerasterInFlight = true;
    const quint64 workerSerial = ++m_pdfWorkerSerial;
    m_pdfBusySerial = workerSerial;
    const quint64 artifactGeneration = m_artifactGeneration;
    const quint64 myGen = ++m_rerasterGen;

    // Heap-allocated staging so each worker has its own scratchpad and
    // cannot race with another reraster or prerender worker.
    struct RerasterStage {
        QImage img;
        int    page;
        double zoom;
    };
    auto stage = std::make_shared<RerasterStage>();
    stage->page = m_pageNum;
    stage->zoom = PdfPageCache::zoomForBucket(bucket);

    const int pageToRender = stage->page;
    const float zoomToRender = float(stage->zoom);

    LOG_DEBUG("reraster spawn: page=%d zoom=%.3f gen=%llu",
              pageToRender, double(zoomToRender),
              static_cast<unsigned long long>(myGen));

    m_activeReraster = Armistice::Worker::create(
        [this, stage, pageToRender, zoomToRender]() {
            stage->img = m_pdf.renderPage(pageToRender, zoomToRender);
        },
        this);

    connect(m_activeReraster, &Armistice::Worker::finished, this,
            [this, stage, bucket, myGen, artifactGeneration, workerSerial]() {
        LOG_DEBUG("reraster finished: page=%d gen=%llu curGen=%llu "
                  "null=%d closing=%d curPage=%d",
                  stage->page,
                  static_cast<unsigned long long>(myGen),
                  static_cast<unsigned long long>(m_rerasterGen),
                  int(stage->img.isNull()), int(m_closing), m_pageNum);
        // Only the worker that still owns the busy slot may release it. An
        // older completion can never clear a newer worker's drain guard.
        const bool ownsSlot = releasePdfWorkerSlot(workerSerial);
        if (ownsSlot) m_activeReraster = nullptr;
        if (!ownsSlot) return;

        const bool artifactCurrent =
            acceptsArtifactGeneration(artifactGeneration);
        const bool renderCurrent = (myGen == m_rerasterGen);
        if (!artifactCurrent || !renderCurrent) {
            // A zoom request superseded this raster while it ran. Once the
            // real worker has exited, re-arm the debounce for the live
            // artifact; a file load stops the timer and changes generation.
            if (artifactCurrent && m_pdfRerasterTimer)
                m_pdfRerasterTimer->start();
            return;
        }
        if (stage->page != m_pageNum) return;  // page changed
        if (stage->img.isNull()) return;

        QPixmap newPix = QPixmap::fromImage(stage->img);
        m_pdfCache.put(m_pageNum, bucket, newPix);

        const double ratio = stage->zoom / m_pdfRenderZoom;
        m_canvas->swapRerasterPixmap(newPix, ratio);
        m_pdfRenderZoom = float(stage->zoom);

        // Rebuild text selection highlights at the new zoom scale
        if (m_selectionPage == m_pageNum && !m_selectionQuadsNative.isEmpty())
            rebuildSelectionHighlights();

        if (m_canvas) {
            const double drift = m_canvas->currentScale();
            if (drift < 0.77 || drift > 1.30)
                m_pdfRerasterTimer->start();
        }
        schedulePrerender();
    });

    m_activeReraster->start();
}

void VitreousWindow::schedulePrerender()
{
    if (m_prerenderIdleTimer) m_prerenderIdleTimer->start();
}

void VitreousWindow::prerenderNeighbor()
{
    LOG_DEBUG("prerenderNeighbor fire: pdfOpen=%d reraster=%d continuous=%d "
              "page=%d pages=%d closing=%d",
              int(m_pdf.isOpen()), int(m_pdfRerasterInFlight),
              int(m_continuousRenderBusy), m_pageNum,
              m_pdf.isOpen() ? m_pdf.pageCount() : -1, int(m_closing));
    if (!m_isDoc || !m_pdf.isOpen()) return;
    if (m_pdfRerasterInFlight) return;  // don't race with reraster
    if (m_continuousRenderBusy) return; // don't race with continuous

    const int bucket = PdfPageCache::bucketFor(m_pdfRenderZoom);
    const float renderZoom = PdfPageCache::zoomForBucket(bucket);

    // Pick the closest neighbor not yet cached. Prefer N+1 over N-1 since
    // forward reading is more common.
    int target = -1;
    auto needCache = [&](int pn) {
        return pn >= 0 && pn < m_pdf.pageCount()
            && m_pdfCache.get(pn, bucket).isNull();
    };
    if (needCache(m_pageNum + 1))      target = m_pageNum + 1;
    else if (needCache(m_pageNum - 1)) target = m_pageNum - 1;
    if (target < 0) return;

    // Heap-allocated staging shared between the worker lambda and the
    // finished lambda -- avoids racing on window members with the main
    // reraster path.
    struct PrerenderStage {
        QImage img;
        int    page = -1;
    };
    auto stage = std::make_shared<PrerenderStage>();
    stage->page = target;

    m_pdfRerasterInFlight = true;   // serialize: no reraster while prerender runs
    const quint64 workerSerial = ++m_pdfWorkerSerial;
    m_pdfBusySerial = workerSerial;
    const quint64 artifactGeneration = m_artifactGeneration;
    LOG_DEBUG("prerender spawn: page=%d zoom=%.3f", target, double(renderZoom));

    auto *worker = Armistice::Worker::create(
        [this, stage, renderZoom]() {
            stage->img = m_pdf.renderPage(stage->page, renderZoom);
        },
        this);

    connect(worker, &Armistice::Worker::finished, this,
            [this, stage, bucket, artifactGeneration, workerSerial]() {
        if (!releasePdfWorkerSlot(workerSerial)) return;
        LOG_DEBUG("prerender finished: page=%d null=%d closing=%d",
                  stage->page, int(stage->img.isNull()), int(m_closing));
        if (!acceptsArtifactGeneration(artifactGeneration) ||
            !m_isDoc || !m_pdf.isOpen()) return;
        if (!stage->img.isNull() && stage->page >= 0) {
            m_pdfCache.put(stage->page, bucket,
                           QPixmap::fromImage(stage->img));
        }
        // Run again in case both neighbors were missing
        if (m_prerenderIdleTimer)
            m_prerenderIdleTimer->start();
    });

    worker->start();
}

// ══════════════════════════════════════════════════════════════════════
// QUICK-WINS BUNDLE
// ══════════════════════════════════════════════════════════════════════

// ── QW1: EXIF HUD ────────────────────────────────────────────────────

void VitreousWindow::buildExifHudContent()
{
    if (!m_exifHud) return;

    const QString path = m_playlist.current();
    QFileInfo fi(path);
    if (!fi.exists()) {
        m_exifHud->setText("NO FILE");
        m_exifHud->adjustSize();
        return;
    }

    const QString extension = fi.suffix().toLower();
    const bool isHeif = extension == QStringLiteral("heif") || extension == QStringLiteral("heic");
    QImageReader reader;
    QString format;
    QSize sz;
    if (isHeif) {
        format = extension.toUpper();
        if (property("vitreousArtifactState").toString() == QStringLiteral("ready"))
            sz = m_canvas->currentPixmap().size();
    } else {
        reader.setFileName(path);
        sz = reader.size();
        format = QString::fromLatin1(reader.format()).toUpper();
    }
    QString html = QString(
        "<div style='font-family: JetBrains Mono, Consolas, monospace; "
        "font-size: 11px; color: #D1C4D1; line-height: 150%%;'>"
        "<p style='color: %1; font-size: 11px; font-weight: bold; "
        "letter-spacing: 3px; margin: 0 0 8px 0;'>:: METADATA ::</p>")
        .arg(Armistice::toHex(Armistice::Palette::OPHANIM));

    auto row = [](const QString& key, const QString& val) {
        return QString("<tr><td style='color:#787178; padding-right:16px;'>%1</td>"
                       "<td style='color:#D1C4D1;'>%2</td></tr>")
            .arg(key, val.toHtmlEscaped());
    };

    html += "<table cellspacing='0' cellpadding='2'>";
    html += row("FILE",   fi.fileName());
    html += row("FORMAT", format);
    if (sz.isValid())
        html += row("DIMS", QString("%1 x %2").arg(sz.width()).arg(sz.height()));
    const qint64 sizeBytes = fi.size();
    QString sizeStr;
    if (sizeBytes >= 1024LL * 1024)
        sizeStr = QString("%1 MB").arg(sizeBytes / (1024.0 * 1024.0), 0, 'f', 2);
    else if (sizeBytes >= 1024)
        sizeStr = QString("%1 KB").arg(sizeBytes / 1024.0, 0, 'f', 1);
    else
        sizeStr = QString("%1 B").arg(sizeBytes);
    html += row("SIZE", sizeStr);
    html += row("MTIME", fi.lastModified().toString("yyyy-MM-dd hh:mm:ss"));

    // Text metadata (EXIF/XMP/tEXt) -- whatever the plugin exposes.
    // JPEG plugin gives some EXIF tags, PNG gives tEXt chunks.
    const QStringList keys = isHeif ? QStringList() : reader.textKeys();
    if (!keys.isEmpty()) {
        html += "<tr><td colspan='2' style='padding: 6px 0;'></td></tr>";
        for (const QString& key : keys) {
            QString val = reader.text(key);
            if (val.isEmpty()) continue;
            if (val.size() > 64) val = val.left(61) + "...";
            html += row(key.toUpper(), val);
        }
    } else {
        html += "<tr><td colspan='2' style='padding: 6px 0;'></td></tr>";
        html += row("EXIF", isHeif ? QStringLiteral("(unavailable)") : QStringLiteral("(none exposed by plugin)"));
    }
    html += "</table></div>";

    m_exifHud->setText(html);
    m_exifHud->adjustSize();
}

void VitreousWindow::toggleExifHud()
{
    if (!m_exifHud) {
        m_exifHud = new QLabel(this);
        m_exifHud->setTextFormat(Qt::RichText);
        m_exifHud->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_exifHud->setStyleSheet(
            "QLabel { background: rgba(8,6,8,235); "
            "padding: 16px 22px; "
            "border: 1px solid rgba(255,255,255,20); border-radius: 3px; }");
        m_exifHud->hide();
    }
    if (m_exifHud->isVisible()) {
        m_exifHud->hide();
        return;
    }
    buildExifHudContent();       // sizes label via adjustSize()
    repositionOverlays();        // places at top-right w/ 20px padding
    m_exifHud->show();
    m_exifHud->raise();
}

// ── QW3: RGB Histogram ──────────────────────────────────────────────

void VitreousWindow::buildHistogramPixmap()
{
    if (!m_histogramOverlay) return;

    QImage img = m_canvas->currentPixmap().toImage();
    if (img.isNull()) {
        m_histogramOverlay->setText("NO IMAGE");
        m_histogramOverlay->adjustSize();
        return;
    }

    // Downsample for speed on huge images (8k+ photos are slow to loop)
    const int SAMPLE_MAX = 1024;
    if (img.width() > SAMPLE_MAX || img.height() > SAMPLE_MAX) {
        img = img.scaled(SAMPLE_MAX, SAMPLE_MAX,
                         Qt::KeepAspectRatio, Qt::FastTransformation);
    }
    img = img.convertToFormat(QImage::Format_RGB888);

    // Compute 256-bin histogram per channel
    quint64 histR[256] = {0}, histG[256] = {0}, histB[256] = {0};
    const int w = img.width(), h = img.height();
    for (int y = 0; y < h; y++) {
        const uchar* line = img.constScanLine(y);
        for (int x = 0; x < w; x++) {
            histR[line[x*3 + 0]]++;
            histG[line[x*3 + 1]]++;
            histB[line[x*3 + 2]]++;
        }
    }
    quint64 maxBin = 1;
    for (int i = 0; i < 256; i++) {
        if (histR[i] > maxBin) maxBin = histR[i];
        if (histG[i] > maxBin) maxBin = histG[i];
        if (histB[i] > maxBin) maxBin = histB[i];
    }
    // Log-scale for visibility
    auto normLog = [&](quint64 v) -> double {
        if (v == 0) return 0.0;
        return std::log1p(double(v)) / std::log1p(double(maxBin));
    };

    // Render to a pixmap: 256 wide, 100 tall + padding
    const int PAD = 16;
    const int GRAPH_W = 256;
    const int GRAPH_H = 100;
    const int TITLE_H = 22;
    const int PW = GRAPH_W + PAD * 2;
    const int PH = GRAPH_H + TITLE_H + PAD * 2;

    QPixmap pix(PW, PH);
    pix.fill(QColor(8, 6, 8, 235));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Border
    p.setPen(QPen(QColor(255, 255, 255, 20), 1));
    p.drawRect(0, 0, PW - 1, PH - 1);

    // Title
    QFont tf("Inter");
    tf.setPixelSize(11);
    tf.setBold(true);
    tf.setLetterSpacing(QFont::AbsoluteSpacing, 2.5);
    p.setFont(tf);
    p.setPen(Armistice::Palette::OPHANIM);
    p.drawText(PAD, PAD + 12, ":: RGB HISTOGRAM ::");

    // Graph area origin
    const int gx = PAD;
    const int gy = PAD + TITLE_H;

    // Axes baseline
    p.setPen(QColor(120, 113, 120, 80));
    p.drawLine(gx, gy + GRAPH_H, gx + GRAPH_W, gy + GRAPH_H);

    // Draw each channel as a filled curve with 25% alpha, stroke at 80%
    auto drawChannel = [&](const quint64* hist, const QColor& baseColor) {
        QPolygonF poly;
        poly << QPointF(gx, gy + GRAPH_H);
        for (int i = 0; i < 256; i++) {
            double n = normLog(hist[i]);
            poly << QPointF(gx + i, gy + GRAPH_H - n * GRAPH_H);
        }
        poly << QPointF(gx + 255, gy + GRAPH_H);
        QColor fill = baseColor; fill.setAlpha(64);
        p.setBrush(fill);
        QColor stroke = baseColor; stroke.setAlpha(200);
        p.setPen(QPen(stroke, 1));
        p.drawPolygon(poly);
    };
    drawChannel(histR, QColor(230, 90, 90));
    drawChannel(histG, QColor(90, 200, 120));
    drawChannel(histB, QColor(100, 140, 230));

    p.end();

    m_histogramOverlay->setPixmap(pix);
    m_histogramOverlay->adjustSize();
}

void VitreousWindow::toggleHistogram()
{
    if (!m_histogramOverlay) {
        m_histogramOverlay = new QLabel(this);
        m_histogramOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
        // Background/border baked into the painted pixmap — keep label
        // transparent so the pixmap edge is the visible frame.
        m_histogramOverlay->setStyleSheet("QLabel { background: transparent; }");
        m_histogramOverlay->hide();
    }
    if (m_histogramOverlay->isVisible()) {
        m_histogramOverlay->hide();
        return;
    }
    buildHistogramPixmap();      // sizes label via adjustSize()
    repositionOverlays();        // floats at lower-right, 20px / 60px padding
    m_histogramOverlay->show();
    m_histogramOverlay->raise();
}

// (Presentation mode removed -- Qt has a long-standing bug where
// restoreOverrideCursor / Qt::BlankCursor leaves the screen darkened
// after exiting full-screen. Same issue existed in the PyQt6 edition.
// [F] / [F11] already give a clean fullscreen toggle, which is enough.)

// ══════════════════════════════════════════════════════════════════════
// DAILY-DRIVER: Text selection
// ══════════════════════════════════════════════════════════════════════

void VitreousWindow::onTextSelectionDrag(const QPointF& startScene, const QPointF& endScene)
{
    if (!m_canvas || !m_canvas->scene()) return;
    if (!m_isDoc || !m_pdf.isOpen()) return;
    if (m_continuousMode) {
        showMsg("TEXT SELECTION // SINGLE-PAGE MODE [C]");
        return;
    }
    const double z = m_pdfRenderZoom;
    QPointF a(startScene.x() / z, startScene.y() / z);
    QPointF b(endScene.x()   / z, endScene.y()   / z);
    PdfTextSelection sel = m_pdf.selectText(m_pageNum, a, b, 0);
    if (sel.quads.isEmpty()) {
        clearTextSelection();
        return;
    }
    m_selectionQuadsNative = sel.quads;
    m_selectionText = sel.text;
    m_selectionPage = m_pageNum;
    rebuildSelectionHighlights();
}

void VitreousWindow::onTextSelectionWord(const QPointF& scenePoint)
{
    if (!m_canvas) return;
    // Double-click on viewport background (outside the page/image bounds)
    // always toggles expand, regardless of file type.
    QRectF contentRect = m_canvas->scene()
        ? m_canvas->scene()->itemsBoundingRect() : QRectF();
    if (!contentRect.contains(scenePoint)) {
        toggleExpanded();
        return;
    }

    // On a document, try word-select; on an image, expand.
    if (!m_isDoc || !m_pdf.isOpen()) {
        toggleExpanded();
        return;
    }
    if (m_continuousMode) {
        showMsg("TEXT SELECTION // SINGLE-PAGE MODE [C]");
        return;
    }

    const double z = m_pdfRenderZoom;
    QPointF native(scenePoint.x() / z, scenePoint.y() / z);
    PdfTextSelection sel = m_pdf.selectText(m_pageNum, native, native, 1);
    if (sel.quads.isEmpty()) return;   // no text under cursor — do nothing
    m_selectionQuadsNative = sel.quads;
    m_selectionText = sel.text;
    m_selectionPage = m_pageNum;
    rebuildSelectionHighlights();
}

void VitreousWindow::clearTextSelection()
{
    m_selectionQuadsNative.clear();
    m_selectionText.clear();
    m_selectionPage = -1;
    if (m_canvas) m_canvas->clearSelection();
}

void VitreousWindow::rebuildSelectionHighlights()
{
    if (m_selectionQuadsNative.isEmpty() || !m_canvas) return;
    const double z = m_pdfRenderZoom;
    QVector<QPolygonF> sceneQuads;
    sceneQuads.reserve(m_selectionQuadsNative.size());
    for (const QPolygonF& nativeQuad : m_selectionQuadsNative) {
        QPolygonF sceneQuad;
        for (const QPointF& pt : nativeQuad)
            sceneQuad << QPointF(pt.x() * z, pt.y() * z);
        sceneQuads.append(sceneQuad);
    }
    m_canvas->showSelectionQuads(sceneQuads);
}

// ══════════════════════════════════════════════════════════════════════
// DAILY-DRIVER: Find-in-page, hyperlinks, outline/TOC
// ══════════════════════════════════════════════════════════════════════

// ── Find bar ────────────────────────────────────────────────────────

void VitreousWindow::toggleFindBar()
{
    if (!m_isDoc || !m_pdf.isOpen()) {
        showMsg("FIND: open a PDF first");
        return;
    }

    if (!m_findBar) {
        m_findBar = new QWidget(this);
        m_findBar->setStyleSheet(
            "QWidget { background: rgba(8,6,8,235); "
            "border: 1px solid rgba(255,255,255,20); }");
        auto *lay = new QHBoxLayout(m_findBar);
        lay->setContentsMargins(12, 8, 12, 8);
        lay->setSpacing(10);

        auto *label = new QLabel("FIND", m_findBar);
        label->setStyleSheet(
            "color: #E6C25A; font-family: 'JetBrains Mono', 'Consolas', monospace; "
            "font-weight: bold; letter-spacing: 2px; padding: 0 8px 0 0;");
        lay->addWidget(label);

        m_findInput = new QLineEdit(m_findBar);
        m_findInput->setObjectName(QStringLiteral("vitreousFindInput"));
        m_findInput->setMinimumWidth(300);
        m_findInput->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_findInput, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
            if (m_hotkeyOverlay->isVisible()) return;
            auto* menu = m_findInput->createStandardContextMenu();
            menu->setStyleSheet(contextMenuCss());
            connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
            menu->popup(m_findInput->mapToGlobal(position));
        });
        m_findInput->setStyleSheet(
            "QLineEdit { background: #050404; color: #D1C4D1; "
            "border: 1px solid #787178; padding: 6px 10px; "
            "font-family: 'JetBrains Mono', 'Consolas', monospace; font-size: 12px; }"
            "QLineEdit:focus { border: 1px solid #E6C25A; }");
        connect(m_findInput, &QLineEdit::returnPressed,
                this, &VitreousWindow::runFind);
        lay->addWidget(m_findInput, 1);

        m_findStatus = new QLabel(m_findBar);
        m_findStatus->setStyleSheet(
            "color: #787178; font-family: 'JetBrains Mono', 'Consolas', monospace; "
            "font-size: 11px; padding: 0 8px;");
        lay->addWidget(m_findStatus);

        auto *btnClose = new QPushButton("\u2716", m_findBar);
        btnClose->setStyleSheet(
            "QPushButton { color: #E67E5A; background: transparent; "
            "border: none; font-size: 14px; padding: 4px 8px; }"
            "QPushButton:hover { color: #FF1106; }");
        btnClose->setFixedSize(28, 28);
        connect(btnClose, &QPushButton::clicked, this, [this]() {
            m_findBar->hide();
            clearFindHighlights();
            clearTextSelection();
            m_canvas->setFocus();
        });
        lay->addWidget(btnClose);

        m_findBar->hide();
    }

    if (m_findBar->isVisible()) {
        m_findBar->hide();
        clearFindHighlights();
        m_canvas->setFocus();
    } else {
        // Position the find bar at the top of the view, below the title bar.
        m_findBar->adjustSize();
        int w = qMin(m_findBar->sizeHint().width() + 40, width() - 40);
        m_findBar->resize(w, m_findBar->sizeHint().height());
        const int readerTop = m_viewStack ? m_viewStack->geometry().top() : 40;
        m_findBar->move((width() - w) / 2, readerTop + 10);
        m_findBar->raise();
        m_findBar->show();
        m_findInput->setFocus();
        m_findInput->selectAll();
    }
}

void VitreousWindow::runFind()
{
    if (!m_isDoc || !m_pdf.isOpen()) return;
    const QString needle = m_findInput ? m_findInput->text().trimmed() : QString();
    clearFindHighlights();
    if (needle.isEmpty()) {
        m_findHits.clear();
        m_findCurrent = -1;
        if (m_findStatus) m_findStatus->setText("");
        return;
    }

    m_findHits = m_pdf.search(needle, 1024);
    m_findCurrent = m_findHits.isEmpty() ? -1 : 0;

    if (m_findStatus) {
        m_findStatus->setText(
            m_findHits.isEmpty()
                ? QString("NO MATCH")
                : QString("%1 / %2  (F3)").arg(1).arg(m_findHits.size()));
    }

    if (!m_findHits.isEmpty())
        jumpToSearchHit(0);
}

void VitreousWindow::jumpToSearchHit(int index)
{
    if (index < 0 || index >= m_findHits.size()) return;
    const PdfSearchHit& hit = m_findHits[index];

    // Jump to target page if different
    if (hit.page != m_pageNum) {
        m_pageNum = hit.page;
        QImage img = m_pdf.renderPage(m_pageNum, m_pdfRenderZoom);
        if (!img.isNull())
            m_canvas->displayPixmap(QPixmap::fromImage(img));
        loadPageLinks();
        updateHud();
    }

    // Rebuild highlight overlay for the new current page
    rebuildFindHighlights();

    // Center view on the hit (in scene coords)
    QRectF hitScene(hit.rect.x() * m_pdfRenderZoom,
                    hit.rect.y() * m_pdfRenderZoom,
                    hit.rect.width()  * m_pdfRenderZoom,
                    hit.rect.height() * m_pdfRenderZoom);
    m_canvas->centerOn(hitScene.center());

    if (m_findStatus) {
        m_findStatus->setText(
            QString("%1 / %2  (F3)").arg(index + 1).arg(m_findHits.size()));
    }
}

void VitreousWindow::clearFindHighlights()
{
    for (QGraphicsRectItem* item : m_findHighlightItems) {
        if (m_canvas->scene()) m_canvas->scene()->removeItem(item);
        delete item;
    }
    m_findHighlightItems.clear();
}

void VitreousWindow::rebuildFindHighlights()
{
    clearFindHighlights();
    if (!m_canvas->scene()) return;

    const QColor fill(230, 194, 90, 90);  // OPHANIM with 35% alpha
    const QColor outline(230, 194, 90, 220);
    QPen pen(outline, 0);
    pen.setCosmetic(true);

    for (const PdfSearchHit& hit : m_findHits) {
        if (hit.page != m_pageNum) continue;
        QRectF sceneRect(hit.rect.x() * m_pdfRenderZoom,
                         hit.rect.y() * m_pdfRenderZoom,
                         hit.rect.width()  * m_pdfRenderZoom,
                         hit.rect.height() * m_pdfRenderZoom);
        auto* item = m_canvas->scene()->addRect(sceneRect, pen, QBrush(fill));
        item->setZValue(1000);
        m_findHighlightItems.append(item);
    }
}

// ── Outline (TOC) sidebar ────────────────────────────────────────────

void VitreousWindow::toggleOutline()
{
    if (!m_outlinePanel) {
        m_outlinePanel = new QWidget(this);
        m_outlinePanel->setStyleSheet(
            "QWidget#outlinePanel { background: rgba(8,6,8,235); "
            "border-right: 1px solid rgba(255,255,255,20); }");
        m_outlinePanel->setObjectName("outlinePanel");

        auto *lay = new QVBoxLayout(m_outlinePanel);
        lay->setContentsMargins(14, 14, 14, 14);
        lay->setSpacing(8);

        auto *title = new QLabel(":: OUTLINE ::", m_outlinePanel);
        title->setStyleSheet(
            "color: #E6C25A; font-family: 'Inter', sans-serif; "
            "font-size: 11px; font-weight: bold; letter-spacing: 3px; "
            "padding: 4px 0;");
        lay->addWidget(title);

        m_outlineTree = new QTreeWidget(m_outlinePanel);
        m_outlineTree->setHeaderHidden(true);
        m_outlineTree->setStyleSheet(
            "QTreeWidget { background: transparent; color: #D1C4D1; "
            "border: none; font-family: 'Inter', sans-serif; "
            "font-size: 11px; outline: 0; }"
            "QTreeWidget::item { padding: 4px 2px; }"
            "QTreeWidget::item:selected { background: rgba(230,194,90,60); "
            "color: #E6C25A; }"
            "QTreeWidget::item:hover { background: rgba(255,255,255,12); }");
        connect(m_outlineTree, &QTreeWidget::itemActivated,
                this, &VitreousWindow::onOutlineItemActivated);
        connect(m_outlineTree, &QTreeWidget::itemClicked,
                this, &VitreousWindow::onOutlineItemActivated);
        lay->addWidget(m_outlineTree, 1);

        m_outlinePanel->hide();
    }

    if (m_outlinePanel->isVisible()) {
        m_outlinePanel->hide();
        return;
    }

    // Load the outline tree from MuPDF (cached per toggle-on).
    m_outlineTree->clear();
    const QList<PdfOutlineEntry> entries = m_pdf.outline();
    if (entries.isEmpty()) {
        auto* empty = new QTreeWidgetItem(m_outlineTree);
        empty->setText(0, "(no outline in this PDF)");
        empty->setForeground(0, QColor("#787178"));
    } else {
        populateOutlineTree(nullptr, entries);
        m_outlineTree->expandToDepth(1);
    }

    const int panelW = 320;
    const int readerTop = m_viewStack ? m_viewStack->geometry().top() : 50;
    m_outlinePanel->setGeometry(0, readerTop, panelW, qMax(80, height() - readerTop - 30));
    m_outlinePanel->raise();
    m_outlinePanel->show();
}

void VitreousWindow::populateOutlineTree(QTreeWidgetItem* parent,
                                         const QList<PdfOutlineEntry>& entries)
{
    for (const PdfOutlineEntry& e : entries) {
        QTreeWidgetItem* item = parent
            ? new QTreeWidgetItem(parent)
            : new QTreeWidgetItem(m_outlineTree);
        QString label = e.title;
        if (e.page >= 0) label += QString("   (p%1)").arg(e.page + 1);
        item->setText(0, label);
        item->setData(0, Qt::UserRole, e.page);
        if (!e.children.isEmpty())
            populateOutlineTree(item, e.children);
    }
}

void VitreousWindow::onOutlineItemActivated(QTreeWidgetItem* item, int /*col*/)
{
    if (!item) return;
    const int target = item->data(0, Qt::UserRole).toInt();
    if (target < 0 || target >= m_pdf.pageCount()) return;
    m_pageNum = target;
    QImage img = m_pdf.renderPage(m_pageNum, m_pdfRenderZoom);
    if (!img.isNull())
        m_canvas->displayPixmap(QPixmap::fromImage(img));
    loadPageLinks();
    updateHud();
}

// ── Clickable hyperlinks ─────────────────────────────────────────────

void VitreousWindow::loadPageLinks()
{
    m_currentPageLinks.clear();
    if (m_isDoc && m_pdf.isOpen())
        m_currentPageLinks = m_pdf.links(m_pageNum);
}

bool VitreousWindow::maybeFollowLinkClick(const QPointF& scenePt)
{
    if (!m_isDoc || !m_pdf.isOpen()) return false;
    if (m_currentPageLinks.isEmpty()) return false;

    // Convert scene point to native page points (inverse of the
    // current raster zoom).
    const double nx = scenePt.x() / double(m_pdfRenderZoom);
    const double ny = scenePt.y() / double(m_pdfRenderZoom);

    for (const PdfLink& lk : m_currentPageLinks) {
        if (lk.rect.contains(nx, ny)) {
            if (!lk.uri.isEmpty()) {
                const VitreousExternalLinks::Result launch =
                    VitreousExternalLinks::open(
                        lk.uri,
                        [](const QUrl& url) {
                            return QDesktopServices::openUrl(url);
                        });
                if (launch.status == VitreousExternalLinks::Status::Opened)
                    showMsg("OPENED: " + launch.url.toDisplayString());
                else if (launch.status
                         == VitreousExternalLinks::Status::Rejected)
                    showMsg("LINK BLOCKED // HTTP(S) ONLY");
                else
                    showMsg("LINK OPEN FAILED");
            } else if (lk.page >= 0 && lk.page < m_pdf.pageCount()) {
                m_pageNum = lk.page;
                QImage img = m_pdf.renderPage(m_pageNum, m_pdfRenderZoom);
                if (!img.isNull())
                    m_canvas->displayPixmap(QPixmap::fromImage(img));
                loadPageLinks();
                updateHud();
            }
            return true;
        }
    }
    return false;
}

// ══════════════════════════════════════════════════════════════════════
// CONTINUOUS SCROLL MODE (press C to toggle on a loaded PDF)
// ══════════════════════════════════════════════════════════════════════
//
// Stacks all pages vertically in the scene. Pages are initialized with
// gray placeholder pixmaps at their correct native size; when a page
// scrolls into the viewport, we render it at the current zoom and swap
// the placeholder for the real raster. Cache-first, worker-async. Exit
// tears down the multi-page scene and returns to single-page mode.
// ══════════════════════════════════════════════════════════════════════

void VitreousWindow::toggleContinuousMode()
{
    if (m_continuousMode) exitContinuousMode();
    else                  enterContinuousMode();
    m_preferContinuous = m_continuousMode;
    rememberOption("continuous", m_continuousMode);
}

void VitreousWindow::enterContinuousMode()
{
    if (!m_isDoc || !m_pdf.isOpen()) return;
    const int n = m_pdf.pageCount();
    if (n <= 0) return;
    LOG_INFO("enterContinuousMode: pages=%d zoom=%.3f", n, double(m_pdfRenderZoom));

    // Query all page sizes up front (cheap -- MuPDF just reads the MediaBox).
    m_pageSizes.clear();
    m_pageSizes.reserve(n);
    for (int i = 0; i < n; ++i) {
        QSizeF sz = m_pdf.pageSize(i);
        if (!sz.isValid() || sz.isEmpty())
            sz = QSizeF(612, 792);   // US Letter fallback
        m_pageSizes.append(sz);
    }

    clearTextSelection();
    m_continuousZoom = m_pdfRenderZoom;
    m_continuousMode = true;
    m_canvas->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    rebuildContinuousScene();
    updateVisiblePageRenders();
    updateLegend();
    m_legend->adjustSize();
    repositionOverlays();
    showMsg("CONTINUOUS SCROLL // TEXT SELECT: SINGLE-PAGE ONLY [C]");
}

void VitreousWindow::exitContinuousMode(bool restoreSinglePage)
{
    LOG_DEBUG("exitContinuousMode: gen=%llu restore=%d",
              static_cast<unsigned long long>(m_continuousGen),
              int(restoreSinglePage));
    clearTextSelection();
    m_continuousMode = false;
    ++m_continuousGen;   // invalidate any in-flight worker
    m_canvas->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pageItems.clear();      // owned by the scene
    m_pageRendered.clear();
    m_pageSizes.clear();
    m_placeholder = {};
    updateLegend();
    m_legend->adjustSize();
    repositionOverlays();

    // Clear scene and re-display the single current page. detachPixmapItem
    // first -- clear() is about to delete whatever m_pixmapItem pointed to
    // (either the original single-page item or a continuous-mode page
    // placeholder). displayPixmap below lazy-recreates the single-page item.
    if (m_canvas->scene()) {
        m_canvas->detachPixmapItem();
        m_canvas->scene()->clear();
    }

    if (restoreSinglePage
        && m_pdf.isOpen() && m_pageNum >= 0 && m_pageNum < m_pdf.pageCount()) {
        const int bucket = PdfPageCache::bucketFor(m_pdfRenderZoom);
        QPixmap pix = m_pdfCache.get(m_pageNum, bucket);
        if (pix.isNull()) {
            QImage img = m_pdf.renderPage(m_pageNum, m_pdfRenderZoom);
            if (!img.isNull()) {
                pix = QPixmap::fromImage(img);
                m_pdfCache.put(m_pageNum, bucket, pix);
            }
        }
        if (!pix.isNull()) m_canvas->displayPixmap(pix);
        showMsg("SINGLE PAGE");
    }
}

QPixmap VitreousWindow::placeholderFor(const QSize&)
{
    // A transformed pixel preserves page geometry without allocating a page.
    if (m_placeholder.isNull()) {
        m_placeholder = QPixmap(1, 1);
        m_placeholder.fill(Armistice::Theme::BG_VOID);
    }
    return m_placeholder;
}

void VitreousWindow::rebuildContinuousScene()
{
    QGraphicsScene* sc = m_canvas->scene();
    if (!sc) return;
    LOG_DEBUG("rebuildContinuousScene: %d pages at zoom=%.3f",
              m_pageSizes.size(), double(m_continuousZoom));
    // Clear tracked items BEFORE scene->clear() so the canvas doesn't
    // try to removeItem on already-deleted pointers.
    m_canvas->clearSelection();
    // Tell ImageCanvas to drop its m_pixmapItem pointer BEFORE we clear
    // the scene. The item gets deleted by clear(), and drawForeground
    // / fitView / displayPixmap all dereference m_pixmapItem without
    // knowing it's dead. Detach nulls the pointer safely.
    m_canvas->detachPixmapItem();
    sc->clear();
    m_pageItems.clear();
    m_pageRendered.clear();

    constexpr int PAGE_GAP = 20;
    double cy = 0;
    double maxW = 0;
    const int n = m_pageSizes.size();

    for (int i = 0; i < n; ++i) {
        const QSizeF natSize = m_pageSizes[i];
        const QSize pxSize(int(std::ceil(natSize.width()  * m_continuousZoom)),
                           int(std::ceil(natSize.height() * m_continuousZoom)));
        if (pxSize.width() > maxW) maxW = pxSize.width();

        QGraphicsPixmapItem* item = sc->addPixmap(placeholderFor(pxSize));
        item->setTransform(QTransform::fromScale(pxSize.width(), pxSize.height()));
        item->setTransformationMode(Qt::SmoothTransformation);
        item->setPos(0, cy);
        item->setData(0, i);   // page index
        m_pageItems.append(item);
        m_pageRendered.append(false);

        cy += pxSize.height() + PAGE_GAP;
    }

    // Center pages horizontally by shifting each so its left edge is
    // centered under the widest page.
    for (int i = 0; i < n; ++i) {
        const QSizeF natSize = m_pageSizes[i];
        const double w = natSize.width() * m_continuousZoom;
        m_pageItems[i]->setX((maxW - w) / 2.0);
    }

    sc->setSceneRect(0, 0, maxW, cy);
    m_canvas->resetTransform();

    // Scroll to top
    m_canvas->verticalScrollBar()->setValue(0);
}

void VitreousWindow::rebuildContinuousAtZoom(double targetZoom)
{
    if (!m_continuousMode || !m_pdf.isOpen() || !m_canvas) return;

    // Clamp so a runaway zoom doesn't allocate gigabytes of placeholder
    // pixmaps. Same cap as the single-page reraster path.
    const double cappedZoom = qBound(0.5, targetZoom, 12.0);
    if (std::abs(cappedZoom - double(m_continuousZoom)) < 1e-3) return;

    // Preserve the user's scroll position as a fraction of the total scene
    // height so the same logical content stays under the viewport after
    // the rebuild at a different raster size.
    QScrollBar* vsb = m_canvas->verticalScrollBar();
    const double oldMax = vsb ? double(vsb->maximum()) : 0.0;
    const double scrollFrac = (oldMax > 0.0 && vsb)
        ? double(vsb->value()) / oldMax : 0.0;

    // Invalidate any in-flight continuous render -- its finished callback
    // will see gen != m_continuousGen and bail before touching the rebuilt
    // scene's items.
    //
    // Do NOT clear m_continuousRenderBusy here. The bridge mutex
    // (2026-05-10) makes a concurrent renderPage call from another
    // worker thread structurally safe, but spawning one would still
    // waste a render against the about-to-be-rebuilt scene. Leaving
    // busy=true keeps updateVisiblePageRenders (called below) from
    // doing that wasted work. The old worker's finished callback
    // clears the flag when the thread actually exits, and its
    // stale-gen path re-enters updateVisiblePageRenders to kick the
    // first render against the new scene.
    ++m_continuousGen;
    LOG_DEBUG("rebuildContinuousAtZoom: busy=%d gen bumped to %llu",
              int(m_continuousRenderBusy),
              static_cast<unsigned long long>(m_continuousGen));

    // Keep m_pdfRenderZoom in sync so non-continuous code paths (link
    // hit-tests, word-select in PDFs) read the right scale if the user
    // flips out of continuous mode.
    m_continuousZoom  = float(cappedZoom);
    m_pdfRenderZoom   = float(cappedZoom);

    // Reset the view transform so rebuilt pages render at native 1:1 raster
    // scale; the effective zoom is now baked into the pixmap sizes themselves.
    m_canvas->resetTransform();

    rebuildContinuousScene();

    // Restore scroll position proportionally in the new scene.
    if (vsb && vsb->maximum() > 0) {
        vsb->setValue(int(scrollFrac * double(vsb->maximum())));
    }

    updateVisiblePageRenders();
}

void VitreousWindow::updateVisiblePageRenders()
{
    if (!m_continuousMode || !m_pdf.isOpen()) return;
    if (m_continuousRenderBusy) return;   // one worker at a time
    QGraphicsScene* sc = m_canvas->scene();
    if (!sc) return;

    // Viewport rect in scene coords, with over-scan so pages just
    // off-screen start rendering before the user sees them.
    QRectF vis = m_canvas->mapToScene(m_canvas->viewport()->rect())
                    .boundingRect();
    vis.adjust(0, -vis.height() * 0.3, 0, vis.height() * 0.3);

    const auto visibleCenter = vis.center().y();
    for (int i = 0; i < m_pageItems.size(); ++i) {
        auto* item = m_pageItems[i];
        const auto bounds = item->sceneBoundingRect();
        if (visibleCenter >= bounds.top() && visibleCenter <= bounds.bottom() && m_pageNum != i) {
            m_pageNum = i;
            updateHud();
        }
        if (!m_pageRendered[i] || bounds.intersects(vis)) continue;
        item->setPixmap(placeholderFor({}));
        item->setTransform(QTransform::fromScale(bounds.width(), bounds.height()));
        m_pageRendered[i] = false;
    }

    const int bucket = PdfPageCache::bucketFor(m_continuousZoom);

    // First pass: swap in any cache hits immediately (no worker needed).
    for (int i = 0; i < m_pageItems.size(); ++i) {
        if (m_pageRendered[i]) continue;
        QRectF itemRect = m_pageItems[i]->sceneBoundingRect();
        if (!itemRect.intersects(vis)) continue;
        QPixmap cached = m_pdfCache.get(i, bucket);
        if (!cached.isNull()) {
            m_pageItems[i]->setTransform(QTransform());
            m_pageItems[i]->setPixmap(cached);
            m_pageRendered[i] = true;
        }
    }

    // Second pass: find the FIRST visible unrendered page and kick off
    // a single async render. When it finishes, we re-enter this function
    // to pick up the next page. Serialized = no fz_context race.
    for (int i = 0; i < m_pageItems.size(); ++i) {
        if (m_pageRendered[i]) continue;
        QRectF itemRect = m_pageItems[i]->sceneBoundingRect();
        if (!itemRect.intersects(vis)) continue;

        const int pageIdx = i;
        const float zoom = m_continuousZoom;
        const quint64 gen = ++m_continuousGen;
        struct CsStage { QImage img; int page; };
        auto stage = std::make_shared<CsStage>();
        stage->page = pageIdx;
        m_continuousRenderBusy = true;
        const quint64 workerSerial = ++m_continuousWorkerSerial;
        m_continuousBusySerial = workerSerial;
        const quint64 artifactGeneration = m_artifactGeneration;

        LOG_DEBUG("continuous spawn: page=%d zoom=%.3f gen=%llu",
                  stage->page, double(zoom),
                  static_cast<unsigned long long>(gen));

        auto *worker = Armistice::Worker::create(
            [this, stage, zoom]() {
                stage->img = m_pdf.renderPage(stage->page, zoom);
            }, this);
        connect(worker, &Armistice::Worker::finished, this,
                [this, stage, bucket, gen, artifactGeneration, workerSerial]() {
            if (!releaseContinuousWorkerSlot(workerSerial)) return;
            LOG_DEBUG("continuous finished: page=%d gen=%llu curGen=%llu "
                      "null=%d closing=%d items=%d",
                      stage->page,
                      static_cast<unsigned long long>(gen),
                      static_cast<unsigned long long>(m_continuousGen),
                      int(stage->img.isNull()), int(m_closing),
                      int(m_pageItems.size()));
            if (!acceptsArtifactGeneration(artifactGeneration)) return;
            if (!m_continuousMode) return;
            // If stale, the scene was rebuilt while we rendered. Don't
            // apply the old pixmap, but DO kick the next render -- the
            // rebuilt scene is waiting for fresh placeholders, and
            // rebuildContinuousAtZoom deliberately left busy=true to
            // keep us single-threaded past MuPDF. Now that the old
            // worker has truly exited, the pipeline can move forward.
            if (gen != m_continuousGen) {
                updateVisiblePageRenders();
                return;
            }
            if (stage->img.isNull()) {
                updateVisiblePageRenders();
                return;
            }
            if (stage->page < 0 || stage->page >= m_pageItems.size()) return;

            // Sanity: the tracked item must still belong to the canvas's
            // current scene. If a scene rebuild happened without bumping
            // m_continuousGen (shouldn't, but defense-in-depth), the raw
            // pointer could be dangling. scene() returns nullptr for
            // items that were deleted via QGraphicsScene::clear().
            QGraphicsPixmapItem* item = m_pageItems[stage->page];
            if (!item || item->scene() != m_canvas->scene()) {
                LOG_WARN("continuous finished: item %d orphaned "
                         "(item=%p scene=%p expected=%p)",
                         stage->page, (void*)item,
                         (void*)(item ? item->scene() : nullptr),
                         (void*)m_canvas->scene());
                return;
            }

            QPixmap pix = QPixmap::fromImage(stage->img);
            LOG_DEBUG("continuous apply: page=%d cache.put begin",
                      stage->page);
            m_pdfCache.put(stage->page, bucket, pix);
            LOG_DEBUG("continuous apply: page=%d setPixmap begin",
                      stage->page);
            item->setTransform(QTransform());
        item->setPixmap(pix);
            LOG_DEBUG("continuous apply: page=%d setPixmap done",
                      stage->page);
            m_pageRendered[stage->page] = true;
            // Kick off the next page render
            updateVisiblePageRenders();
        });
        worker->start();
        return;   // only one at a time
    }
}
