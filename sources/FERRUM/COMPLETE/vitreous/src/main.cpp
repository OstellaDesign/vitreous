/*
 * VITREOUS C++ EDITION -- Entry Point
 * Multi-Spectrum Artifact Clarification Engine
 *
 * ARMISTICE Protocol // INTERPRES // THE INTERPRETER
 * AUTHOR: Star Seeker
 */

#include <QApplication>
#include "armistice/armistice_runtime.h"
#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QImage>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QStringList>
#include <QIcon>
#include <QKeyEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QLabel>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QFileDialog>
#include <QTextStream>
#include <QStandardPaths>
#include <QPointer>
#include "../tests/vitreous_logging_test.h"
#include "../tests/vitreous_window_test.h"
#include "../tests/vitreous_filmstrip_test.h"
#include "../tests/vitreous_print_test.h"
#include "../tests/vitreous_help_preview.h"
#include "../tests/vitreous_tabs_test.h"
#include "vitreous_workspace.h"
#include "vitreous_instance.h"
#include <QMessageBox>
#include <memory>

#include <cstdio>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <shellapi.h>      // CommandLineToArgvW
#endif

// Static Qt6: import platform, image format, and style plugins
#include "vitreous_window.h"
#include "format_registry.h"
#include "model_canvas.h"
#include "armistice/armistice_launcher.h"
#include "armistice/armistice_theme.h"      // tensorIcon, mundaneCss
#include "armistice/armistice_bootstrap.h"  // identityColors, resolveIdentityLat
#include "armistice/armistice_paths.h"
#include "armistice/armistice_lifecycle.h"
#include "armistice/armistice_logging.h"

// Test-only friend used by the hidden production-executable probe below.
// It invokes the same commit and busy-slot helpers as queued worker callbacks;
// no alternate rendering implementation is introduced for the test.
struct VitreousAsyncProbe {
    static quint64 generation(const VitreousWindow& window) {
        return window.m_artifactGeneration;
    }
    static bool accepts(const VitreousWindow& window, quint64 generation) {
        return window.acceptsArtifactGeneration(generation);
    }
    static void setGifMode(VitreousWindow& window, bool enabled) {
        window.m_isGif = enabled;
    }
    static void commitGif(VitreousWindow& window, const QPixmap& pixmap,
                          quint64 generation) {
        window.commitOrthusFrame(pixmap, generation);
    }
    static void commitPage(VitreousWindow& window, const QImage& image,
                           int page, int bucket, quint64 generation) {
        window.commitPageNavigationRender(image, page, bucket, generation);
    }
    static bool isOpenDocument(const VitreousWindow& window) {
        return window.m_isDoc && window.m_pdf.isOpen();
    }
    static bool cacheContains(VitreousWindow& window, int page, int bucket) {
        return !window.m_pdfCache.get(page, bucket).isNull();
    }
    static int pageCount(const VitreousWindow& window) {
        return window.m_pdf.isOpen() ? window.m_pdf.pageCount() : 0;
    }
    static int bucketForZoom(float zoom) {
        return PdfPageCache::bucketFor(zoom);
    }
    static bool startReraster(VitreousWindow& window, double zoom) {
        window.rerasterPdfAtZoom(zoom);
        return window.m_pdfRerasterInFlight;
    }
    static bool pageNavInFlight(const VitreousWindow& window) {
        return window.m_pageNavInFlight;
    }
    static bool isGif(const VitreousWindow& window) {
        return window.m_isGif;
    }
    static bool verifyBusyOwnership(VitreousWindow& window) {
        window.m_pdfRerasterInFlight = true;
        window.m_pdfBusySerial = 22;
        const bool oldPdfRejected = !window.releasePdfWorkerSlot(21) &&
                                    window.m_pdfRerasterInFlight;
        const bool pdfOwnerReleased = window.releasePdfWorkerSlot(22) &&
                                      !window.m_pdfRerasterInFlight;

        window.m_continuousRenderBusy = true;
        window.m_continuousBusySerial = 32;
        const bool oldContinuousRejected =
            !window.releaseContinuousWorkerSlot(31) &&
            window.m_continuousRenderBusy;
        const bool continuousOwnerReleased =
            window.releaseContinuousWorkerSlot(32) &&
            !window.m_continuousRenderBusy;

        window.m_pageNavInFlight = true;
        window.m_pageNavBusySerial = 42;
        const bool oldNavRejected = !window.releasePageNavWorkerSlot(41) &&
                                    window.m_pageNavInFlight;
        const bool navOwnerReleased = window.releasePageNavWorkerSlot(42) &&
                                      !window.m_pageNavInFlight;

        return oldPdfRejected && pdfOwnerReleased &&
               oldContinuousRejected && continuousOwnerReleased &&
               oldNavRejected && navOwnerReleased;
    }
};

namespace {

// Exercise the delivered decoder chain without creating a window or OpenGL
// surface. The bridge classes here are the same ones used by VitreousWindow.
int verifyDecoder(const QString& fixture, const QString& outputPath)
{
    QTextStream output(stdout);
    QTextStream error(stderr);
    const QFileInfo fixtureInfo(fixture);
    if (!fixtureInfo.isFile() || !fixtureInfo.isReadable()) {
        error << "DECODER_VERIFY FAIL: fixture is not a readable file"
              << Qt::endl;
        return 2;
    }

    const QString path = fixtureInfo.absoluteFilePath();
    const QString extension = fixtureInfo.suffix().toLower();
    QImage decoded;
    QString decoderDiagnostic;
    if (extension == QStringLiteral("avif")) {
        AvifRenderer decoder;
        decoded = decoder.decode(path).toImage();
    } else if (extension == QStringLiteral("heic") ||
               extension == QStringLiteral("heif")) {
        HeifRenderer decoder;
        decoded = decoder.decode(path, &decoderDiagnostic).toImage();
    } else if (extension == QStringLiteral("ps") ||
               extension == QStringLiteral("eps")) {
        // Destroy the PDF reader before the converter removes its temp file.
        GsRendererBridge converter;
        PdfRenderer decoder;
        const QString pdfPath = converter.convertToTempPdf(path);
        if (!pdfPath.isEmpty() && decoder.load(pdfPath) &&
            decoder.pageCount() > 0) {
            decoded = decoder.renderPage(0);
        }
    } else if (extension == QStringLiteral("pdf")) {
        PdfRenderer decoder;
        if (decoder.load(path) && decoder.pageCount() > 0)
            decoded = decoder.renderPage(0);
    } else if (extension == QStringLiteral("png")) {
        decoded.load(path);
    } else {
        error << "DECODER_VERIFY FAIL: unsupported probe format "
              << extension << Qt::endl;
        return 64;
    }

    if (decoded.isNull() || decoded.width() <= 0 || decoded.height() <= 0) {
        error << "DECODER_VERIFY FAIL: " << extension.toUpper() << " decoder produced no pixels";
        if (!decoderDiagnostic.isEmpty()) error << ": " << decoderDiagnostic;
        error << Qt::endl;
        return 2;
    }

    const QImage rgba = decoded.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) {
        error << "DECODER_VERIFY FAIL: pixel normalization failed"
              << Qt::endl;
        return 2;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const qsizetype rowBytes = static_cast<qsizetype>(rgba.width()) * 4;
    for (int row = 0; row < rgba.height(); ++row) {
        hash.addData(QByteArrayView(
            reinterpret_cast<const char*>(rgba.constScanLine(row)), rowBytes));
    }

    if (!outputPath.isEmpty()) {
        const QFileInfo outputInfo(outputPath);
        const QString resolvedOutput = outputInfo.absoluteFilePath();
        const QString canonicalInput = fixtureInfo.canonicalFilePath();
        const QString canonicalOutput = outputInfo.canonicalFilePath();
        if (outputInfo.suffix().compare(QStringLiteral("png"),
                                        Qt::CaseInsensitive) != 0 ||
            resolvedOutput.compare(path, Qt::CaseInsensitive) == 0 ||
            (!canonicalOutput.isEmpty() &&
             canonicalOutput.compare(canonicalInput,
                                     Qt::CaseInsensitive) == 0)) {
            error << "DECODER_VERIFY FAIL: output must be a separate PNG file"
                  << Qt::endl;
            return 64;
        }
        QSaveFile file(resolvedOutput);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || !rgba.save(&file, "PNG") ||
            !file.commit()) {
            error << "DECODER_VERIFY FAIL: PNG output could not be saved: "
                  << file.errorString() << Qt::endl;
            return 2;
        }
    }

    output << "DECODER_VERIFY PASS: " << extension.toUpper()
           << " width=" << rgba.width() << " height=" << rgba.height()
           << " rgba_sha256=" << hash.result().toHex() << Qt::endl;
    return 0;
}

int verifyModelFailureWindowState(QApplication& app,
                                  const QString& validModelFixture)
{
    QTextStream output(stdout);
    QTextStream error(stderr);
    QTemporaryDir temp(QStringLiteral("vitreous_window_state_XXXXXX"));
    if (!temp.isValid()) {
        error << "MODEL_WINDOW_STATE FAIL: temporary directory" << Qt::endl;
        return 2;
    }

    const QString validPath =
        QDir(temp.path()).filePath(QStringLiteral("a_valid.stl"));
    if (!QFile::copy(validModelFixture, validPath)) {
        error << "MODEL_WINDOW_STATE FAIL: valid-model fixture" << Qt::endl;
        return 2;
    }

    const QString invalidName = QStringLiteral("b_invalid.stl");
    const QString invalidPath = QDir(temp.path()).filePath(invalidName);
    QFile invalidFile(invalidPath);
    if (!invalidFile.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        invalidFile.write("this is not an STL\n") <= 0) {
        error << "MODEL_WINDOW_STATE FAIL: invalid-model fixture" << Qt::endl;
        return 2;
    }
    invalidFile.close();

    VitreousWindow window(validPath);
    auto* stack = window.findChild<QStackedWidget*>(
        QStringLiteral("vitreousViewStack"));
    auto* canvas = window.findChild<ImageCanvas*>(
        QStringLiteral("vitreousImageCanvas"));
    QPointer<ModelCanvas> model = window.findChild<ModelCanvas*>(
        QStringLiteral("vitreousModelCanvas"));
    auto* hud = window.findChild<QLabel*>(QStringLiteral("vitreousHud"));
    auto* titleBar = window.findChild<ArmisticeTitleBar*>(
        QStringLiteral("vitreousTitleBar"));
    if (!stack || !canvas || !hud || !titleBar) {
        error << "MODEL_WINDOW_STATE FAIL: diagnostic widgets missing"
              << Qt::endl;
        return 2;
    }

    const bool unavailable = !model &&
        window.property("vitreousArtifactState").toString() == "load_error" &&
        hud->text().contains("3D UNAVAILABLE");
    const int previousVertices = model ? model->vertexCount() : 0;
    const int previousFaces = model ? model->faceCount() : 0;
    if (!unavailable && (stack->currentWidget() != model || previousVertices <= 0 ||
        previousFaces <= 0)) {
        error << "MODEL_WINDOW_STATE FAIL: valid prior model did not load"
              << Qt::endl;
        return 2;
    }

    QKeyEvent nextEvent(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &nextEvent);
    app.processEvents();

    QStringList failures;
    const QPixmap failureSlate = canvas->currentPixmap();
    if (stack->currentWidget() != canvas)
        failures << QStringLiteral("failed model did not select error canvas");
    if (failureSlate.isNull())
        failures << QStringLiteral("failed model did not render error slate");
    if (window.property("vitreousArtifactState").toString() !=
        QStringLiteral("load_error")) {
        failures << QStringLiteral("window state is not load_error");
    }
    if (canvas->property("vitreousArtifactState").toString() !=
        QStringLiteral("load_error")) {
        failures << QStringLiteral("canvas state is not load_error");
    }
    if (!window.windowTitle().contains(invalidName) ||
        !window.windowTitle().contains(QStringLiteral("LOAD FAILED"))) {
        failures << QStringLiteral("native title does not identify failure");
    }
    bool chromeTitleMatches = false;
    const auto titleLabels = titleBar->findChildren<QLabel*>(
        QString(), Qt::FindDirectChildrenOnly);
    for (const QLabel* label : titleLabels) {
        if (label->text().contains(invalidName) &&
            label->text().contains(QStringLiteral("LOAD FAILED"))) {
            chromeTitleMatches = true;
            break;
        }
    }
    if (!chromeTitleMatches)
        failures << QStringLiteral("custom title does not identify failure");
    if (!hud->text().contains(invalidName) ||
        !hud->text().contains(QStringLiteral("3D LOAD FAILED"))) {
        failures << QStringLiteral("HUD does not identify failure");
    }
    if (model)
        failures << QStringLiteral("failed load retained previous mesh state");
    if (canvas->accessibleDescription().isEmpty())
        failures << QStringLiteral("error canvas lacks accessible diagnostic");

    if (!failures.isEmpty()) {
        for (const QString& failure : failures)
            error << "MODEL_WINDOW_STATE FAIL: " << failure << Qt::endl;
        return 2;
    }

    output << "MODEL_WINDOW_STATE PASS: prior mesh " << previousVertices
           << " vertices/" << previousFaces
           << " faces cleared; title, HUD, view, and accessibility state "
              "are coherent"
           << Qt::endl;
    return 0;
}

int verifyNavigationFocus(QApplication& app)
{
    QTextStream output(stdout);
    QTextStream error(stderr);
    QTemporaryDir temp(QStringLiteral("vitreous_navigation_focus_XXXXXX"));
    if (!temp.isValid()) {
        error << "NAVIGATION_FOCUS FAIL: temporary directory" << Qt::endl;
        return 2;
    }

    const QString firstPath = QDir(temp.path()).filePath(
        QStringLiteral("a_first.ppm"));
    const QString secondPath = QDir(temp.path()).filePath(
        QStringLiteral("b_second.ppm"));
    QImage first(16, 16, QImage::Format_RGB32);
    QImage second(16, 16, QImage::Format_RGB32);
    first.fill(QColor(QStringLiteral("#A23B55")));
    second.fill(QColor(QStringLiteral("#3B78A2")));
    if (!first.save(firstPath, "PPM") || !second.save(secondPath, "PPM")) {
        error << "NAVIGATION_FOCUS FAIL: image fixtures" << Qt::endl;
        return 2;
    }

    VitreousWindow window(firstPath);
    QWidget* initialFocus = window.focusWidget();
    if (initialFocus != &window) {
        error << "NAVIGATION_FOCUS FAIL: initial focus belongs to "
              << (initialFocus ? initialFocus->objectName()
                               : QStringLiteral("<none>"))
              << Qt::endl;
        return 2;
    }

    QKeyEvent nextEvent(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QCoreApplication::sendEvent(initialFocus, &nextEvent);
    app.processEvents();
    if (!window.windowTitle().contains(QStringLiteral("b_second.ppm"))) {
        error << "NAVIGATION_FOCUS FAIL: Right did not navigate the playlist"
              << Qt::endl;
        return 2;
    }

    QKeyEvent tabEvent(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &tabEvent);
    QWidget* tabFocus = window.focusWidget();
    const bool titleBarReached = tabFocus &&
        (tabFocus->objectName() == QStringLiteral("windowMinimizeButton") ||
         tabFocus->objectName() == QStringLiteral("windowMaximizeButton") ||
         tabFocus->objectName() == QStringLiteral("windowCloseButton"));
    if (!titleBarReached) {
        error << "NAVIGATION_FOCUS FAIL: Tab did not reach title-bar controls"
              << Qt::endl;
        return 2;
    }

    output << "NAVIGATION_FOCUS PASS: arrows stay with artifacts; Tab reaches "
           << tabFocus->objectName() << Qt::endl;
    return 0;
}

int verifyArtifactFailureWindowState(QApplication& app)
{
    QTextStream output(stdout);
    QTextStream error(stderr);
    QTemporaryDir temp(QStringLiteral("vitreous_artifact_state_XXXXXX"));
    if (!temp.isValid()) {
        error << "ARTIFACT_WINDOW_STATE FAIL: temporary directory" << Qt::endl;
        return 2;
    }

    QStringList failures;
    auto runFailureSequence = [&](const QString& subdirectory,
                                  const QString& invalidName,
                                  const QByteArray& invalidBytes,
                                  const QString& expectedSummary) {
        const QString sequencePath =
            QDir(temp.path()).filePath(subdirectory);
        if (!QDir().mkpath(sequencePath)) {
            failures << subdirectory + QStringLiteral(": directory creation");
            return;
        }

        QDir sequence(sequencePath);
        const QString previousPath =
            sequence.filePath(QStringLiteral("a_previous.ppm"));
        QImage previousImage(32, 32, QImage::Format_RGB32);
        previousImage.fill(QColor(QStringLiteral("#E65A7E")));
        if (!previousImage.save(previousPath, "PPM")) {
            failures << subdirectory + QStringLiteral(": previous image fixture");
            return;
        }

        const QString invalidPath = sequence.filePath(invalidName);
        QFile invalidFile(invalidPath);
        if (!invalidFile.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            invalidFile.write(invalidBytes) != invalidBytes.size()) {
            failures << subdirectory + QStringLiteral(": invalid fixture");
            return;
        }
        invalidFile.close();

        VitreousWindow window(previousPath);
        auto* stack = window.findChild<QStackedWidget*>(
            QStringLiteral("vitreousViewStack"));
        auto* canvas = window.findChild<ImageCanvas*>(
            QStringLiteral("vitreousImageCanvas"));
        auto* hud = window.findChild<QLabel*>(QStringLiteral("vitreousHud"));
        auto* titleBar = window.findChild<ArmisticeTitleBar*>(
            QStringLiteral("vitreousTitleBar"));
        if (!stack || !canvas || !hud || !titleBar) {
            failures << subdirectory + QStringLiteral(": diagnostic widgets");
            return;
        }

        const QPixmap previousPixmap = canvas->currentPixmap();
        if (stack->currentWidget() != canvas || previousPixmap.isNull()) {
            failures << subdirectory + QStringLiteral(": previous image load");
            return;
        }

        QKeyEvent nextEvent(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &nextEvent);
        app.processEvents();

        const QPixmap failureSlate = canvas->currentPixmap();
        if (stack->currentWidget() != canvas)
            failures << subdirectory + QStringLiteral(": active error canvas");
        if (failureSlate.isNull() ||
            failureSlate.cacheKey() == previousPixmap.cacheKey()) {
            failures << subdirectory + QStringLiteral(": stale pixels survived");
        }
        if (window.property("vitreousArtifactState").toString() !=
            QStringLiteral("load_error")) {
            failures << subdirectory + QStringLiteral(": window load_error state");
        }
        if (!window.windowTitle().contains(invalidName) ||
            !window.windowTitle().contains(QStringLiteral("LOAD FAILED"))) {
            failures << subdirectory + QStringLiteral(": native failure title");
        }
        if (!hud->text().contains(invalidName) ||
            !hud->text().contains(expectedSummary)) {
            failures << subdirectory + QStringLiteral(": failure HUD");
        }
        bool chromeTitleMatches = false;
        const auto titleLabels = titleBar->findChildren<QLabel*>(
            QString(), Qt::FindDirectChildrenOnly);
        for (const QLabel* label : titleLabels) {
            if (label->text().contains(invalidName) &&
                label->text().contains(QStringLiteral("LOAD FAILED"))) {
                chromeTitleMatches = true;
                break;
            }
        }
        if (!chromeTitleMatches)
            failures << subdirectory + QStringLiteral(": custom failure title");
        if (canvas->accessibleDescription().isEmpty())
            failures << subdirectory + QStringLiteral(": accessible diagnostic");
    };

    runFailureSequence(QStringLiteral("image"),
        QStringLiteral("b_corrupt.ppm"),
        QByteArray("not a portable pixmap\n"),
        QStringLiteral("IMAGE LOAD FAILED"));
    runFailureSequence(QStringLiteral("heic"),
        QStringLiteral("b_corrupt.heic"),
        QByteArray("not a HEIC image\n"),
        QStringLiteral("IMAGE LOAD FAILED"));
    runFailureSequence(QStringLiteral("document"),
        QStringLiteral("b_corrupt.pdf"),
        QByteArray("%PDF-1.7\ninvalid xref and no pages\n"),
        QStringLiteral("DOCUMENT LOAD FAILED"));

    if (!failures.isEmpty()) {
        for (const QString& failure : failures)
            error << "ARTIFACT_WINDOW_STATE FAIL: " << failure << Qt::endl;
        return 2;
    }

    output << "ARTIFACT_WINDOW_STATE PASS: corrupt images and documents "
              "replaced prior pixels with coherent error state"
           << Qt::endl;
    return 0;
}

int verifyFileSelection(QApplication& app)
{
    QTemporaryDir temp(QDir::tempPath() + "/vitreous_file_selection_XXXXXX");
    if (!temp.isValid()) return 2;
    const QDir dir(temp.path());
    const QString first = dir.filePath("a_image.ppm");
    const QString last = dir.filePath("z_image.ppm");
    QImage image(24, 24, QImage::Format_RGB32);
    image.fill(QColor("#E65A7E"));
    if (!image.save(first, "PPM") || !image.save(last, "PPM")) return 2;
    QStringList failures;
    const QStringList rejectedNames = {"b_requested.csv", "c_requested.bin"};
    for (const QString& name : rejectedNames) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write("unsupported\n") < 0)
            return 2;
    }

    // Call the real drop handler in-process; no desktop input or GL surface.
    class SelectionWindow : public VitreousWindow {
    public:
        using VitreousWindow::VitreousWindow;
        void openDroppedFile(const QString& path) {
            QMimeData mime;
            mime.setUrls({QUrl::fromLocalFile(path)});
            QDropEvent event(QPointF(8, 8), Qt::CopyAction, &mime,
                             Qt::LeftButton, Qt::NoModifier);
            dropEvent(&event);
        }
    };
    auto checkFailure = [&](VitreousWindow& window, const QString& name) {
        auto* canvas = window.findChild<ImageCanvas*>("vitreousImageCanvas");
        auto* hud = window.findChild<QLabel*>("vitreousHud");
        if (window.property("vitreousArtifactState").toString() != "load_error" ||
            !window.windowTitle().contains(name) ||
            !window.windowTitle().contains("LOAD FAILED") ||
            !canvas || canvas->currentPixmap().isNull() ||
            canvas->property("vitreousArtifactState").toString() != "load_error" ||
            canvas->accessibleDescription().isEmpty() || !hud ||
            !hud->text().contains(name) || !hud->text().contains("UNSUPPORTED FORMAT"))
            failures << name + ": requested-file error state";
    };
    for (const QString& name : rejectedNames) {
        const QString requested = dir.filePath(name);
        Playlist playlist;
        playlist.expand(requested);
        if (playlist.current() != requested || playlist.count() != 3)
            failures << name + ": explicit target retained with supported siblings";
        if (!playlist.next() || playlist.current() != last ||
            !playlist.prev() || playlist.current() != requested ||
            !playlist.prev() || playlist.current() != first)
            failures << name + ": navigation around requested target";
        {
            SelectionWindow startup(requested);
            checkFailure(startup, name);
        }
        SelectionWindow replacement(first);
        auto* canvas = replacement.findChild<ImageCanvas*>("vitreousImageCanvas");
        if (!canvas || canvas->currentPixmap().isNull()) return 2;
        auto* strip = replacement.findChild<Filmstrip*>();
        if (!strip) return 2;
        strip->toggle();
        strip->setPlaylist({first, last}, 0);
        const qint64 priorPixels = canvas->currentPixmap().cacheKey();
        replacement.openDroppedFile(requested);
        app.processEvents();
        checkFailure(replacement, name);
        if (canvas->currentPixmap().cacheKey() == priorPixels)
            failures << name + ": previous pixels survived";
        if (strip->currentIndex() != 1)
            failures << name + ": filmstrip failed-target selection";
        // Click the third thumbnail in-process: after expansion this is z,
        // and a stale two-file strip would ignore the click entirely.
        // Hidden widgets have no settled layout width; fit all three cells
        // before using a fixed coordinate so selection auto-scroll cannot
        // change which playlist index that coordinate represents.
        strip->resize(400, 90);
        strip->setCurrentIndex(strip->currentIndex());
        QMouseEvent chooseLast(QEvent::MouseButtonPress, QPointF(160, 20),
            QPointF(160, 20), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(strip, &chooseLast);
        if (!replacement.windowTitle().contains("z_image.ppm") ||
            replacement.windowTitle().contains("LOAD FAILED"))
            failures << name + ": filmstrip paths were not rebuilt";
        replacement.openDroppedFile(last);
        app.processEvents();
        if (!replacement.windowTitle().contains("z_image.ppm") ||
            replacement.windowTitle().contains("LOAD FAILED") ||
            canvas->currentPixmap().toImage().pixelColor(0, 0) != QColor("#E65A7E"))
            failures << name + ": valid-file recovery";
    }
    // Unsupported neighbors must still be excluded from ordinary browsing.
    Playlist supported;
    supported.expand(first);
    if (supported.count() != 2 || !supported.next() || supported.current() != last)
        failures << "supported-file browsing included unrelated unsupported files";
#ifdef Q_OS_WIN
    supported.expand(last.toUpper());
    if (supported.count() != 2 || supported.current().compare(last, Qt::CaseInsensitive))
        failures << "case-insensitive Windows target duplicated or replaced";
#endif
    for (const QString& failure : failures)
        QTextStream(stderr) << "FILE_SELECTION FAIL: " << failure << Qt::endl;
    if (!failures.isEmpty()) return 2;
    QTextStream(stdout) << "FILE_SELECTION PASS: explicit CSV/BIN targets, startup, "
        "drop replacement, filmstrip, navigation and recovery" << Qt::endl;
    return 0;
}

int verifyAsyncArtifactGeneration(QApplication& app,
                                  const QString& validPdfFixture,
                                  const QString& animatedGifFixture)
{
    QTextStream output(stdout);
    QTextStream error(stderr);
    QTemporaryDir temp(QStringLiteral("vitreous_async_state_XXXXXX"));
    if (!temp.isValid()) {
        error << "ASYNC_ARTIFACT_STATE FAIL: temporary directory" << Qt::endl;
        return 2;
    }

    const QString previousPath =
        QDir(temp.path()).filePath(QStringLiteral("a_previous.ppm"));
    QImage previousImage(40, 40, QImage::Format_RGB32);
    previousImage.fill(QColor(QStringLiteral("#E6C25A")));
    if (!previousImage.save(previousPath, "PPM")) {
        error << "ASYNC_ARTIFACT_STATE FAIL: previous image fixture"
              << Qt::endl;
        return 2;
    }

    const QString invalidName = QStringLiteral("b_corrupt.ppm");
    QFile invalidFile(QDir(temp.path()).filePath(invalidName));
    if (!invalidFile.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        invalidFile.write("not a portable pixmap\n") <= 0) {
        error << "ASYNC_ARTIFACT_STATE FAIL: corrupt image fixture"
              << Qt::endl;
        return 2;
    }
    invalidFile.close();

    VitreousWindow window(previousPath);
    auto* canvas = window.findChild<ImageCanvas*>(
        QStringLiteral("vitreousImageCanvas"));
    auto* hud = window.findChild<QLabel*>(QStringLiteral("vitreousHud"));
    if (!canvas || !hud || canvas->currentPixmap().isNull()) {
        error << "ASYNC_ARTIFACT_STATE FAIL: prior artifact did not load"
              << Qt::endl;
        return 2;
    }

    const quint64 oldGeneration = VitreousAsyncProbe::generation(window);
    QPixmap staleGif(48, 48);
    staleGif.fill(QColor(QStringLiteral("#FF1106")));
    QImage stalePdf(48, 48, QImage::Format_RGB32);
    stalePdf.fill(QColor(QStringLiteral("#00FF00")));
    bool callbackRan = false;

    // Queue both representative stale-pixel commits while the old artifact
    // still owns the window, then synchronously replace it with an error slate
    // before Qt delivers the callbacks.
    QTimer::singleShot(0, &window,
        [&window, oldGeneration, staleGif, stalePdf, &callbackRan]() {
            callbackRan = true;
            VitreousAsyncProbe::setGifMode(window, true);
            VitreousAsyncProbe::commitGif(window, staleGif, oldGeneration);
            VitreousAsyncProbe::setGifMode(window, false);
            VitreousAsyncProbe::commitPage(window, stalePdf, 0, 0,
                                           oldGeneration);
        });

    QKeyEvent nextEvent(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &nextEvent);
    const quint64 currentGeneration = VitreousAsyncProbe::generation(window);
    const QPixmap failureBeforeCallbacks = canvas->currentPixmap();
    app.processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    app.processEvents();
    const QPixmap failureAfterCallbacks = canvas->currentPixmap();

    QStringList failures;
    if (!callbackRan)
        failures << QStringLiteral("queued stale callbacks did not run");
    if (currentGeneration == oldGeneration ||
        !VitreousAsyncProbe::accepts(window, currentGeneration) ||
        VitreousAsyncProbe::accepts(window, oldGeneration)) {
        failures << QStringLiteral("artifact generation ownership is incoherent");
    }
    if (failureBeforeCallbacks.isNull() || failureAfterCallbacks.isNull() ||
        failureBeforeCallbacks.cacheKey() != failureAfterCallbacks.cacheKey()) {
        failures << QStringLiteral("stale callback replaced error-slate pixels");
    }
    if (window.property("vitreousArtifactState").toString() !=
        QStringLiteral("load_error")) {
        failures << QStringLiteral("stale callback changed artifact state");
    }
    if (!window.windowTitle().contains(invalidName) ||
        !window.windowTitle().contains(QStringLiteral("LOAD FAILED")) ||
        !hud->text().contains(invalidName)) {
        failures << QStringLiteral("stale callback changed title or HUD state");
    }
    if (!VitreousAsyncProbe::verifyBusyOwnership(window)) {
        failures << QStringLiteral("older worker released newer busy slot");
    }

    // A real open-document sequence supplies both a positive control and a
    // same-page stale completion. Unlike the error-slate case, every document
    // mode/cache predicate is true; removing the generation guard would paint
    // the red probe and insert its unique cache bucket.
    const QString pdfDirectory = QDir(temp.path()).filePath(
        QStringLiteral("pdf_sequence"));
    const QString firstPdf = QDir(pdfDirectory).filePath(
        QStringLiteral("a_first.pdf"));
    const QString secondPdf = QDir(pdfDirectory).filePath(
        QStringLiteral("b_second.pdf"));
    if (!QDir().mkpath(pdfDirectory) ||
        !QFile::copy(validPdfFixture, firstPdf) ||
        !QFile::copy(validPdfFixture, secondPdf)) {
        failures << QStringLiteral("valid PDF sequence fixtures");
    } else {
        VitreousWindow pdfWindow(firstPdf);
        auto* pdfCanvas = pdfWindow.findChild<ImageCanvas*>(
            QStringLiteral("vitreousImageCanvas"));
        if (!pdfCanvas || !VitreousAsyncProbe::isOpenDocument(pdfWindow) ||
            VitreousAsyncProbe::pageCount(pdfWindow) < 2) {
            failures << QStringLiteral("valid multi-page PDF did not load");
        } else {
            const quint64 pdfOldGeneration =
                VitreousAsyncProbe::generation(pdfWindow);
            constexpr int positiveBucket = 701;
            constexpr int staleBucket = 709;
            QImage positivePage(52, 52, QImage::Format_RGB32);
            positivePage.fill(QColor(QStringLiteral("#00AA55")));
            VitreousAsyncProbe::commitPage(
                pdfWindow, positivePage, 0, positiveBucket,
                pdfOldGeneration);
            if (!VitreousAsyncProbe::cacheContains(
                    pdfWindow, 0, positiveBucket) ||
                pdfCanvas->currentPixmap().toImage().pixelColor(0, 0) !=
                    QColor(QStringLiteral("#00AA55"))) {
                failures << QStringLiteral(
                    "current-generation PDF positive control did not commit");
            }

            const int rerasterBucket =
                VitreousAsyncProbe::bucketForZoom(3.0f);
            if (!VitreousAsyncProbe::startReraster(pdfWindow, 3.0)) {
                failures << QStringLiteral("real reraster worker did not start");
            }

            // This is the production arrow-key page-navigation worker path,
            // queued before a forced playlist transition to the next PDF.
            QKeyEvent pageEvent(QEvent::KeyPress, Qt::Key_Right,
                                Qt::NoModifier);
            QCoreApplication::sendEvent(&pdfWindow, &pageEvent);
            if (!VitreousAsyncProbe::pageNavInFlight(pdfWindow)) {
                failures << QStringLiteral(
                    "real page-navigation worker did not start");
            }

            QImage stalePage(52, 52, QImage::Format_RGB32);
            stalePage.fill(QColor(QStringLiteral("#FF1106")));
            bool pdfCallbackRan = false;
            QKeyEvent nextPdfEvent(QEvent::KeyPress, Qt::Key_Right,
                                   Qt::ShiftModifier);
            QCoreApplication::sendEvent(&pdfWindow, &nextPdfEvent);
            const quint64 pdfNewGeneration =
                VitreousAsyncProbe::generation(pdfWindow);
            // Queue the same-page stale commit only after the replacement is
            // fully open. Mode, page, and cache predicates are all valid for
            // the new PDF, leaving generation as the decisive guard.
            QTimer::singleShot(0, &pdfWindow,
                [&pdfWindow, pdfOldGeneration, stalePage,
                 &pdfCallbackRan]() {
                    pdfCallbackRan = true;
                    VitreousAsyncProbe::commitPage(
                        pdfWindow, stalePage, 0, staleBucket,
                        pdfOldGeneration);
                });
            const QPixmap secondBeforeCallbacks = pdfCanvas->currentPixmap();
            app.processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            app.processEvents();
            const QPixmap secondAfterCallbacks = pdfCanvas->currentPixmap();

            if (!pdfCallbackRan)
                failures << QStringLiteral("queued valid-PDF callback did not run");
            if (pdfNewGeneration == pdfOldGeneration ||
                !VitreousAsyncProbe::isOpenDocument(pdfWindow)) {
                failures << QStringLiteral("PDF replacement generation/mode");
            }
            if (VitreousAsyncProbe::cacheContains(pdfWindow, 0, staleBucket) ||
                VitreousAsyncProbe::cacheContains(pdfWindow, 0,
                                                  rerasterBucket)) {
                failures << QStringLiteral(
                    "stale PDF completion populated replacement cache");
            }
            if (secondBeforeCallbacks.isNull() ||
                secondAfterCallbacks.isNull() ||
                secondBeforeCallbacks.cacheKey() !=
                    secondAfterCallbacks.cacheKey() ||
                secondAfterCallbacks.toImage().pixelColor(0, 0) ==
                    QColor(QStringLiteral("#FF1106"))) {
                failures << QStringLiteral(
                    "stale PDF completion replaced replacement pixels");
            }
            if (!pdfWindow.windowTitle().contains(
                    QStringLiteral("b_second.pdf"))) {
                failures << QStringLiteral(
                    "PDF replacement title did not remain current");
            }
        }
    }

    // Rapid animated-GIF transitions exercise abort, retained ownership, and
    // destructor joining. A surviving image-plugin read is allowed to outlast
    // the two-second interactive stop budget, but it may never become an
    // untracked running QThread child.
    const QString gifDirectory = QDir(temp.path()).filePath(
        QStringLiteral("gif_sequence"));
    const QString firstGif = QDir(gifDirectory).filePath(
        QStringLiteral("a_first.gif"));
    const QString secondGif = QDir(gifDirectory).filePath(
        QStringLiteral("b_second.gif"));
    if (!QDir().mkpath(gifDirectory) ||
        !QFile::copy(animatedGifFixture, firstGif) ||
        !QFile::copy(animatedGifFixture, secondGif)) {
        failures << QStringLiteral("animated GIF sequence fixtures");
    } else {
        {
            VitreousWindow gifWindow(firstGif);
            if (!VitreousAsyncProbe::isGif(gifWindow))
                failures << QStringLiteral("animated GIF did not enter Orthus");
            for (int index = 0; index < 3; ++index) {
                QKeyEvent transition(
                    QEvent::KeyPress,
                    index % 2 == 0 ? Qt::Key_Right : Qt::Key_Left,
                    Qt::ShiftModifier);
                QCoreApplication::sendEvent(&gifWindow, &transition);
            }
            app.processEvents();
            auto* gifCanvas = gifWindow.findChild<ImageCanvas*>(
                QStringLiteral("vitreousImageCanvas"));
            if (!gifCanvas || gifCanvas->currentPixmap().isNull())
                failures << QStringLiteral("rapid GIF transition lost pixels");
        }  // destructor must join every retained decoder here
    }

    if (!failures.isEmpty()) {
        for (const QString& failure : failures)
            error << "ASYNC_ARTIFACT_STATE FAIL: " << failure << Qt::endl;
        return 2;
    }

    output << "ASYNC_ARTIFACT_STATE PASS: error, valid-PDF, real-worker, and "
              "rapid-GIF transitions preserved generation and thread ownership"
           << Qt::endl;
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    // Capture args before QApplication processes them.
    //
    // On Windows, the C-runtime argv is encoded in the system ANSI
    // codepage (CP-1252 on Western installs), which cannot represent
    // characters like the squircle U+2299, phi, sqrt, etc. that appear
    // in canonical ARMISTICE artifact filenames. Using fromLocal8Bit()
    // here mojibakes those characters and the file-existence check
    // below fails, causing Vitreous to fall back to launcher mode.
    //
    // Fix: pull the proper Unicode command line directly from the
    // Win32 API. CommandLineToArgvW handles quoting and Unicode in
    // the same way the kernel does for double-clicked file
    // associations and drag-drop targets.
    QStringList rawArgs;
#ifdef Q_OS_WIN
    {
        int wargc = 0;
        LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
        if (wargv) {
            for (int i = 1; i < wargc; ++i)
                rawArgs.append(QString::fromWCharArray(wargv[i]));
            LocalFree(wargv);
        } else {
            // Fallback: ANSI argv (will not survive non-CP-1252 chars)
            for (int i = 1; i < argc; ++i)
                rawArgs.append(QString::fromLocal8Bit(argv[i]));
        }
    }
#else
    for (int i = 1; i < argc; ++i)
        rawArgs.append(QString::fromLocal8Bit(argv[i]));
#endif

    // HiDPI: PassThrough prevents Qt from rounding scale factors
    // (matches Python: setHighDpiScaleFactorRoundingPolicy(PassThrough))
    QApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);
    app.setApplicationName("Vitreous");
    app.setOrganizationName("Armistice");
    if (!Armistice::Runtime::initialize(QStringLiteral("vitreous"))) {
        QTextStream(stderr) << Armistice::Runtime::error() << Qt::endl;
        return 2;
    }
    app.setApplicationDisplayName("VITREOUS // The Interpreter");

    if (rawArgs.contains(QStringLiteral("--verify-portable-logging"))) {
        QString error;
        const bool ok = verifyPortableLogging(&error);
        QTextStream(ok ? stdout : stderr) << (ok ? "PORTABLE_LOGGING PASS" :
            "PORTABLE_LOGGING FAIL: " + error) << Qt::endl;
        return ok ? 0 : 2;
    }
    const int filmstripArgument = rawArgs.indexOf(QStringLiteral("--verify-filmstrip"));
    if (filmstripArgument >= 0 ||
        rawArgs.contains(QStringLiteral("--verify-print-output"))) {
        const bool filmstrip = filmstripArgument >= 0;
        const QString heicFixture = filmstrip ? rawArgs.value(filmstripArgument + 1) : QString();
        QString error;
        const bool ok = filmstrip ? verifyFilmstrip(&error, heicFixture) : verifyPrintOutput(&error);
        QTextStream status(ok ? stdout : stderr);
        status << (filmstrip ? "FILMSTRIP " : "PRINT_OUTPUT ")
               << (ok ? "PASS" : "FAIL: " + error);
        if (ok && !heicFixture.isEmpty()) status << ": HEIC thumbnail";
        status << Qt::endl;
        return ok ? 0 : 2;
    }
    if (rawArgs.contains(QStringLiteral("--verify-graphics"))) {
        QString diagnostic;
        const bool available = ModelCanvas::graphicsAvailable(&diagnostic);
        QTextStream(stdout) << "GRAPHICS " << (available ? "AVAILABLE: " : "UNAVAILABLE: ")
                            << diagnostic << Qt::endl;
        return 0;
    }
    const int verifyDecoderIndex =
        rawArgs.indexOf(QStringLiteral("--verify-decoder"));
    if (verifyDecoderIndex >= 0) {
        const int remaining = rawArgs.size() - verifyDecoderIndex - 1;
        if (remaining < 1 || remaining > 2) {
            QTextStream(stderr)
                << "DECODER_VERIFY FAIL: expected <fixture> [output.png]"
                << Qt::endl;
            return 64;
        }
        return verifyDecoder(rawArgs.at(verifyDecoderIndex + 1),
            remaining == 2 ? rawArgs.at(verifyDecoderIndex + 2) : QString());
    }

    const int verifyModelWindowIndex =
        rawArgs.indexOf(QStringLiteral("--verify-model-window-state"));
    if (verifyModelWindowIndex >= 0) {
        if (verifyModelWindowIndex + 1 >= rawArgs.size()) {
            QTextStream(stderr)
                << "MODEL_WINDOW_STATE FAIL: missing valid STL fixture"
                << Qt::endl;
            return 64;
        }
        return verifyModelFailureWindowState(app, QFileInfo(
            rawArgs.at(verifyModelWindowIndex + 1)).absoluteFilePath());
    }
    if (rawArgs.contains(QStringLiteral("--verify-artifact-window-state")))
        return verifyArtifactFailureWindowState(app);
    if (rawArgs.contains(QStringLiteral("--verify-navigation-focus")))
        return verifyNavigationFocus(app);
    if (rawArgs.contains(QStringLiteral("--verify-file-selection")))
        return verifyFileSelection(app);
    const int verifyAsyncIndex =
        rawArgs.indexOf(QStringLiteral("--verify-async-artifact-state"));
    if (verifyAsyncIndex >= 0) {
        if (verifyAsyncIndex + 2 >= rawArgs.size()) {
            QTextStream(stderr)
                << "ASYNC_ARTIFACT_STATE FAIL: missing PDF/GIF fixtures"
                << Qt::endl;
            return 64;
        }
        return verifyAsyncArtifactGeneration(
            app,
            QFileInfo(rawArgs.at(verifyAsyncIndex + 1)).absoluteFilePath(),
            QFileInfo(rawArgs.at(verifyAsyncIndex + 2)).absoluteFilePath());
    }

    // Hidden nonvisual contract probe. This instantiates the production
    // ModelCanvas and routes through its real loader without showing a window
    // or creating an OpenGL context. Build/CI harnesses use the exit code to
    // prove that each advertised model format still reaches a valid mesh.
    const int verifyModelIndex =
        rawArgs.indexOf(QStringLiteral("--verify-model"));
    if (verifyModelIndex >= 0) {
        QTextStream output(stdout);
        QTextStream error(stderr);
        if (verifyModelIndex + 1 >= rawArgs.size()) {
            error << "MODEL_VERIFY FAIL: missing path" << Qt::endl;
            return 64;
        }

        const QString modelPath = QFileInfo(
            rawArgs.at(verifyModelIndex + 1)).absoluteFilePath();
        ModelCanvas canvas;
        if (!canvas.loadMesh(modelPath)) {
            error << "MODEL_VERIFY FAIL: " << canvas.lastError()
                  << Qt::endl;
            return 2;
        }

        output << "MODEL_VERIFY PASS: "
               << QFileInfo(modelPath).suffix().toUpper()
               << " vertices=" << canvas.vertexCount()
               << " faces=" << canvas.faceCount() << Qt::endl;
        if (!canvas.lastDiagnostic().isEmpty()) {
            output << "MODEL_VERIFY NOTE: " << canvas.lastDiagnostic()
                   << Qt::endl;
        }
        return 0;
    }

    // The single-file build uses the same ICO for its windows and shell entry.
    QIcon vitreousIcon;
    const QStringList icoCandidates {
        Armistice::Paths::projectPath(QStringLiteral("FERRUM/CORE/ico/vitreous.ico")),
        QCoreApplication::applicationDirPath() + "/vitreous.ico",
        Armistice::Paths::projectPath(QStringLiteral("FERRUM/COMPLETE/vitreous/vitreous.ico")),
        QStringLiteral(":/vitreous/vitreous_resolved.ico"),
    };
    for (const QString& p : icoCandidates) {
        if (p.isEmpty() || !QFileInfo::exists(p)) continue;
        vitreousIcon = QIcon(p);
        if (!vitreousIcon.isNull()) break;
    }
    if (vitreousIcon.isNull()) {
        vitreousIcon = Armistice::tensorIcon(
            Armistice::identityColors("INTERPRES").first);
    }
    app.setWindowIcon(vitreousIcon);

    const bool graphicsWindow = rawArgs.contains(QStringLiteral("--verify-window-graphics"));
    const int runtimeTest = rawArgs.indexOf(graphicsWindow ? QStringLiteral("--verify-window-graphics")
                                                          : QStringLiteral("--verify-window-runtime"));
    if (runtimeTest >= 0) {
        if (runtimeTest + 2 >= rawArgs.size()) return 64;
        QString error;
        const bool ok = graphicsWindow
            ? verifyWindowGraphics(rawArgs.at(runtimeTest + 1), rawArgs.at(runtimeTest + 2), &error)
            : verifyWindowRuntime(rawArgs.at(runtimeTest + 1), rawArgs.at(runtimeTest + 2), &error);
        QTextStream(ok ? stdout : stderr) << (graphicsWindow ? "WINDOW_GRAPHICS " : "WINDOW_RUNTIME ")
            << (ok ? "PASS" : "FAIL: " + error) << Qt::endl;
        return ok ? 0 : 2;
    }

    app.setStyleSheet(Armistice::mundaneCss());
    const int tabsVerify = rawArgs.indexOf(QStringLiteral("--verify-tabs"));
    if (tabsVerify >= 0)
        return tabsVerify + 2 < rawArgs.size()
            ? verifyVitreousTabs(app, rawArgs.at(tabsVerify + 1), rawArgs.at(tabsVerify + 2)) : 64;
    const int helpVerify = rawArgs.indexOf(QStringLiteral("--verify-help-overlay"));
    if (helpVerify >= 0)
        return helpVerify + 1 < rawArgs.size()
            ? verifyHelpOverlay(app, rawArgs.at(helpVerify + 1)) : 64;
    const int helpPreview = rawArgs.indexOf(QStringLiteral("--preview-help"));
    if (helpPreview >= 0) {
        if (helpPreview + 2 >= rawArgs.size()) return 64;
        return previewHelp(app, rawArgs.at(helpPreview + 1), rawArgs.at(helpPreview + 2),
            helpPreview + 3 < rawArgs.size() ? rawArgs.at(helpPreview + 3).toInt() : 1280,
            helpPreview + 4 < rawArgs.size() ? rawArgs.at(helpPreview + 4).toInt() : 860,
            helpPreview + 5 < rawArgs.size() ? rawArgs.at(helpPreview + 5).toInt() : 0);
    }
    const QString applicationData = Armistice::Runtime::isPortable()
        ? Armistice::Runtime::portableDirectory(QStringLiteral("logs"))
        : QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    Armistice::Logger::init("VITREOUS", applicationData.isEmpty()
        ? QString() : (Armistice::Runtime::isPortable() ? applicationData
            : QDir(applicationData).filePath(QStringLiteral("logs"))));
    // The multi-page MuPDF leak that motivated forcing DEBUG here was
    // closed by the bridge fz_always pass on 2026-05-10. Default log
    // level (LV_INFO) is appropriate again. Opt IN to DEBUG with
    // VITREOUS_DEBUG=1 for the next hunt.
    if (qEnvironmentVariable("VITREOUS_DEBUG") == "1") {
        Armistice::Logger::setMinLevel(Armistice::Logger::LV_DEBUG);
    }

    // Preserve every Explorer/command-line file argument, including Unicode.
    QStringList targetFiles;
    for (const QString& arg : rawArgs) {
        const QFileInfo file(arg);
        if (file.isFile()) targetFiles.append(file.absoluteFilePath());
    }

    /* Harness runs (contact sheet, gauntlet, chat smoke) auto-advance the
     * launcher, which would fire the modal file picker below with nobody
     * to dismiss it — the 2026-06-12 gauntlet TIMEOUT. Under any harness
     * env, skip every modal and boot the main window empty instead. */
    const bool harnessDriven =
        qEnvironmentVariableIsSet("ARMISTICE_AUTO_GRAB") ||
        qEnvironmentVariableIsSet("ARMISTICE_AUTO_EXERCISE") ||
        qEnvironmentVariableIsSet("ARMISTICE_AUTO_CHAT") ||
        qEnvironmentVariableIsSet("ARMISTICE_AUTO_CHAT_SCRIPT");

    // Verification/capture processes must never feed fixtures into a user's
    // live workspace. Production launches share a user/session-scoped pipe.
    VitreousInstance instance;
    if (!harnessDriven) {
        const auto result = instance.startOrForward(targetFiles);
        if (result == VitreousInstance::Result::Forwarded) return 0;
        if (result == VitreousInstance::Result::Failed) {
            QMessageBox::warning(nullptr, QStringLiteral("Vitreous"), instance.errorString());
            return 1;
        }
    }
    std::unique_ptr<VitreousWorkspace> workspace;
    QPointer<ArmisticeLauncher> activeLauncher;
    auto openWorkspace = [&](const QStringList& paths) {
        if (!workspace) {
            workspace = std::make_unique<VitreousWorkspace>();
            workspace->setWindowIcon(vitreousIcon);
        }
        workspace->openFiles(paths);
        workspace->activateWorkspace();
        if (activeLauncher) activeLauncher->close();
    };
    QObject::connect(&instance, &VitreousInstance::openRequested, &app, openWorkspace);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &instance, [&] {
        instance.stop();
        QObject::disconnect(&instance, nullptr, &app, nullptr);
    });
    if (!targetFiles.isEmpty() || harnessDriven ||
        rawArgs.contains(QStringLiteral("--no-launcher")) ||
        qEnvironmentVariableIsSet("ARMISTICE_NO_LAUNCHER")) {
        openWorkspace(targetFiles);
        return app.exec();
    }

    // Vitreous launcher -- overrides launchAction to show file picker
    class VitreousLauncher : public ArmisticeLauncher {
    public:
        VitreousLauncher(bool harness) : ArmisticeLauncher(
            "ARMISTICE // VITREOUS",
            "THE INTERPRETER",
            "INTERPRES",
            "[1] INITIALIZE SEQUENCE"), m_harness(harness) {}
        void launchAction() override {
            if (m_harness) {        // no modals on the harness path
                emit launched(QString());
                close();
                return;
            }
            QString path = QFileDialog::getOpenFileName(this,
                "VITREOUS // SELECT ARTIFACT", QString(),
                Formats::allFilters().join(QStringLiteral(";;")));
            if (!path.isEmpty()) {
                emit launched(path);
                close();
            }
        }
    private:
        bool m_harness = false;
    };

    auto* launcher = new VitreousLauncher(harnessDriven);
    activeLauncher = launcher;
    launcher->setAttribute(Qt::WA_DeleteOnClose);

    // When launcher picks a file, open the main window
    QObject::connect(launcher, &ArmisticeLauncher::launched,
                     [&openWorkspace](const QString& filepath) {
        openWorkspace(filepath.isEmpty() ? QStringList{} : QStringList{filepath});
    });

    launcher->show();
    return app.exec();
}
