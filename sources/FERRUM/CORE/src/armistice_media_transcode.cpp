#include "armistice/armistice_media_transcode.h"

#include "armistice/armistice_bootstrap.h"
#include "armistice/armistice_output_plan.h"
#include "armistice/armistice_runtime.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QProcess>
#include <QStringList>
#include <QTemporaryDir>
#include <QVector>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Armistice {
namespace {

constexpr int kDiagnosticTailBytes = 32 * 1024;
constexpr int kProbeOutputBytes = 1024 * 1024;
constexpr int kProbeTimeoutMs = 15 * 1000;

struct ProcessResult {
    bool started = false;
    bool cancelled = false;
    bool timedOut = false;
    bool normalExit = false;
    int exitCode = -1;
    QString processError;
    QByteArray standardOutput;
    QByteArray diagnosticTail;
};

struct GifCandidate {
    int width = 0;
    double fps = 0.0;
    int colors = 256;
};

struct EncodedCandidate {
    QString path;
    qint64 bytes = 0;
    MediaInfo info;
    GifCandidate settings;
};

enum class ContainerKind {
    Gif,
    Mp4,
    Webp,
};

bool cancellationRequested(const MediaCancelFn& isCancelled)
{
    return isCancelled && isCancelled();
}

void reportProgress(const MediaProgressFn& progress,
                    int pct,
                    const QString& status)
{
    if (progress)
        progress(qBound(0, pct, 100), status);
}

void appendTail(QByteArray* destination,
                const QByteArray& bytes,
                int limit)
{
    if (!destination || bytes.isEmpty() || limit <= 0)
        return;
    if (bytes.size() >= limit) {
        *destination = bytes.right(limit);
        return;
    }
    destination->append(bytes);
    if (destination->size() > limit)
        destination->remove(0, destination->size() - limit);
}

void appendPrefix(QByteArray* destination,
                  const QByteArray& bytes,
                  int limit)
{
    if (!destination || bytes.isEmpty() || destination->size() >= limit)
        return;
    destination->append(bytes.left(limit - destination->size()));
}

void stopAndReap(QProcess* process)
{
    if (!process || process->state() == QProcess::NotRunning)
        return;
    process->terminate();
    if (!process->waitForFinished(1000)) {
        process->kill();
        process->waitForFinished(-1);
    }
}

ProcessResult runProcess(const QString& program,
                         const QStringList& arguments,
                         const QString& workingDirectory,
                         const MediaCancelFn& isCancelled,
                         int timeoutMs = 0)
{
    ProcessResult result;
    if (cancellationRequested(isCancelled)) {
        result.cancelled = true;
        return result;
    }

    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    if (!workingDirectory.isEmpty())
        process.setWorkingDirectory(workingDirectory);
    process.setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* arguments) {
            arguments->flags |= CREATE_NO_WINDOW;
            arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
            arguments->startupInfo->wShowWindow = SW_HIDE;
        });
#endif
    process.start();
    if (!process.waitForStarted(5000)) {
        result.processError = process.errorString();
        stopAndReap(&process);
        return result;
    }
    result.started = true;
    process.closeWriteChannel();

    QElapsedTimer elapsed;
    elapsed.start();
    const auto drain = [&]() {
        appendPrefix(&result.standardOutput,
                     process.readAllStandardOutput(),
                     kProbeOutputBytes);
        appendTail(&result.diagnosticTail,
                   process.readAllStandardError(),
                   kDiagnosticTailBytes);
    };

    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(75);
        drain();
        if (cancellationRequested(isCancelled)) {
            result.cancelled = true;
            stopAndReap(&process);
            drain();
            return result;
        }
        if (timeoutMs > 0 && elapsed.elapsed() >= timeoutMs) {
            result.timedOut = true;
            stopAndReap(&process);
            drain();
            return result;
        }
    }
    drain();
    result.normalExit = process.exitStatus() == QProcess::NormalExit;
    result.exitCode = process.exitCode();
    result.processError = process.errorString();
    return result;
}

QString diagnosticText(const QString& operation,
                       const ProcessResult& process)
{
    if (process.cancelled)
        return QStringLiteral("%1 cancelled").arg(operation);
    if (process.timedOut)
        return QStringLiteral("%1 timed out").arg(operation);
    if (!process.started) {
        return QStringLiteral("%1 could not start: %2")
            .arg(operation,
                 process.processError.isEmpty()
                     ? QStringLiteral("unknown process error")
                     : process.processError);
    }

    QString detail = QString::fromUtf8(process.diagnosticTail).trimmed();
    if (detail.isEmpty())
        detail = process.processError.trimmed();
    if (detail.isEmpty())
        detail = QStringLiteral("no diagnostic output");
    return QStringLiteral("%1 failed (exit %2): %3")
        .arg(operation)
        .arg(process.exitCode)
        .arg(detail);
}

bool processSucceeded(const ProcessResult& process)
{
    return process.started && !process.cancelled && !process.timedOut
        && process.normalExit && process.exitCode == 0;
}

QString bundledToolPath(const QString& leaf)
{
    const char* overrideName = leaf == QStringLiteral("ffmpeg.exe")
        ? "ARMISTICE_FFMPEG" : "ARMISTICE_FFPROBE";
    QString path;
    QString anchor;
    if (qEnvironmentVariableIsSet(overrideName)) {
        path = qEnvironmentVariable(overrideName).trimmed();
        if (path.isEmpty() || !QDir::isAbsolutePath(path)) return {};
#ifdef Q_OS_WIN
        const QString normalized = QDir::fromNativeSeparators(path);
        const bool driveRoot = normalized.size() >= 3 && normalized[0].isLetter()
            && normalized[1] == ':' && normalized[2] == '/';
        const bool uncRoot = normalized.startsWith(QStringLiteral("//"))
            && normalized.mid(2).split('/', Qt::SkipEmptyParts).size() >= 2;
        if (!driveRoot && !uncRoot) return {};
#endif
        anchor = QFileInfo(path).absolutePath();
    } else {
        const QString root = Paths::armisticeRoot();
        if (!root.isEmpty()) {
            anchor = root;
            path = QDir(root).filePath(QStringLiteral("ANIMA/ARCHIVE/bin/ffmpeg/bin/") + leaf);
        } else {
            anchor = Runtime::applicationDirectory();
            path = QDir(anchor).filePath(QStringLiteral("tools/ffmpeg/") + leaf);
        }
    }
    if (anchor.isEmpty()) return {};
    path = QDir::cleanPath(QDir::fromNativeSeparators(path));
    QString parent = QFileInfo(path).absolutePath();
    while (!parent.isEmpty()) {
        const QFileInfo directory(parent);
        if (!directory.isDir() || directory.isSymLink() || directory.isJunction()) return {};
        if (parent.compare(anchor, Qt::CaseInsensitive) == 0) break;
        const QString next = directory.absolutePath();
        if (next == parent) return {};
        parent = next;
    }
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile() || info.isSymLink() || info.isJunction()
        || info.size() <= 0)
        return {};
    return QDir::fromNativeSeparators(info.absoluteFilePath());
}

double rationalValue(const QString& value)
{
    const QStringList parts = value.split(QLatin1Char('/'));
    bool numeratorOk = false;
    const double numerator = parts.value(0).toDouble(&numeratorOk);
    if (!numeratorOk)
        return 0.0;
    if (parts.size() == 1)
        return std::isfinite(numerator) ? numerator : 0.0;
    bool denominatorOk = false;
    const double denominator = parts.value(1).toDouble(&denominatorOk);
    if (!denominatorOk || denominator == 0.0)
        return 0.0;
    const double result = numerator / denominator;
    return std::isfinite(result) ? result : 0.0;
}

double jsonDouble(const QJsonValue& value)
{
    if (value.isDouble())
        return value.toDouble();
    if (value.isString()) {
        bool ok = false;
        const double number = value.toString().toDouble(&ok);
        return ok && std::isfinite(number) ? number : 0.0;
    }
    return 0.0;
}

bool validateExportSpec(const MediaExportSpec& spec,
                        const QString& requiredSuffix,
                        MediaInfo* source,
                        QString* error,
                        const MediaCancelFn& isCancelled)
{
    if (error)
        error->clear();
    if (cancellationRequested(isCancelled)) {
        if (error) *error = QStringLiteral("export cancelled");
        return false;
    }

    const QFileInfo sourceFile(spec.sourcePath);
    if (!sourceFile.exists() || !sourceFile.isFile()
        || sourceFile.size() <= 0) {
        if (error) {
            *error = QStringLiteral("source media is missing or empty: %1")
                         .arg(spec.sourcePath);
        }
        return false;
    }
    if (spec.destinationPath.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("destination path is empty");
        return false;
    }
    const QFileInfo destination(spec.destinationPath);
    if (destination.suffix().compare(requiredSuffix,
                                     Qt::CaseInsensitive) != 0) {
        if (error) {
            *error = QStringLiteral("destination must use the .%1 extension")
                         .arg(requiredSuffix);
        }
        return false;
    }
    if (QFileInfo::exists(destination.absoluteFilePath())) {
        if (error) {
            *error = QStringLiteral("destination already exists: %1")
                         .arg(destination.absoluteFilePath());
        }
        return false;
    }
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity pathCase = Qt::CaseSensitive;
#endif
    if (sourceFile.absoluteFilePath().compare(destination.absoluteFilePath(),
                                              pathCase) == 0) {
        if (error) *error = QStringLiteral("source and destination are identical");
        return false;
    }

    *source = probeMedia(sourceFile.absoluteFilePath(), isCancelled);
    if (!source->valid) {
        if (error) *error = source->error;
        return false;
    }
    return true;
}

bool publishAtomically(const QString& encodedPath,
                       const QString& destinationPath,
                       const MediaCancelFn& isCancelled,
                       QString* error)
{
    if (error)
        error->clear();
    if (cancellationRequested(isCancelled)) {
        if (error) *error = QStringLiteral("export cancelled");
        return false;
    }

    QFile encoded(encodedPath);
    if (!encoded.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("could not read encoded candidate: %1")
                         .arg(encoded.errorString());
        }
        return false;
    }

    NewFileTransaction transaction(destinationPath);
    if (!transaction.open(error))
        return false;
    QFile* staged = transaction.device();
    if (!staged) {
        if (error) *error = QStringLiteral("output transaction has no staging device");
        return false;
    }

    QByteArray block;
    block.resize(1024 * 1024);
    while (true) {
        if (cancellationRequested(isCancelled)) {
            if (error) *error = QStringLiteral("export cancelled");
            return false;
        }
        const qint64 read = encoded.read(block.data(), block.size());
        if (read < 0) {
            if (error) {
                *error = QStringLiteral("could not read encoded candidate: %1")
                             .arg(encoded.errorString());
            }
            return false;
        }
        if (read == 0)
            break;
        qint64 written = 0;
        while (written < read) {
            const qint64 count = staged->write(block.constData() + written,
                                               read - written);
            if (count <= 0) {
                if (error) {
                    *error = QStringLiteral("could not stage encoded output: %1")
                                 .arg(staged->errorString());
                }
                return false;
            }
            written += count;
        }
    }
    return transaction.commit(error);
}

bool validateContainer(const QString& path,
                       ContainerKind kind,
                       const MediaCancelFn& isCancelled,
                       MediaInfo* info,
                       QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("could not open encoded candidate");
        return false;
    }
    const QByteArray header = file.read(12);
    bool signatureOk = false;
    switch (kind) {
    case ContainerKind::Gif:
        signatureOk = header.left(6) == QByteArrayLiteral("GIF87a")
            || header.left(6) == QByteArrayLiteral("GIF89a");
        break;
    case ContainerKind::Mp4:
        signatureOk = header.size() >= 8
            && header.mid(4, 4) == QByteArrayLiteral("ftyp");
        break;
    case ContainerKind::Webp:
        signatureOk = header.size() >= 12
            && header.left(4) == QByteArrayLiteral("RIFF")
            && header.mid(8, 4) == QByteArrayLiteral("WEBP");
        break;
    }
    if (!signatureOk) {
        if (error) *error = QStringLiteral("encoder produced an invalid container");
        return false;
    }
    *info = probeMedia(path, isCancelled);
    if (!info->valid) {
        if (error) {
            *error = QStringLiteral("encoded container did not validate: %1")
                         .arg(info->error);
        }
        return false;
    }
    return true;
}

int profileColors(GifProfile profile)
{
    return profile == GifProfile::Tiny ? 96 : 256;
}

int profileWidth(GifProfile profile)
{
    switch (profile) {
    case GifProfile::CrispUi:
        return 1280;
    case GifProfile::Balanced:
    case GifProfile::SmoothMotion:
        return 960;
    case GifProfile::Tiny:
        return 640;
    }
    return 960;
}

double profileFps(GifProfile profile)
{
    switch (profile) {
    case GifProfile::CrispUi:
    case GifProfile::Balanced:
        return 15.0;
    case GifProfile::SmoothMotion:
        return 24.0;
    case GifProfile::Tiny:
        return 10.0;
    }
    return 15.0;
}

QString profileDither(GifProfile profile)
{
    switch (profile) {
    case GifProfile::CrispUi:
        return QStringLiteral("dither=bayer:bayer_scale=3");
    case GifProfile::Tiny:
        return QStringLiteral("dither=bayer:bayer_scale=5");
    case GifProfile::Balanced:
    case GifProfile::SmoothMotion:
        return QStringLiteral("dither=sierra2_4a");
    }
    return QStringLiteral("dither=sierra2_4a");
}

GifCandidate scaledCandidate(int baseWidth,
                             double baseFps,
                             int baseColors,
                             double widthScale,
                             double fpsScale,
                             double colorScale)
{
    GifCandidate candidate;
    candidate.width = qMin(baseWidth,
                           qMax(64, int(std::lround(baseWidth * widthScale))));
    candidate.fps = qMin(baseFps,
                         qMax(2.0, baseFps * fpsScale));
    candidate.colors = qBound(
        16, int(std::lround(baseColors * colorScale)), 256);
    return candidate;
}

QVector<GifCandidate> gifCandidates(const MediaExportSpec& spec,
                                    const MediaInfo& source)
{
    const int widthCap = spec.maxWidth > 0
        ? spec.maxWidth
        : profileWidth(spec.profile);
    const int baseWidth = qMax(
        2, qMin(source.width, widthCap));
    const double fpsCap = spec.maxFps > 0.0
        ? spec.maxFps
        : profileFps(spec.profile);
    double baseFps = source.fps > 0.0
        ? qMin(source.fps, fpsCap)
        : fpsCap;
    baseFps = qMax(2.0, baseFps);
    const int colors = profileColors(spec.profile);

    QVector<GifCandidate> candidates;
    const auto add = [&](double widthScale,
                         double fpsScale,
                         double colorScale) {
        const GifCandidate candidate = scaledCandidate(
            baseWidth, baseFps, colors, widthScale, fpsScale, colorScale);
        for (const GifCandidate& existing : candidates) {
            if (existing.width == candidate.width
                && std::abs(existing.fps - candidate.fps) < 0.001
                && existing.colors == candidate.colors) {
                return;
            }
        }
        candidates.append(candidate);
    };

    add(1.0, 1.0, 1.0);
    if (spec.targetBytes <= 0)
        return candidates;

    switch (spec.profile) {
    case GifProfile::CrispUi:
        // Preserve text width first; spend temporal resolution before pixels.
        add(1.0, 0.80, 1.0);
        add(1.0, 0.64, 0.88);
        add(0.90, 0.58, 0.75);
        add(0.80, 0.50, 0.63);
        add(0.70, 0.42, 0.50);
        add(0.62, 0.34, 0.38);
        add(0.52, 0.28, 0.25);
        break;
    case GifProfile::SmoothMotion:
        // Preserve cadence first; reduce the spatial canvas before frame rate.
        add(0.88, 1.0, 1.0);
        add(0.76, 1.0, 0.88);
        add(0.68, 0.86, 0.75);
        add(0.60, 0.72, 0.63);
        add(0.52, 0.58, 0.50);
        add(0.46, 0.48, 0.38);
        add(0.42, 0.42, 0.25);
        break;
    case GifProfile::Tiny:
        add(0.82, 0.78, 0.80);
        add(0.68, 0.62, 0.65);
        add(0.56, 0.50, 0.50);
        add(0.46, 0.40, 0.38);
        add(0.38, 0.32, 0.25);
        add(0.32, 0.26, 0.20);
        add(0.28, 0.22, 0.17);
        break;
    case GifProfile::Balanced:
        add(0.92, 0.88, 1.0);
        add(0.82, 0.76, 0.88);
        add(0.72, 0.66, 0.75);
        add(0.62, 0.56, 0.63);
        add(0.52, 0.46, 0.50);
        add(0.46, 0.38, 0.38);
        add(0.42, 0.32, 0.25);
        break;
    }
    return candidates;
}

QString gifFilterChain(const GifCandidate& candidate,
                       const MediaInfo& source,
                       bool coalesceStaticFrames)
{
    QStringList filters;
    filters << QStringLiteral("fps=%1:round=near")
                   .arg(candidate.fps, 0, 'f', 6)
            << QStringLiteral("scale=%1:-2:flags=lanczos")
                   .arg(candidate.width);
    if (coalesceStaticFrames && source.durationSeconds > 0.0
        && candidate.fps > 0.0) {
        const double terminal = qMax(
            0.0, source.durationSeconds - (1.0 / candidate.fps));
        // Select keeps original timestamps. The terminal frame preserves the
        // final hold; resetting PTS here would collapse static recordings.
        filters << QStringLiteral(
            "select='eq(n\\,0)+gt(scene\\,0.00001)+gte(t\\,%1)'")
                       .arg(terminal, 0, 'f', 9);
    }
    return filters.join(QLatin1Char(','));
}

MediaExportResult failureResult(const QString& error, int attempts = 0)
{
    MediaExportResult result;
    result.error = error;
    result.attempts = attempts;
    return result;
}

QString targetMissMessage(qint64 actual, qint64 target)
{
    return QStringLiteral(
        "target not met: closest candidate is %1 bytes; requested %2 bytes")
        .arg(actual)
        .arg(target);
}

QString deliveryFilterChain(const MediaExportSpec& spec,
                            const MediaInfo& source,
                            bool requireEvenWidth)
{
    QStringList filters;
    double fps = source.fps;
    if (spec.maxFps > 0.0)
        fps = fps > 0.0 ? qMin(fps, spec.maxFps) : spec.maxFps;
    if (fps > 0.0)
        filters << QStringLiteral("fps=%1:round=near").arg(fps, 0, 'f', 6);

    int width = spec.maxWidth > 0
        ? qMin(source.width, spec.maxWidth)
        : source.width;
    if (requireEvenWidth && (width % 2) != 0)
        --width;
    width = qMax(requireEvenWidth ? 2 : 1, width);
    filters << QStringLiteral("scale=%1:%2:flags=lanczos")
                   .arg(width)
                   .arg(requireEvenWidth ? -2 : -1);

    if (spec.coalesceStaticFrames && source.durationSeconds > 0.0
        && fps > 0.0) {
        const double terminal = qMax(
            0.0, source.durationSeconds - (1.0 / fps));
        filters << QStringLiteral(
            "select='eq(n\\,0)+gt(scene\\,0.00001)+gte(t\\,%1)'")
                       .arg(terminal, 0, 'f', 9);
    }
    return filters.join(QLatin1Char(','));
}

MediaExportResult exportDelivery(const MediaExportSpec& spec,
                                 ContainerKind kind,
                                 const MediaProgressFn& progress,
                                 const MediaCancelFn& isCancelled)
{
    const QString suffix = kind == ContainerKind::Mp4
        ? QStringLiteral("mp4")
        : QStringLiteral("webp");
    MediaInfo source;
    QString error;
    if (!validateExportSpec(spec, suffix, &source, &error, isCancelled))
        return failureResult(error);

    const QString ffmpeg = canonicalFfmpegPath();
    if (ffmpeg.isEmpty())
        return failureResult(QStringLiteral("FFmpeg is unavailable. Set ARMISTICE_FFMPEG to a valid encoder, or restore tools/ffmpeg/ffmpeg.exe beside the app."));

    const QString portableTemp = Runtime::isPortable()
        ? Runtime::portableDirectory(QStringLiteral("temp")) : QString();
    if (Runtime::isPortable() && portableTemp.isEmpty())
        return failureResult(Runtime::error());
    QTemporaryDir work(Runtime::isPortable() ? QDir(portableTemp).filePath(QStringLiteral("media_XXXXXX")) : QString());
    if (!work.isValid())
        return failureResult(QStringLiteral("could not create export workspace"));
    const QString candidatePath = QDir(work.path()).filePath(
        kind == ContainerKind::Mp4
            ? QStringLiteral("candidate.mp4")
            : QStringLiteral("candidate.webp"));

    reportProgress(progress, 5, QStringLiteral("encoding %1").arg(suffix));
    QStringList arguments{
        QStringLiteral("-hide_banner"),
        QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-nostdin"),
        QStringLiteral("-y"),
        QStringLiteral("-i"), QFileInfo(spec.sourcePath).absoluteFilePath(),
        QStringLiteral("-vf"),
        deliveryFilterChain(spec, source, kind == ContainerKind::Mp4),
        QStringLiteral("-an"),
    };
    if (kind == ContainerKind::Mp4) {
        arguments << QStringLiteral("-c:v") << QStringLiteral("libx264")
                  << QStringLiteral("-preset") << QStringLiteral("veryfast")
                  << QStringLiteral("-crf") << QStringLiteral("18")
                  << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
                  << QStringLiteral("-movflags") << QStringLiteral("+faststart");
    } else {
        arguments << QStringLiteral("-c:v") << QStringLiteral("libwebp_anim")
                  << QStringLiteral("-lossless") << QStringLiteral("0")
                  << QStringLiteral("-q:v") << QStringLiteral("85")
                  << QStringLiteral("-compression_level") << QStringLiteral("6")
                  << QStringLiteral("-loop") << QStringLiteral("0");
    }
    arguments << QStringLiteral("-fps_mode") << QStringLiteral("vfr")
              << candidatePath;

    const ProcessResult encoded = runProcess(
        ffmpeg, arguments, work.path(), isCancelled);
    if (!processSucceeded(encoded))
        return failureResult(diagnosticText(QStringLiteral("FFmpeg"), encoded), 1);

    MediaInfo outputInfo;
    if (!validateContainer(candidatePath, kind, isCancelled,
                           &outputInfo, &error)) {
        return failureResult(error, 1);
    }
    const qint64 bytes = QFileInfo(candidatePath).size();
    reportProgress(progress, 92, QStringLiteral("publishing output"));
    if (!publishAtomically(candidatePath, spec.destinationPath,
                           isCancelled, &error)) {
        return failureResult(error, 1);
    }

    MediaExportResult result;
    result.ok = true;
    result.outputPath = QFileInfo(spec.destinationPath).absoluteFilePath();
    result.bytes = bytes;
    result.width = outputInfo.width;
    result.height = outputInfo.height;
    result.fps = outputInfo.fps;
    result.attempts = 1;
    result.targetMet = spec.targetBytes <= 0 || bytes <= spec.targetBytes;
    if (!result.targetMet)
        result.error = targetMissMessage(bytes, spec.targetBytes);
    reportProgress(progress, 100, QStringLiteral("export complete"));
    return result;
}

}  // namespace

QString canonicalFfmpegPath()
{
    return bundledToolPath(QStringLiteral("ffmpeg.exe"));
}

QString canonicalFfprobePath()
{
    return bundledToolPath(QStringLiteral("ffprobe.exe"));
}

MediaInfo probeMedia(const QString& sourcePath,
                     const MediaCancelFn& isCancelled)
{
    MediaInfo info;
    if (cancellationRequested(isCancelled)) {
        info.error = QStringLiteral("media probe cancelled");
        return info;
    }
    const QFileInfo source(sourcePath);
    if (!source.exists() || !source.isFile() || source.size() <= 0) {
        info.error = QStringLiteral("media is missing or empty: %1")
                         .arg(sourcePath);
        return info;
    }
    const QString ffprobe = canonicalFfprobePath();
    if (ffprobe.isEmpty()) {
        info.error = QStringLiteral("ffprobe is unavailable. Set ARMISTICE_FFPROBE to a valid probe, or restore tools/ffmpeg/ffprobe.exe beside the app.");
        return info;
    }

    const ProcessResult process = runProcess(
        ffprobe,
        {
            QStringLiteral("-v"), QStringLiteral("error"),
            QStringLiteral("-select_streams"), QStringLiteral("v:0"),
            QStringLiteral("-show_entries"),
            QStringLiteral(
                "stream=width,height,avg_frame_rate,r_frame_rate:"
                "format=duration"),
            QStringLiteral("-of"), QStringLiteral("json"),
            source.absoluteFilePath(),
        },
        source.absolutePath(),
        isCancelled,
        kProbeTimeoutMs);
    if (!processSucceeded(process)) {
        info.error = diagnosticText(QStringLiteral("ffprobe"), process);
        return info;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(process.standardOutput, &parseError);
    if (parseError.error != QJsonParseError::NoError
        || !document.isObject()) {
        info.error = QStringLiteral("ffprobe returned invalid JSON: %1")
                         .arg(parseError.errorString());
        return info;
    }
    const QJsonObject root = document.object();
    const QJsonArray streams = root.value(QStringLiteral("streams")).toArray();
    if (streams.isEmpty()) {
        info.error = QStringLiteral("media has no video stream");
        return info;
    }
    const QJsonObject stream = streams.first().toObject();
    info.width = stream.value(QStringLiteral("width")).toInt();
    info.height = stream.value(QStringLiteral("height")).toInt();
    info.fps = rationalValue(
        stream.value(QStringLiteral("avg_frame_rate")).toString());
    if (info.fps <= 0.0) {
        info.fps = rationalValue(
            stream.value(QStringLiteral("r_frame_rate")).toString());
    }
    info.durationSeconds = jsonDouble(
        root.value(QStringLiteral("format"))
            .toObject()
            .value(QStringLiteral("duration")));
    if (info.width <= 0 || info.height <= 0) {
        info.error = QStringLiteral("video stream has invalid dimensions");
        return info;
    }
    info.valid = true;
    return info;
}

MediaExportResult exportOptimizedGif(
    const MediaExportSpec& spec,
    const MediaProgressFn& progress,
    const MediaCancelFn& isCancelled)
{
    MediaInfo source;
    QString error;
    if (!validateExportSpec(spec, QStringLiteral("gif"),
                            &source, &error, isCancelled)) {
        return failureResult(error);
    }
    const QString ffmpeg = canonicalFfmpegPath();
    if (ffmpeg.isEmpty())
        return failureResult(QStringLiteral("FFmpeg is unavailable. Set ARMISTICE_FFMPEG to a valid encoder, or restore tools/ffmpeg/ffmpeg.exe beside the app."));

    const QString portableTemp = Runtime::isPortable()
        ? Runtime::portableDirectory(QStringLiteral("temp")) : QString();
    if (Runtime::isPortable() && portableTemp.isEmpty())
        return failureResult(Runtime::error());
    QTemporaryDir work(Runtime::isPortable() ? QDir(portableTemp).filePath(QStringLiteral("media_XXXXXX")) : QString());
    if (!work.isValid())
        return failureResult(QStringLiteral("could not create GIF workspace"));

    const QVector<GifCandidate> candidates = gifCandidates(spec, source);
    EncodedCandidate best;
    bool selectedMeetsTarget = false;
    int attempts = 0;
    const QString dither = profileDither(spec.profile);

    for (int index = 0; index < candidates.size(); ++index) {
        if (cancellationRequested(isCancelled))
            return failureResult(QStringLiteral("GIF export cancelled"), attempts);
        const GifCandidate& candidate = candidates.at(index);
        ++attempts;
        const int basePct = 3 + index * 82 / qMax(1, candidates.size());
        reportProgress(
            progress, basePct,
            QStringLiteral("%1 - attempt %2/%3, %4 px at %5 fps")
                .arg(gifProfileName(spec.profile))
                .arg(attempts)
                .arg(candidates.size())
                .arg(candidate.width)
                .arg(candidate.fps, 0, 'f', 1));

        const QString palettePath = QDir(work.path()).filePath(
            QStringLiteral("palette_%1.png").arg(attempts));
        const QString candidatePath = QDir(work.path()).filePath(
            QStringLiteral("candidate_%1.gif").arg(attempts));
        const QString filters = gifFilterChain(
            candidate, source, spec.coalesceStaticFrames);

        const QString paletteFilter =
            filters
            + QStringLiteral(
                ",palettegen=max_colors=%1:reserve_transparent=0:"
                "stats_mode=diff")
                  .arg(candidate.colors);
        const ProcessResult palette = runProcess(
            ffmpeg,
            {
                QStringLiteral("-hide_banner"),
                QStringLiteral("-loglevel"), QStringLiteral("error"),
                QStringLiteral("-nostdin"),
                QStringLiteral("-y"),
                QStringLiteral("-i"),
                QFileInfo(spec.sourcePath).absoluteFilePath(),
                QStringLiteral("-vf"), paletteFilter,
                QStringLiteral("-frames:v"), QStringLiteral("1"),
                QStringLiteral("-update"), QStringLiteral("1"),
                palettePath,
            },
            work.path(),
            isCancelled);
        if (!processSucceeded(palette)) {
            return failureResult(
                diagnosticText(QStringLiteral("GIF palette generation"),
                               palette),
                attempts);
        }

        reportProgress(progress, qMin(88, basePct + 5),
                       QStringLiteral("encoding GIF candidate"));
        const QString filterComplex =
            QStringLiteral(
                "[0:v]%1[v];"
                "[v][1:v]paletteuse=%2:diff_mode=rectangle[outv]")
                .arg(filters, dither);
        const ProcessResult encoded = runProcess(
            ffmpeg,
            {
                QStringLiteral("-hide_banner"),
                QStringLiteral("-loglevel"), QStringLiteral("error"),
                QStringLiteral("-nostdin"),
                QStringLiteral("-y"),
                QStringLiteral("-i"),
                QFileInfo(spec.sourcePath).absoluteFilePath(),
                QStringLiteral("-i"), palettePath,
                QStringLiteral("-filter_complex"), filterComplex,
                QStringLiteral("-map"), QStringLiteral("[outv]"),
                QStringLiteral("-an"),
                QStringLiteral("-loop"), QStringLiteral("0"),
                QStringLiteral("-fps_mode"), QStringLiteral("vfr"),
                candidatePath,
            },
            work.path(),
            isCancelled);
        if (!processSucceeded(encoded)) {
            return failureResult(
                diagnosticText(QStringLiteral("GIF encoding"), encoded),
                attempts);
        }
        QFile::remove(palettePath);

        MediaInfo outputInfo;
        if (!validateContainer(candidatePath, ContainerKind::Gif,
                               isCancelled, &outputInfo, &error)) {
            return failureResult(error, attempts);
        }
        const qint64 bytes = QFileInfo(candidatePath).size();
        if (best.path.isEmpty() || bytes < best.bytes) {
            const QString previousBest = best.path;
            best.path = candidatePath;
            best.bytes = bytes;
            best.info = outputInfo;
            best.settings = candidate;
            if (!previousBest.isEmpty() && previousBest != candidatePath)
                QFile::remove(previousBest);
        } else {
            QFile::remove(candidatePath);
        }
        if (spec.targetBytes <= 0 || bytes <= spec.targetBytes) {
            best.path = candidatePath;
            best.bytes = bytes;
            best.info = outputInfo;
            best.settings = candidate;
            selectedMeetsTarget = true;
            break;
        }
    }

    if (best.path.isEmpty())
        return failureResult(QStringLiteral("GIF encoder produced no candidate"),
                             attempts);

    reportProgress(progress, 93, QStringLiteral("publishing optimized GIF"));
    if (!publishAtomically(best.path, spec.destinationPath,
                           isCancelled, &error)) {
        return failureResult(error, attempts);
    }

    MediaExportResult result;
    result.ok = true;
    result.outputPath = QFileInfo(spec.destinationPath).absoluteFilePath();
    result.bytes = best.bytes;
    result.width = best.info.width;
    result.height = best.info.height;
    result.fps = best.info.fps > 0.0
        ? best.info.fps
        : best.settings.fps;
    result.colors = best.settings.colors;
    result.attempts = attempts;
    result.targetMet = spec.targetBytes <= 0 || selectedMeetsTarget;
    if (!result.targetMet)
        result.error = targetMissMessage(result.bytes, spec.targetBytes);
    reportProgress(progress, 100, QStringLiteral("GIF export complete"));
    return result;
}

MediaExportResult exportH264Mp4(
    const MediaExportSpec& spec,
    const MediaProgressFn& progress,
    const MediaCancelFn& isCancelled)
{
    return exportDelivery(spec, ContainerKind::Mp4, progress, isCancelled);
}

MediaExportResult exportAnimatedWebp(
    const MediaExportSpec& spec,
    const MediaProgressFn& progress,
    const MediaCancelFn& isCancelled)
{
    return exportDelivery(spec, ContainerKind::Webp, progress, isCancelled);
}

QString gifProfileName(GifProfile profile)
{
    switch (profile) {
    case GifProfile::CrispUi:
        return QStringLiteral("Crisp UI");
    case GifProfile::Balanced:
        return QStringLiteral("Balanced");
    case GifProfile::SmoothMotion:
        return QStringLiteral("Smooth Motion");
    case GifProfile::Tiny:
        return QStringLiteral("Tiny");
    }
    return QStringLiteral("Balanced");
}

}  // namespace Armistice
