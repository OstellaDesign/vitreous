/*
 * ARMISTICE LOGGING -- Grimoire Logger Implementation
 *
 * State lives in a function-local static `state()` (Meyers singleton).
 * This dodges the classic static-init-order fiasco: if any other
 * translation unit's static initializer fires before main() and
 * invokes LOG_*, the state is constructed on first use rather than
 * relying on cross-TU construction order.
 *
 * The log file is owned by std::unique_ptr<QFile> so it's flushed and
 * closed when the function-local static is destroyed at process exit.
 * If the file fails to open (permissions / disk full / bad path), we
 * mark it dead once and fall through to stderr -- no noisy retry on
 * every line, and the app keeps running.
 *
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_logging.h"
#include "armistice/armistice_paths.h"   // Paths::gnosisRoot()
#include "armistice/armistice_runtime.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <QTextStream>
#include <atomic>
#include <iostream>
#include <memory>

namespace Armistice {

namespace {

struct LoggerState {
    QMutex                 mutex;
    QString                identity;
    QString                logPath;
    std::unique_ptr<QFile> file;
    /* Cached QTextStream bound to `file`. Previously a fresh stream
       was constructed on every log() call; for busy loops (render
       pipelines, status ticks) that's measurable overhead. Rebuilt
       on init/shutdown so its lifetime tracks the file. */
    std::unique_ptr<QTextStream> stream;
    std::atomic<Logger::Level> minLevel{Logger::LV_INFO};
    bool                   initialized = false;
    bool                   fileUnavailable = false;   // true once we give up
};

// Meyers singleton: thread-safe initialization on first call (C++11).
LoggerState& state() {
    static LoggerState s;
    return s;
}

const char* levelStr(Logger::Level l) {
    switch (l) {
    case Logger::LV_DEBUG:   return "DBG";
    case Logger::LV_INFO:    return "INF";
    case Logger::LV_WARNING: return "WRN";
    case Logger::LV_ERROR:   return "ERR";
    }
    return "???";
}

// Preserve the oversized current log until a complete replacement for .1 has
// been committed. Only then remove current so every failure point leaves the
// prior session data available at either currentPath or previousPath.
bool rotateLogLosslessly(const QString& currentPath, const QString& previousPath)
{
    QFile source(currentPath);
    if (!source.open(QIODevice::ReadOnly)) {
        std::cerr << "[armistice_logging] rotation read failed for "
                  << currentPath.toStdString() << ": "
                  << source.errorString().toStdString() << std::endl;
        return false;
    }

    QSaveFile replacement(previousPath);
    replacement.setDirectWriteFallback(false);
    if (!replacement.open(QIODevice::WriteOnly)) {
        std::cerr << "[armistice_logging] rotation stage failed for "
                  << previousPath.toStdString() << ": "
                  << replacement.errorString().toStdString() << std::endl;
        return false;
    }

    constexpr qint64 kCopyChunk = 64 * 1024;
    while (true) {
        const QByteArray chunk = source.read(kCopyChunk);
        if (chunk.isEmpty()) {
            if (source.error() != QFileDevice::NoError || !source.atEnd()) {
                std::cerr << "[armistice_logging] rotation read failed for "
                          << currentPath.toStdString() << ": "
                          << source.errorString().toStdString() << std::endl;
                replacement.cancelWriting();
                return false;
            }
            break;
        }

        qint64 offset = 0;
        const qint64 chunkSize = static_cast<qint64>(chunk.size());
        while (offset < chunkSize) {
            const qint64 written = replacement.write(chunk.constData() + offset,
                                                       chunkSize - offset);
            if (written <= 0) {
                std::cerr << "[armistice_logging] rotation write failed for "
                          << previousPath.toStdString() << ": "
                          << replacement.errorString().toStdString() << std::endl;
                replacement.cancelWriting();
                return false;
            }
            offset += written;
        }
    }
    source.close();

    if (!replacement.commit()) {
        std::cerr << "[armistice_logging] rotation commit failed for "
                  << previousPath.toStdString() << ": "
                  << replacement.errorString().toStdString() << std::endl;
        return false;
    }

    QFile current(currentPath);
    if (current.exists() && !current.remove()) {
        // The committed .1 is safe; retain current too and append to it.
        std::cerr << "[armistice_logging] rotation retained current log "
                  << currentPath.toStdString() << ": "
                  << current.errorString().toStdString() << std::endl;
        return false;
    }
    return true;
}

}  // anonymous namespace

void Logger::init(const QString& appIdentity)
{
    init(appIdentity, Runtime::isPortable() ? Runtime::portableDirectory(QStringLiteral("logs"))
                                           : Paths::appStateDirectory(appIdentity));
}

void Logger::init(const QString& appIdentity,
                  const QString& absoluteLogDirectory)
{
    auto& s = state();
    QMutexLocker lock(&s.mutex);
    if (s.initialized) return;

    s.identity = appIdentity.toUpper();
    s.logPath.clear();
    s.fileUnavailable = false;
    s.initialized = true;

    // Validate before cleaning: cleanPath("") becomes ".", which would turn
    // an unavailable per-user path into an unintended current-directory log.
    bool absolute = QFileInfo(absoluteLogDirectory).isAbsolute();
#ifdef Q_OS_WIN
    // Qt accepts drive-relative forms such as C:logs as absolute. Windows
    // resolves those through that drive's current directory, so reject them.
    const QString nativePath = QDir::fromNativeSeparators(absoluteLogDirectory);
    const bool driveRoot = nativePath.size() >= 3 && nativePath[0].isLetter() &&
                          nativePath[1] == ':' && nativePath[2] == '/';
    const bool uncRoot = nativePath.startsWith("//") &&
                        nativePath.mid(2).split('/', Qt::SkipEmptyParts).size() >= 2;
    absolute = absolute && (driveRoot || uncRoot);
#endif
    if (absoluteLogDirectory.trimmed().isEmpty() || !absolute) {
        s.fileUnavailable = true;
        std::cerr << "[armistice_logging] explicit log directory must be a "
                     "non-empty absolute path -- logging to console only"
                  << std::endl;
        return;
    }
    // The explicit overload retains its chosen destination. Portable defaults
    // are selected by the one-argument overload and app bootstrap; only that
    // managed destination uses the portable file-containment guards below.
    const QString logDirectory = QDir::cleanPath(absoluteLogDirectory);
    const QString managedLogs = Runtime::isPortable()
        ? Runtime::portableDirectory(QStringLiteral("logs")) : QString();
    const bool managedPortableLogs = !managedLogs.isEmpty()
        && QDir(logDirectory).canonicalPath().compare(
            QDir(managedLogs).canonicalPath(), Qt::CaseInsensitive) == 0;
    if (logDirectory.isEmpty()) {
        s.fileUnavailable = true;
        std::cerr << "[armistice_logging] portable log storage unavailable -- console only" << std::endl;
        return;
    }
    if (!QDir().mkpath(logDirectory)) {
        s.fileUnavailable = true;
        std::cerr << "[armistice_logging] failed to create "
                  << logDirectory.toStdString()
                  << " -- logging to console only" << std::endl;
        return;
    }

    // Rotating: grimoire.log (current) + grimoire.log.1 (previous).
    s.logPath = managedPortableLogs ? Runtime::portableFile(QStringLiteral("logs/grimoire.log"))
                                    : QDir(logDirectory).filePath(QStringLiteral("grimoire.log"));
    const QString prevLog = managedPortableLogs ? Runtime::portableFile(QStringLiteral("logs/grimoire.log.1"))
                                                 : s.logPath + ".1";
    if (s.logPath.isEmpty() || prevLog.isEmpty()) {
        s.logPath.clear();
        s.fileUnavailable = true;
        std::cerr << "[armistice_logging] unsafe portable log file -- console only" << std::endl;
        return;
    }

    // Rotate if the existing log is past 2MB.
    const QFileInfo fi(s.logPath);
    if (fi.exists() && fi.size() > 2 * 1024 * 1024) {
        (void)rotateLogLosslessly(s.logPath, prevLog);
    }

    s.file = std::make_unique<QFile>(s.logPath);
    if (!s.file->open(QIODevice::Append | QIODevice::Text)) {
        // Couldn't open the log file (permissions, read-only volume,
        // path too long, etc). Drop the QFile and mark unavailable so
        // log() skips the file write path silently and keeps writing
        // to stdout/stderr.
        s.file.reset();
        s.fileUnavailable = true;
        std::cerr << "[armistice_logging] failed to open "
                  << s.logPath.toStdString()
                  << " -- logging to console only" << std::endl;
        s.logPath.clear();
    } else {
        s.stream = std::make_unique<QTextStream>(s.file.get());
    }

    // Boot marker -- write directly to avoid re-entering log() (we hold
    // s.mutex, and QMutex is non-recursive by default).
    const QString bootMsg =
        QString("[%1] [INF] === %2 SESSION START === %3")
            .arg(QDateTime::currentDateTime().toString("hh:mm:ss.zzz"),
                 s.identity,
                 QDateTime::currentDateTime().toString(Qt::ISODate));

    if (s.stream) {
        *s.stream << bootMsg << "\n";
        s.stream->flush();
    }
}

void Logger::shutdown()
{
    auto& s = state();
    QMutexLocker lock(&s.mutex);
    if (s.stream) s.stream->flush();
    s.stream.reset();                    // drop stream before its QFile
    if (s.file && s.file->isOpen()) s.file->flush();
    s.file.reset();
    s.logPath.clear();
    s.identity.clear();
    s.fileUnavailable = false;
    s.initialized = false;
}

void Logger::log(Level level, const char* file, int line, const QString& msg)
{
    auto& s = state();

    // Fast path: atomic read, no lock needed.
    if (level < s.minLevel.load(std::memory_order_relaxed)) return;

    // Format off-lock (CPU only, no shared state).
    const QString timestamp =
        QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    const QString prefix =
        QString("[%1] [%2]").arg(timestamp, levelStr(level));
    QString full;
    if (file && line > 0) {
        QString fn = QString::fromUtf8(file);
        int sep = fn.lastIndexOf('/');
        if (sep < 0) sep = fn.lastIndexOf('\\');
        if (sep >= 0) fn = fn.mid(sep + 1);
        full = QString("%1 %2:%3 %4").arg(prefix, fn).arg(line).arg(msg);
    } else {
        full = QString("%1 %2").arg(prefix, msg);
    }

    QMutexLocker lock(&s.mutex);

    // Console split: stderr for warnings+errors so they show up in
    // error-only captures (CI, parent-process wrappers).
    if (level >= LV_WARNING)
        std::cerr << full.toStdString() << std::endl;
    else
        std::cout << full.toStdString() << std::endl;

    if (s.stream) {
        *s.stream << full << "\n";
        s.stream->flush();
    }
}

QString Logger::logPath()
{
    auto& s = state();
    QMutexLocker lock(&s.mutex);
    return s.logPath;
}

void Logger::setMinLevel(Level level)
{
    state().minLevel.store(level, std::memory_order_relaxed);
}

}  // namespace Armistice
