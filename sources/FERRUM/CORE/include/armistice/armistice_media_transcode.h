/*
 * ARMISTICE MEDIA TRANSCODE -- shared, bundled-media export backend.
 *
 * All child processes resolve to ARMISTICE's canonical in-tree FFmpeg tools.
 * Publication is collision-safe and atomic through NewFileTransaction.
 *
 * ARMISTICE Protocol // FERRUM / CORE
 */
#pragma once

#include <QString>
#include <QtGlobal>

#include <functional>

namespace Armistice {

enum class GifProfile {
    CrispUi,
    Balanced,
    SmoothMotion,
    Tiny,
};

struct MediaInfo {
    bool valid = false;
    QString error;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    double durationSeconds = 0.0;
};

struct MediaExportSpec {
    QString sourcePath;
    QString destinationPath;
    GifProfile profile = GifProfile::Balanced;
    qint64 targetBytes = 0;
    int maxWidth = 0;
    double maxFps = 0.0;
    bool coalesceStaticFrames = false;
};

struct MediaExportResult {
    bool ok = false;
    QString error;
    QString outputPath;
    qint64 bytes = 0;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    int colors = 0;
    int attempts = 0;
    bool targetMet = false;
};

using MediaProgressFn =
    std::function<void(int pct, const QString& status)>;
using MediaCancelFn = std::function<bool()>;

QString canonicalFfmpegPath();
QString canonicalFfprobePath();

MediaInfo probeMedia(
    const QString& sourcePath,
    const MediaCancelFn& isCancelled = {});

MediaExportResult exportOptimizedGif(
    const MediaExportSpec& spec,
    const MediaProgressFn& progress = {},
    const MediaCancelFn& isCancelled = {});

MediaExportResult exportH264Mp4(
    const MediaExportSpec& spec,
    const MediaProgressFn& progress = {},
    const MediaCancelFn& isCancelled = {});

MediaExportResult exportAnimatedWebp(
    const MediaExportSpec& spec,
    const MediaProgressFn& progress = {},
    const MediaCancelFn& isCancelled = {});

QString gifProfileName(GifProfile profile);

}  // namespace Armistice
