#include "vitreous_tabs_test.h"
#include "vitreous_workspace.h"
#include "vitreous_window.h"
#include "armistice/armistice_chrome.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QShortcutEvent>
#include <QStandardPaths>
#include <QTabBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTransform>

#include <cstdio>
#include <functional>

namespace {

struct Receipt {
    QJsonArray checks;
    QJsonArray notes;
    QString failure;
    int status = 1;
    QElapsedTimer timer;

    Receipt() { timer.start(); }
    bool require(bool condition, const char* description) {
        if (condition) checks.append(QString::fromLatin1(description));
        else if (failure.isEmpty()) failure = QString::fromLatin1(description);
        return condition;
    }
    ~Receipt() {
        const QByteArray json = QJsonDocument(QJsonObject{
            {QStringLiteral("test"), QStringLiteral("vitreous_tabs")},
            {QStringLiteral("status"), status == 0 ? QStringLiteral("pass") : QStringLiteral("fail")},
            {QStringLiteral("checks"), checks},
            {QStringLiteral("notes"), notes},
            {QStringLiteral("failure"), failure},
            {QStringLiteral("elapsed_ms"), timer.elapsed()}
        }).toJson(QJsonDocument::Compact) + '\n';
        std::fwrite(json.constData(), 1, static_cast<size_t>(json.size()), stdout);
        std::fflush(stdout);
    }
};

QString iniBasePath(QSettings::Scope scope) {
    // Inspecting fileName does not create a settings file. Restore the prior
    // INI base after the test, including a caller's custom setPath override.
    const QSettings probe(QSettings::IniFormat, scope,
                          QStringLiteral("VitreousTabsPathProbe"),
                          QStringLiteral("PathProbe"));
    QDir parent(QFileInfo(probe.fileName()).absolutePath());
    parent.cdUp();
    return parent.absolutePath();
}

struct TestSettings {
    QSettings::Format format = QSettings::defaultFormat();
    QString userIni = iniBasePath(QSettings::UserScope);
    QString systemIni = iniBasePath(QSettings::SystemScope);
    QString organization = QCoreApplication::organizationName();
    QString application = QCoreApplication::applicationName();
    bool testMode = QStandardPaths::isTestModeEnabled();
    bool quitOnLast = QApplication::quitOnLastWindowClosed();

    explicit TestSettings(const QString& path) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, path);
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, path);
        QCoreApplication::setOrganizationName(QStringLiteral("VitreousTabsTest"));
        QCoreApplication::setApplicationName(QStringLiteral("IsolatedWorkspace"));
        QStandardPaths::setTestModeEnabled(true);
        QApplication::setQuitOnLastWindowClosed(false);
    }
    ~TestSettings() {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, userIni);
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, systemIni);
        QSettings::setDefaultFormat(format);
        QCoreApplication::setOrganizationName(organization);
        QCoreApplication::setApplicationName(application);
        QStandardPaths::setTestModeEnabled(testMode);
        QApplication::setQuitOnLastWindowClosed(quitOnLast);
    }
};

void settle(int milliseconds = 60) {
    QElapsedTimer timer;
    timer.start();
    do {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(1);
    } while (timer.elapsed() < milliseconds);
}

bool waitUntil(const std::function<bool()>& predicate, int milliseconds = 2500) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < milliseconds) settle(5);
    return predicate();
}

void sendKey(QWidget* target, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    // No native input injection, focus activation, or cursor movement.
    const QPointer<QWidget> guarded(target);
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    if (guarded) QCoreApplication::sendEvent(guarded, &press);
    if (guarded) QCoreApplication::sendEvent(guarded, &release);
}

bool sendShortcut(QWidget& owner, const QString& key) {
    const QKeySequence sequence(key);
    for (auto* shortcut : owner.findChildren<QShortcut*>()) {
        if (!shortcut->isEnabled() || shortcut->key() != sequence) continue;
        QShortcutEvent event(shortcut->key(), shortcut->id());
        QCoreApplication::sendEvent(shortcut, &event);
        return true;
    }
    return false;
}

QString canonical(const QString& path) {
    const QFileInfo info(path);
    const QString resolved = info.canonicalFilePath();
    return QDir::cleanPath(resolved.isEmpty() ? info.absoluteFilePath() : resolved);
}

int indexOf(const VitreousWorkspace& workspace, VitreousWindow* document) {
    for (int index = 0; index < workspace.documentCount(); ++index)
        if (workspace.documentAt(index) == document) return index;
    return -1;
}

bool onlyWorkspaceTopLevel(const QSet<QWidget*>& baseline, const VitreousWorkspace& workspace) {
    bool valid = true;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (baseline.contains(widget) || widget == &workspace) continue;
        // Native reader menus remain Qt::Popup windows while closed.
        // QWidget::isAncestorOf stops at that window boundary; QObject's
        // parent chain still establishes their embedded reader ownership.
        bool ownedPopup = false;
        if (qobject_cast<QMenu*>(widget) && widget->windowType() == Qt::Popup) {
            for (QObject* owner = widget->parent(); owner; owner = owner->parent()) {
                if (owner == &workspace) {
                    ownedPopup = true;
                    break;
                }
            }
        }
        if (ownedPopup) continue;
        QStringList parents;
        for (QObject* parent = widget->parent(); parent; parent = parent->parent())
            parents.append(QStringLiteral("%1[%2]").arg(QString::fromLatin1(parent->metaObject()->className()), parent->objectName()));
        std::fprintf(stderr, "UNEXPECTED_TOP_LEVEL class=%s object=%s visible=%d flags=0x%08x type=0x%08x workspace_ancestor=%d parents=%s\n",
            widget->metaObject()->className(), qUtf8Printable(widget->objectName()), int(widget->isVisible()),
            quint32(widget->windowFlags().toInt()), quint32(widget->windowType()), int(workspace.isAncestorOf(widget)),
            qUtf8Printable(parents.join(QStringLiteral(" <- "))));
        valid = false;
    }
    for (int index = 0; index < workspace.documentCount(); ++index) {
        auto* document = workspace.documentAt(index);
        if (!document || document->isWindow() || document->window() != &workspace) {
            std::fprintf(stderr, "UNEXPECTED_DOCUMENT_WINDOW index=%d document=%p is_window=%d window=%p workspace=%p\n",
                index, static_cast<void*>(document), document ? int(document->isWindow()) : -1,
                document ? static_cast<void*>(document->window()) : nullptr, static_cast<const void*>(&workspace));
            valid = false;
        }
    }
    return valid;
}

bool writeTwoPagePdf(const QString& path) {
    QPdfWriter pdf(path);
    pdf.setResolution(72);
    pdf.setPageSize(QPageSize(QPageSize::A5));
    QPainter painter(&pdf);
    if (!painter.isActive()) return false;
    painter.fillRect(QRect(24, 24, 200, 100), QColor("#a13c4a"));
    painter.drawText(QPoint(24, 150), QStringLiteral("Workspace test: page one"));
    if (!pdf.newPage()) return false;
    painter.fillRect(QRect(24, 24, 120, 200), QColor("#247f8c"));
    painter.drawText(QPoint(24, 260), QStringLiteral("Workspace test: page two"));
    return painter.end();
}

int hudPage(VitreousWindow* document) {
    auto* hud = document->findChild<QLabel*>(QStringLiteral("vitreousHud"));
    if (!hud) return -1;
    const auto match = QRegularExpression(QStringLiteral("\\bPG\\s+(\\d+)/\\d+")).match(hud->text());
    return match.hasMatch() ? match.captured(1).toInt() : -1;
}

} // namespace

int verifyVitreousTabs(QApplication& app, QString pdfFixture, QString modelFixture) {
    Q_UNUSED(app);
    Receipt receipt;
    QTemporaryDir temp(QDir::tempPath() + QStringLiteral("/vitreous_tabs_XXXXXX"));
    if (!receipt.require(temp.isValid(), "temporary fixture directory")) return 1;
    TestSettings isolated(QDir(temp.path()).filePath(QStringLiteral("settings")));

    const QDir fixtures(temp.path());
    const QString pngPath = fixtures.filePath(QStringLiteral("wide.png"));
    const QString svgPath = fixtures.filePath(QStringLiteral("vector.svg"));
    const QString unicodePath = fixtures.filePath(QString::fromUtf8("r\xC3\xA9sum\xC3\xA9_\xE7\x95\x8C.png"));
    const QString pdfPath = fixtures.filePath(QStringLiteral("two_pages.pdf"));
    QImage raster(1400, 1000, QImage::Format_RGB32);
    raster.fill(QColor("#a13c4a"));
    if (!receipt.require(raster.save(pngPath, "PNG"), "generated PNG fixture")) return 1;
    raster.fill(QColor("#247f8c"));
    if (!receipt.require(raster.save(unicodePath, "PNG"), "generated UTF-8 path fixture")) return 1;
    QFile svg(svgPath);
    const QByteArray vector = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"480\" height=\"320\"><rect width=\"480\" height=\"320\" fill=\"#f3e9df\"/><circle cx=\"240\" cy=\"160\" r=\"100\" fill=\"#247f8c\"/></svg>";
    if (!receipt.require(svg.open(QIODevice::WriteOnly) && svg.write(vector) == vector.size(),
                         "generated SVG fixture")) return 1;
    svg.close();
    if (!receipt.require(writeTwoPagePdf(pdfPath), "generated two-page PDF fixture")) return 1;
    if (!receipt.require(QFileInfo(modelFixture).isFile(), "model fixture exists")) return 1;
    if (!pdfFixture.isEmpty() && !receipt.require(QFileInfo(pdfFixture).isFile(), "baseline PDF fixture exists")) return 1;

    QSet<QWidget*> baseline;
    for (QWidget* widget : QApplication::topLevelWidgets()) baseline.insert(widget);
    VitreousWorkspace workspace;
    workspace.setAttribute(Qt::WA_DontShowOnScreen, true);
    workspace.setAttribute(Qt::WA_ShowWithoutActivating, true);
    workspace.resize(900, 650);
    workspace.show();
    settle();
    if (!receipt.require(workspace.documentCount() == 0 && !workspace.currentDocument(), "empty workspace starts safely")) return 1;

    workspace.openFiles({pngPath, svgPath, unicodePath});
    settle();
    if (!receipt.require(workspace.documentCount() == 3, "multi-open creates one document per distinct path")) return 1;
    auto* image = workspace.documentAt(0);
    auto* vectorDocument = workspace.documentAt(1);
    auto* unicodeDocument = workspace.documentAt(2);
    if (!receipt.require(image && vectorDocument && unicodeDocument &&
                         canonical(image->currentFilePath()) == canonical(pngPath) &&
                         canonical(vectorDocument->currentFilePath()) == canonical(svgPath) &&
                         canonical(unicodeDocument->currentFilePath()) == canonical(unicodePath),
                         "multi-open preserves path order and Unicode identity")) return 1;
    if (!receipt.require(onlyWorkspaceTopLevel(baseline, workspace), "documents are embedded without extra top-level windows")) return 1;
    auto* tabs = workspace.findChild<QTabBar*>();
    if (!receipt.require(tabs && tabs->count() == 3, "tab bar matches document count")) return 1;
    for (int index = 0; index < tabs->count(); ++index) {
        auto* close = qobject_cast<AlchemicalButton*>(tabs->tabButton(index, QTabBar::RightSide));
        if (!receipt.require(close && close->element == AlchemicalButton::FIRE &&
                             !tabs->tabButton(index, QTabBar::LeftSide) &&
                             close->accessibleName().startsWith(QStringLiteral("Close tab:")),
                             "each tab uses the canonical accessible fire close control")) return 1;
    }
    if (!receipt.require(image->property("vitreousArtifactState").toString() == "pending" &&
                         vectorDocument->property("vitreousArtifactState").toString() == "pending",
                         "inactive tabs defer decoding until selected")) return 1;
    // Exercise the real tab painting, without moving the system cursor.
    for (const int index : {0, tabs->currentIndex()}) {
        auto* fire = qobject_cast<AlchemicalButton*>(tabs->tabButton(index, QTabBar::RightSide));
        fire->setInteractiveMotionEnabled(false);
        const QImage rest = tabs->grab().toImage();
        fire->ncSetHovered(true);
        settle(20);
        const QImage hot = tabs->grab().toImage();
        fire->ncSetHovered(false);
        fire->setInteractiveMotionEnabled(true);
        if (!receipt.require(!hot.isNull() && hot != rest, "tab close hover is visible")) return 1;
    }
    for (auto* document : {image, vectorDocument, unicodeDocument}) {
        workspace.setCurrentDocument(indexOf(workspace, document));
        if (!receipt.require(waitUntil([&] { return document->property("vitreousArtifactState").toString() == "ready"; }),
                             "selected tab finished loading")) return 1;
        auto* canvas = document->findChild<ImageCanvas*>(QStringLiteral("vitreousImageCanvas"));
        if (!receipt.require(canvas && !canvas->currentPixmap().isNull() &&
                             document->property("vitreousArtifactState").toString() == QStringLiteral("ready"),
                             "raster or SVG tab has its own loaded canvas")) return 1;
    }

    workspace.setCurrentDocument(0);
    settle();
    auto* canvas = image->findChild<ImageCanvas*>(QStringLiteral("vitreousImageCanvas"));
    canvas->setTransform(QTransform::fromScale(1.75, 1.75));
    canvas->horizontalScrollBar()->setValue(canvas->horizontalScrollBar()->maximum() / 3);
    canvas->verticalScrollBar()->setValue(canvas->verticalScrollBar()->maximum() / 3);
    const QTransform imageTransform = canvas->transform();
    const int scrollX = canvas->horizontalScrollBar()->value();
    const int scrollY = canvas->verticalScrollBar()->value();
    const quint64 imagePixels = canvas->currentPixmap().cacheKey();
    workspace.setCurrentDocument(1);
    settle();
    workspace.setCurrentDocument(2);
    settle();
    workspace.setCurrentDocument(0);
    settle();
    if (!receipt.require(workspace.currentDocument() == image && canvas->transform() == imageTransform &&
                         canvas->horizontalScrollBar()->value() == scrollX &&
                         canvas->verticalScrollBar()->value() == scrollY &&
                         canvas->currentPixmap().cacheKey() == imagePixels,
                         "image pixels, zoom, and pan survive tab switches")) return 1;

    const QString alias = fixtures.filePath(QStringLiteral("./wide.png"));
    workspace.setCurrentDocument(1);
    workspace.openFiles({alias, canonical(pngPath)});
    settle();
    if (!receipt.require(workspace.documentCount() == 3 && workspace.currentDocument() == image &&
                         canvas->transform() == imageTransform,
                         "canonical duplicate focuses existing tab without resetting view")) return 1;
#ifdef Q_OS_WIN
    workspace.setCurrentDocument(1);
    workspace.openFiles({pngPath.toUpper()});
    settle();
    if (!receipt.require(workspace.documentCount() == 3 && workspace.currentDocument() == image,
                         "Windows path case variant reuses existing tab")) return 1;
#endif

    sendKey(image, Qt::Key_Question);
    settle();
    auto* help = image->findChild<HelpPanel*>();
    if (!receipt.require(help && help->isVisible() && help->geometry().top() == 0 &&
                         help->mapTo(&workspace, QPoint()).y() >= tabs->mapTo(&workspace, QPoint(0, tabs->height())).y(),
                         "embedded help uses zero inset below the outer tab bar")) return 1;
    const QStringList tabHelpBindings {
        QStringLiteral("Ctrl O / F5: OPEN FILES"), QStringLiteral("Ctrl Tab: NEXT TAB"),
        QStringLiteral("Ctrl Shift Tab: PREVIOUS TAB"), QStringLiteral("Ctrl W: CLOSE TAB"),
        QStringLiteral("Drag tab: REORDER"), QStringLiteral("Explorer: OPEN HERE")
    };
    for (const QString& name : tabHelpBindings) {
        QWidget* binding = nullptr;
        for (auto* candidate : help->findChildren<QWidget*>(QStringLiteral("vitreousHelpBinding")))
            if (candidate->accessibleName() == name) binding = candidate;
        if (!receipt.require(binding && !binding->toolTip().isEmpty(),
                             "tab keyboard and pointer features have help entries")) return 1;
        for (auto* label : binding->findChildren<QLabel*>())
            if (!receipt.require(label->fontMetrics().horizontalAdvance(label->text()) <= label->contentsRect().width(),
                                 "tab help labels fit without clipping")) return 1;
    }
    for (auto* label : help->findChildren<QLabel*>())
        if (!receipt.require(label->text() != QStringLiteral("CLOSE VIEWER"),
                             "embedded help correctly describes closing a tab")) return 1;
    sendKey(image, Qt::Key_W, Qt::ControlModifier);
    settle();
    if (!receipt.require(workspace.documentCount() == 3 && help->isVisible(), "Ctrl+W is suppressed while help is open")) return 1;
    if (!receipt.require(sendShortcut(workspace, QStringLiteral("Ctrl+W")) &&
                         sendShortcut(workspace, QStringLiteral("Ctrl+Tab")),
                         "workspace close and cycle shortcut commands are registered")) return 1;
    settle();
    if (!receipt.require(workspace.documentCount() == 3 && workspace.currentDocument() == image && help->isVisible(),
                         "help also blocks directly dispatched workspace shortcut commands")) return 1;
    sendKey(image, Qt::Key_Escape);
    settle();
    if (!receipt.require(!help->isVisible() && workspace.documentCount() == 3, "Escape dismisses help without closing a document")) return 1;
    if (!receipt.require(sendShortcut(workspace, QStringLiteral("Ctrl+Tab")), "next-tab shortcut dispatch")) return 1;
    settle();
    if (!receipt.require(workspace.currentDocument() == vectorDocument, "next-tab command selects the adjacent document")) return 1;
    if (!receipt.require(sendShortcut(workspace, QStringLiteral("Ctrl+Shift+Tab")), "previous-tab shortcut dispatch")) return 1;
    settle();
    if (!receipt.require(workspace.currentDocument() == image, "previous-tab command restores the preceding document")) return 1;
    receipt.notes.append(QStringLiteral("Tab cycling and help shortcut guards were checked through QShortcutEvent, not native keyboard focus."));

    workspace.openFiles({pdfPath});
    settle();
    auto* pdf = workspace.currentDocument();
    if (!receipt.require(workspace.documentCount() == 4 && pdf && hudPage(pdf) == 1, "PDF tab starts on page one")) return 1;
    auto* pdfCanvas = pdf->findChild<ImageCanvas*>(QStringLiteral("vitreousImageCanvas"));
    if (!receipt.require(pdfCanvas && !pdfCanvas->currentPixmap().isNull(), "PDF first-page pixels are available")) return 1;
    const qint64 firstPagePixels = pdfCanvas->currentPixmap().cacheKey();
    sendKey(pdf, Qt::Key_Right);
    if (!receipt.require(waitUntil([&] {
            return hudPage(pdf) == 2 && pdfCanvas->currentPixmap().cacheKey() != firstPagePixels;
        }), "in-process Right advances the PDF HUD and rendered pixels to page two")) return 1;
    const qint64 secondPagePixels = pdfCanvas->currentPixmap().cacheKey();
    const auto gen = pdf->property("vitreousArtifactGeneration");
    sendKey(pdf, Qt::Key_Plus);
    sendKey(pdf, Qt::Key_R);
    sendKey(pdf, Qt::Key_0);
    sendKey(pdf, Qt::Key_X);
    if (!receipt.require(workspace.documentCount() == 4 && hudPage(pdf) == 2 &&
            pdf->property("vitreousArtifactGeneration") == gen &&
            !QFileInfo::exists(QFileInfo(pdfPath).dir().filePath(".vitreous_ratings.json")),
            "reset preserves the PDF page and rating, bare X is harmless")) return 1;
    workspace.setCurrentDocument(indexOf(workspace, image));
    settle();
    workspace.setCurrentDocument(indexOf(workspace, pdf));
    settle();
    if (!receipt.require(hudPage(pdf) == 2 && canonical(pdf->currentFilePath()) == canonical(pdfPath) &&
                         pdfCanvas->currentPixmap().cacheKey() == secondPagePixels,
                         "PDF page state and rendered pixels survive a tab switch")) return 1;

    workspace.openFiles({modelFixture});
    settle(120);
    auto* modelDocument = workspace.currentDocument();
    if (!receipt.require(workspace.documentCount() == 5 && modelDocument, "model occupies another document tab")) return 1;
    auto* model = modelDocument->findChild<ModelCanvas*>(QStringLiteral("vitreousModelCanvas"));
    const QString modelState = modelDocument->property("vitreousArtifactState").toString();
    if (model && modelState == QStringLiteral("ready_model")) {
        const bool originalWireframe = model->isWireframe();
        sendKey(modelDocument, Qt::Key_W);
        workspace.setCurrentDocument(indexOf(workspace, image));
        settle();
        workspace.setCurrentDocument(indexOf(workspace, modelDocument));
        settle();
        if (!receipt.require(model->isWireframe() != originalWireframe && model->vertexCount() > 0,
                             "model wireframe state survives a tab switch")) return 1;
        receipt.notes.append(QStringLiteral("Model state checked in a non-displayed window; native rendering fidelity is not proved."));
    } else {
        auto* hud = modelDocument->findChild<QLabel*>(QStringLiteral("vitreousHud"));
        if (!receipt.require(modelState == QStringLiteral("load_error") && hud &&
                             hud->text().contains(QStringLiteral("3D UNAVAILABLE")),
                             "unavailable graphics has an explicit coherent fallback")) return 1;
        receipt.notes.append(QStringLiteral("3D state-retention check skipped: graphics unavailable in the isolated run."));
    }
    if (!receipt.require(onlyWorkspaceTopLevel(baseline, workspace), "PDF and model opening creates no extra top-level window")) return 1;

    if (!pdfFixture.isEmpty()) {
        workspace.openFiles({pdfFixture});
        settle();
        auto* baselinePdf = workspace.currentDocument();
        if (!receipt.require(baselinePdf && baselinePdf->property("vitreousArtifactState").toString() == QStringLiteral("ready"),
                             "supplied baseline PDF also opens in the workspace")) return 1;
        workspace.closeDocument(indexOf(workspace, baselinePdf));
        settle();
    }

    tabs->moveTab(indexOf(workspace, image), workspace.documentCount() - 1);
    settle();
    if (!receipt.require(workspace.documentAt(workspace.documentCount() - 1) == image &&
                         canonical(workspace.documentAt(0)->currentFilePath()) == canonical(svgPath),
                         "tab reordering preserves document-index mapping")) return 1;
    workspace.setCurrentDocument(indexOf(workspace, pdf));
    QPointer<VitreousWindow> closedBackground = unicodeDocument;
    auto* reorderedClose = qobject_cast<AlchemicalButton*>(
        tabs->tabButton(indexOf(workspace, unicodeDocument), QTabBar::RightSide));
    if (!receipt.require(reorderedClose != nullptr, "fire close follows its reordered document")) return 1;
    reorderedClose->click();
    settle();
    if (!receipt.require(workspace.documentCount() == 4 && workspace.currentDocument() == pdf && closedBackground.isNull(),
                         "closing a reordered background tab releases only that document")) return 1;
    QPointer<VitreousWindow> closedCurrent = pdf;
    workspace.closeDocument(indexOf(workspace, pdf));
    settle();
    if (!receipt.require(workspace.documentCount() == 3 && workspace.currentDocument() && closedCurrent.isNull(),
                         "closing the current tab selects a surviving document")) return 1;

    // Prefer the actual in-process key path. A hidden native window cannot
    // satisfy every QShortcut focus context, so separately identify that case.
    workspace.setCurrentDocument(indexOf(workspace, image));
    const int beforeShortcut = workspace.documentCount();
    QPointer<VitreousWindow> shortcutDocument = workspace.currentDocument();
    sendKey(shortcutDocument, Qt::Key_W, Qt::ControlModifier);
    settle();
    QString shortcutMode = QStringLiteral("in-process key event");
    if (workspace.documentCount() == beforeShortcut) {
        sendShortcut(workspace, QStringLiteral("Ctrl+W"));
        shortcutMode = QStringLiteral("QShortcutEvent wiring only; inactive native window");
        settle();
    }
    if (!receipt.require(workspace.documentCount() == beforeShortcut - 1 && shortcutDocument.isNull(),
                         "Ctrl+W command closes only its current document")) return 1;
    receipt.notes.append(QStringLiteral("Ctrl+W verification: ") + shortcutMode);

    while (workspace.documentCount() > 0) {
        const int count = workspace.documentCount();
        workspace.closeDocument(count - 1);
        settle();
        if (!receipt.require(workspace.documentCount() == count - 1, "remaining tab close reduces count exactly once")) return 1;
    }
    if (!receipt.require(!workspace.currentDocument() && !workspace.isVisible(), "closing the last tab safely closes the workspace")) return 1;
    workspace.openFiles({unicodePath, pngPath});
    workspace.show();
    settle();
    if (!receipt.require(workspace.documentCount() == 2 && workspace.currentDocument() &&
                         onlyWorkspaceTopLevel(baseline, workspace),
                         "a closed workspace can be reused for a new multi-open")) return 1;
    workspace.closeDocument(1);
    workspace.closeDocument(0);
    settle();
    receipt.notes.append(QStringLiteral("No native input, activation, or on-screen display was used. Outer process timeout remains required for production render-worker teardown."));
    receipt.status = 0;
    return 0;
}
