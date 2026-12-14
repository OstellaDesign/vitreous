#include "vitreous_filmstrip_test.h"
#include "../src/filmstrip.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QResizeEvent>
#include <QSemaphore>

#include <atomic>
#include <memory>
#include <utility>

// Decoder injection is confined to this test friend, before the worker starts.
// Semaphores hold a decode open while real production request/teardown paths run.
struct VitreousFilmstripProbe {
    static void setDecoder(Filmstrip& strip, ThumbLoader::Decoder decoder) {
        QMutexLocker lock(&strip.m_loader->m_mutex);
        strip.m_loader->m_decoder = std::move(decoder);
    }

    static bool stopping(ThumbLoader* loader) {
        QMutexLocker lock(&loader->m_mutex);
        return loader->m_stopping;
    }

    static ThumbLoader* loader(Filmstrip& strip) { return strip.m_loader; }
    static quint64 generation(const Filmstrip& strip) {
        return strip.m_requestGeneration;
    }
    static QImage cached(const Filmstrip& strip, const QString& path) {
        return strip.m_thumbCache.value(path).toImage();
    }
    static int thumbnailSize() { return Filmstrip::THUMB_SIZE; }
    static void deliver(Filmstrip& strip, const QString& path,
                        const QImage& image, quint64 generation) {
        strip.onThumbReady(path, image, generation);
    }
    static bool currentFullyVisible(const Filmstrip& strip) {
        const int left = (strip.m_currentIndex - strip.m_scrollOffset)
                         * Filmstrip::THUMB_TOTAL + Filmstrip::THUMB_PAD;
        return left >= 0 && left + Filmstrip::THUMB_SIZE <= strip.width();
    }
};

namespace {

bool fail(QString* error, const QString& message) {
    if (error) *error = message;
    return false;
}

template <typename Predicate>
bool waitUntil(Predicate predicate, int timeoutMs = 2000) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    return predicate();
}

QImage coloredImage(Qt::GlobalColor color) {
    QImage image(16, 16, QImage::Format_RGB32);
    image.fill(color);
    return image;
}

bool verifyReplacement(QString* error) {
    QSemaphore started;
    QSemaphore release;
    std::atomic<bool> obsoleteSiblingDecoded{false};
    Filmstrip strip;
    VitreousFilmstripProbe::setDecoder(strip, [&](const QString& path, int) {
        if (path == QStringLiteral("slow")) {
            started.release();
            // A bounded fixture also lets a failed assertion tear down safely.
            release.tryAcquire(1, 3000);
        }
        if (path == QStringLiteral("obsolete_sibling"))
            obsoleteSiblingDecoded = true;
        return coloredImage(path == QStringLiteral("fresh") ? Qt::green : Qt::red);
    });
    strip.toggle();
    strip.setPlaylist({QStringLiteral("slow"), QStringLiteral("obsolete_sibling")}, 0);
    if (!started.tryAcquire(1, 2000)) {
        release.release();
        return fail(error, QStringLiteral("filmstrip: controlled decode did not start"));
    }
    const quint64 obsoleteGeneration = VitreousFilmstripProbe::generation(strip);
    strip.setPlaylist({QStringLiteral("fresh")}, 0);
    release.release();
    if (!waitUntil([&] {
            return !VitreousFilmstripProbe::cached(strip, QStringLiteral("fresh")).isNull();
        }))
        return fail(error, QStringLiteral("filmstrip: replacement request was lost"));
    if (obsoleteSiblingDecoded ||
        !VitreousFilmstripProbe::cached(strip, QStringLiteral("slow")).isNull())
        return fail(error, QStringLiteral("filmstrip: cancelled request published stale work"));

    // A result already queued before replacement can arrive after its decode
    // was cancelled. The GUI-side generation check must reject it too.
    VitreousFilmstripProbe::deliver(strip, QStringLiteral("fresh"),
                                    coloredImage(Qt::red), obsoleteGeneration);
    if (VitreousFilmstripProbe::cached(strip, QStringLiteral("fresh"))
            .pixelColor(0, 0) != QColor(Qt::green))
        return fail(error, QStringLiteral("filmstrip: stale queued thumbnail replaced current pixels"));
    const quint64 activeGeneration = VitreousFilmstripProbe::generation(strip);
    strip.toggle();
    VitreousFilmstripProbe::deliver(strip, QStringLiteral("fresh"),
                                    coloredImage(Qt::red), activeGeneration);
    if (VitreousFilmstripProbe::cached(strip, QStringLiteral("fresh"))
            .pixelColor(0, 0) != QColor(Qt::green))
        return fail(error, QStringLiteral("filmstrip: hidden strip accepted a cancelled result"));
    return true;
}

bool verifyShutdown(QString* error) {
    QSemaphore started;
    std::atomic<bool> observedStop{false};
    std::atomic<bool> decoderExited{false};
    auto strip = std::make_unique<Filmstrip>();
    ThumbLoader* loader = VitreousFilmstripProbe::loader(*strip);
    VitreousFilmstripProbe::setDecoder(*strip, [&](const QString&, int) {
        started.release();
        QElapsedTimer timer;
        timer.start();
        while (!VitreousFilmstripProbe::stopping(loader) && timer.elapsed() < 3000)
            QThread::msleep(1);
        observedStop = VitreousFilmstripProbe::stopping(loader);
        decoderExited = true;
        return coloredImage(Qt::red);
    });
    strip->toggle();
    strip->setPlaylist({QStringLiteral("held_until_shutdown")}, 0);
    if (!started.tryAcquire(1, 2000))
        return fail(error, QStringLiteral("filmstrip: shutdown fixture did not start"));
    strip.reset();
    if (!observedStop || !decoderExited)
        return fail(error, QStringLiteral("filmstrip: teardown did not cancel and join its decoder"));
    return true;
}

bool verifyVisibility(QString* error) {
    Filmstrip strip;
    VitreousFilmstripProbe::setDecoder(strip, [](const QString&, int) {
        return coloredImage(Qt::green);
    });
    QStringList paths;
    for (int i = 0; i < 20; ++i)
        paths.append(QStringLiteral("fixture_%1.png").arg(i));
    strip.resize(300, 90);
    strip.setPlaylist(paths, 19);
    strip.toggle();
    if (strip.currentIndex() != 19 || !VitreousFilmstripProbe::currentFullyVisible(strip))
        return fail(error, QStringLiteral("filmstrip: opening omitted the late selected item"));
    const QSize previous = strip.size();
    strip.resize(152, 90);
    QResizeEvent resized(strip.size(), previous);
    QCoreApplication::sendEvent(&strip, &resized);
    if (!VitreousFilmstripProbe::currentFullyVisible(strip))
        return fail(error, QStringLiteral("filmstrip: resize hid the selected item"));
    strip.setCurrentIndex(0);
    if (!VitreousFilmstripProbe::currentFullyVisible(strip))
        return fail(error, QStringLiteral("filmstrip: first-item navigation stayed scrolled"));
    strip.setPlaylist({}, 0);
    if (strip.currentIndex() != -1)
        return fail(error, QStringLiteral("filmstrip: empty playlist retained a selection"));
    return true;
}

bool verifyHeicThumbnail(const QString& path, QString* error) {
    const QString extension = QFileInfo(path).suffix().toLower();
    if (extension != QStringLiteral("heic") && extension != QStringLiteral("heif"))
        return fail(error, QStringLiteral("filmstrip: expected a HEIC or HEIF fixture"));

    Filmstrip strip;
    strip.resize(300, 90);
    strip.toggle();
    strip.setPlaylist({path}, 0);
    if (!waitUntil([&] { return !VitreousFilmstripProbe::cached(strip, path).isNull(); }, 8000))
        return fail(error, QStringLiteral("filmstrip: Windows did not decode the HEIC thumbnail"));

    const QSize size = VitreousFilmstripProbe::cached(strip, path).size();
    const int maxEdge = VitreousFilmstripProbe::thumbnailSize();
    if (size.width() > maxEdge || size.height() > maxEdge)
        return fail(error, QStringLiteral("filmstrip: HEIC thumbnail exceeded its size limit"));
    return true;
}

} // namespace

bool verifyFilmstrip(QString* error, const QString& heicFixture) {
    if (error) error->clear();
    return verifyReplacement(error) && verifyShutdown(error) && verifyVisibility(error) &&
           (heicFixture.isEmpty() || verifyHeicThumbnail(heicFixture, error));
}
