#include "vitreous_window_test.h"
#include "vitreous_window.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QKeyEvent>
#include <QTimer>

struct VitreousWindowProbe {
    static void open(VitreousWindow& window, const QString& path) {
        window.m_playlist.expand(path);
        window.loadCurrent(true);
    }
    static QPixmap output(VitreousWindow& window) { return window.snapshotForOutput(); }
    static void selectText(VitreousWindow& window) { window.m_selectionText = "old PDF selection"; }
    static QString text(const VitreousWindow& window) { return window.m_selectionText; }
    static bool singleView(const VitreousWindow& window) {
        return window.m_viewStack->currentWidget() == window.m_canvas &&
               !window.m_compareMode;
    }
    static void compare(VitreousWindow& window, const QPixmap& left, const QPixmap& right) {
        window.m_compareView->setLeft(left, "A");
        window.m_compareView->setRight(right, "B");
        window.m_viewStack->setCurrentWidget(window.m_compareView);
        window.m_compareView->resize(800, 400);
    }
};

bool verifyWindowRuntime(const QString& modelFixture, const QString& pdfFixture,
                         QString* error)
{
    auto require = [&](bool condition, const QString& message) {
        if (!condition && error) *error = message;
        return condition;
    };
#ifdef Q_OS_WIN
    const QIcon embeddedIcon(QStringLiteral(":/vitreous/vitreous_resolved.ico"));
    const QImage expectedIcon = embeddedIcon.pixmap(32, 32).toImage();
    if (!require(!expectedIcon.isNull() && QApplication::windowIcon().pixmap(32, 32).toImage() == expectedIcon,
                 QStringLiteral("the window uses the embedded VITREOUS icon"))) return false;
#endif
    struct EnvironmentGuard {
        bool set = qEnvironmentVariableIsSet("VITREOUS_DISABLE_3D");
        QByteArray old = qgetenv("VITREOUS_DISABLE_3D");
        ~EnvironmentGuard() {
            if (set) qputenv("VITREOUS_DISABLE_3D", old);
            else qunsetenv("VITREOUS_DISABLE_3D");
        }
    } guard;
    qputenv("VITREOUS_DISABLE_3D", "1");
    QTemporaryDir temp(QDir::tempPath() + "/vitreous_window_runtime_XXXXXX");
    if (!require(temp.isValid(), "temporary directory")) return false;
    const QString imagePath = QDir(temp.path()).filePath("image.ppm");
    QImage original(80, 40, QImage::Format_RGB32);
    original.fill(QColor("#C03050"));
    if (!require(original.save(imagePath, "PPM"), "image fixture")) return false;
    VitreousWindow window(imagePath);
    awaitVitreousLoad(window);
    if (!require(window.findChildren<QOpenGLWidget*>().isEmpty() &&
                 VitreousWindowProbe::output(window).toImage().pixelColor(0, 0) == QColor("#C03050"),
                 "raster view must have no GL child and correct copy/print pixels")) return false;
    auto* hud = window.findChild<QLabel*>("vitreousHud");
    auto* bottomBar = window.findChild<QWidget*>("vitreousBottomBar");
    if (!require(hud && !hud->isHidden() && bottomBar && !bottomBar->isHidden(),
                 "floating HUD and bottom bar must start shown")) return false;
    auto pressHudKey = [&](bool repeat = false) {
        QKeyEvent event(QEvent::KeyPress, Qt::Key_I, Qt::NoModifier,
                        QStringLiteral("i"), repeat, 1);
        QCoreApplication::sendEvent(&window, &event);
    };
    pressHudKey();
    if (!require(hud->isHidden() && !bottomBar->isHidden(),
                 "I must hide only the floating HUD, leaving the bottom bar shown")) return false;
    pressHudKey(true);
    if (!require(hud->isHidden(), "held I must not toggle the hidden HUD back on")) return false;
    VitreousWindowProbe::open(window, modelFixture);
    if (!require(window.findChildren<QOpenGLWidget*>().isEmpty() &&
                 window.property("vitreousArtifactState").toString() == "load_error" &&
                 window.findChild<QLabel*>("vitreousHud")->text().contains("3D UNAVAILABLE") &&
                 VitreousWindowProbe::output(window).isNull(),
                 "disabled 3D must show an error and never copy the previous image")) return false;
    if (!require(hud->isHidden() && !bottomBar->isHidden(),
                 "load failure must not resurrect the hidden floating HUD")) return false;
    VitreousWindowProbe::open(window, pdfFixture);
    if (!require(window.findChildren<QOpenGLWidget*>().isEmpty() &&
                 window.property("vitreousArtifactState").toString() == "ready" &&
                 !VitreousWindowProbe::output(window).isNull(),
                 "PDF recovery without GL")) return false;
    if (!require(hud->isHidden(), "opening a PDF must preserve the hidden HUD choice")) return false;
    VitreousWindowProbe::selectText(window);
    const QString textPath = QDir(temp.path()).filePath("current.txt");
    QFile textFile(textPath);
    if (!require(textFile.open(QIODevice::WriteOnly) && textFile.write("current text\n") > 0,
                 "text fixture")) return false;
    textFile.close();
    VitreousWindowProbe::open(window, textPath);
    if (!require(VitreousWindowProbe::text(window).isEmpty() &&
                 !VitreousWindowProbe::output(window).isNull(),
                 "text file inherited a previous PDF clipboard selection")) return false;
    VitreousWindowProbe::open(window, imagePath);
    awaitVitreousLoad(window);
    if (!require(hud->isHidden(), "opening a new image must preserve the hidden HUD choice")) return false;
    QPixmap left(80, 40), right(80, 40);
    left.fill(QColor("#C03050")); right.fill(QColor("#20B060"));
    VitreousWindowProbe::compare(window, left, right);
    const QImage comparison = VitreousWindowProbe::output(window).toImage();
    int leftPixels = 0, rightPixels = 0;
    for (int y = 0; y < comparison.height(); ++y) {
        for (int x = 0; x < comparison.width(); ++x) {
            const QColor pixel = comparison.pixelColor(x, y);
            leftPixels += pixel == QColor("#C03050");
            rightPixels += pixel == QColor("#20B060");
        }
    }
    if (!require(leftPixels > 0 && rightPixels > 0,
                 "comparison output must contain both visible images")) return false;
    QKeyEvent exitCompare(QEvent::KeyPress, Qt::Key_V, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &exitCompare);
    if (!require(VitreousWindowProbe::singleView(window) &&
                 VitreousWindowProbe::output(window).toImage()
                     .convertToFormat(original.format()) == original,
                 "V must exit comparison without starting a new comparison")) return false;
    VitreousWindowProbe::open(window, imagePath);
    awaitVitreousLoad(window);
    if (!require(window.findChildren<QOpenGLWidget*>().isEmpty() &&
                 VitreousWindowProbe::output(window).size() == QSize(80, 40),
                 "single-image recovery after comparison")) return false;
    if (!require(hud->isHidden(), "image navigation and comparison must not resurrect the hidden HUD")) return false;
    pressHudKey();
    if (!require(!hud->isHidden() && !bottomBar->isHidden(),
                 "I must restore the floating HUD without changing the bottom bar")) return false;
    pressHudKey(true);
    return require(!hud->isHidden(), "held I must not toggle the visible HUD off");
}

bool verifyWindowGraphics(const QString& modelFixture, const QString& pdfFixture,
                          QString* error)
{
    auto require = [&](bool condition, const QString& message) {
        if (!condition && error) *error = message;
        return condition;
    };
    QString diagnostic;
    if (!require(ModelCanvas::graphicsAvailable(&diagnostic),
                 "graphics unavailable: " + diagnostic)) return false;
    QTemporaryDir temp(QDir::tempPath() + "/vitreous_window_graphics_XXXXXX");
    if (!require(temp.isValid(), "temporary directory")) return false;
    const QString imagePath = QDir(temp.path()).filePath("image.ppm");
    QImage original(80, 40, QImage::Format_RGB32);
    original.fill(QColor("#C03050"));
    if (!require(original.save(imagePath, "PPM"), "image fixture")) return false;
    auto draw = [] {
        QEventLoop loop;
        QTimer::singleShot(250, &loop, &QEventLoop::quit);
        loop.exec();
    };
    VitreousWindow window(imagePath);
    awaitVitreousLoad(window);
    window.resize(640, 480);
    window.setAttribute(Qt::WA_ShowWithoutActivating);
    window.show();
    draw();
    // Repeatedly add and remove the real GL child on a shown native window.
    for (int cycle = 0; cycle < 2; ++cycle) {
        VitreousWindowProbe::open(window, modelFixture);
        auto* canvas = window.findChild<ModelCanvas*>();
        if (!require(canvas != nullptr, "model canvas missing")) return false;
        canvas->toggleGrid();
        draw();
        const QImage model = VitreousWindowProbe::output(window).toImage();
        if (!require(window.property("vitreousArtifactState").toString() == "ready_model" &&
                     window.findChildren<QOpenGLWidget*>().size() == 1 && !model.isNull(),
                     "model view or framebuffer capture failed")) return false;
        const QColor first = model.pixelColor(0, 0);
        bool content = false;
        for (int y = 0; y < model.height() && !content; y += 3)
            for (int x = 0; x < model.width(); x += 3)
                if (model.pixelColor(x, y) != first) { content = true; break; }
        if (!require(content, "model framebuffer is a single blank color")) return false;
        VitreousWindowProbe::open(window, pdfFixture);
        draw();
        if (!require(window.findChildren<QOpenGLWidget*>().isEmpty() &&
                     window.property("vitreousArtifactState").toString() == "ready" &&
                     !window.grab().isNull() && !VitreousWindowProbe::output(window).isNull(),
                     "PDF capture after removing model failed")) return false;
        VitreousWindowProbe::open(window, imagePath);
    awaitVitreousLoad(window);
        draw();
        const QImage captured = window.grab().toImage();
        int imagePixels = 0;
        for (int y = 0; y < captured.height(); y += 3)
            for (int x = 0; x < captured.width(); x += 3)
                imagePixels += captured.pixelColor(x, y) == QColor("#C03050");
        if (!require(window.findChildren<QOpenGLWidget*>().isEmpty() && imagePixels >= 100 &&
                     VitreousWindowProbe::output(window).toImage().convertToFormat(original.format()) == original,
                     "image capture after removing model failed")) return false;
    }
    window.close();
    return true;
}
