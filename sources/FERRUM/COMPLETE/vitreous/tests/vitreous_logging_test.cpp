/* VITREOUS PORTABLE LOGGING TEST -- explicit paths, rotation and recovery. */

#include "vitreous_logging_test.h"
#include "armistice/armistice_logging.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTemporaryDir>

namespace {

using Armistice::Logger;

class LoggerTestScope {
public:
    LoggerTestScope() : m_previousDirectory(QDir::currentPath())
    {
        Logger::shutdown();
    }
    ~LoggerTestScope()
    {
        Logger::shutdown();
        QDir::setCurrent(m_previousDirectory);
    }

private:
    QString m_previousDirectory;
};

bool readFile(const QString& path, QByteArray* contents)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    *contents = file.readAll();
    return file.error() == QFileDevice::NoError;
}

bool writeFile(const QString& path, const QByteArray& contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           file.write(contents) == contents.size() && file.flush();
}

}  // namespace

bool verifyPortableLogging(QString* error)
{
    if (error) error->clear();
    const auto fail = [error](const QString& message) {
        if (error) *error = message;
        return false;
    };

    // The scope ends before temp cleanup so no current directory or logger
    // handle prevents removal of this test-owned directory on Windows.
    QTemporaryDir temp(QDir::tempPath() +
                       QStringLiteral("/vitreous_portable_logging_XXXXXX"));
    if (!temp.isValid()) return fail(QStringLiteral("temporary directory"));
    LoggerTestScope scope;
    if (!QDir::setCurrent(temp.path()))
        return fail(QStringLiteral("temporary working directory"));

    const QDir root(temp.path());
    const QString chosen = root.filePath(QStringLiteral("logs_\u03c6"));
    const QString logPath = QDir(chosen).filePath(QStringLiteral("grimoire.log"));
    Logger::init(QStringLiteral("VITREOUS_LOG_TEST"), chosen);
    if (Logger::logPath() != logPath)
        return fail(QStringLiteral("explicit directory was not used exactly"));
    Logger::error(QStringLiteral("portable first destination marker"));

    // Initialization remains idempotent across both valid and invalid attempts.
    const QString ignored = root.filePath(QStringLiteral("ignored_destination"));
    Logger::init(QStringLiteral("IGNORED"), ignored);
    Logger::init(QStringLiteral("IGNORED"), QString());
    if (Logger::logPath() != logPath || QFileInfo::exists(ignored))
        return fail(QStringLiteral("first initialization did not retain its destination"));
    Logger::shutdown();
    if (!Logger::logPath().isEmpty())
        return fail(QStringLiteral("shutdown retained the previous log path"));

    QByteArray content;
    if (!readFile(logPath, &content) ||
        !content.contains("VITREOUS_LOG_TEST SESSION START") ||
        !content.contains("portable first destination marker")) {
        return fail(QStringLiteral("chosen log lacks session and content markers"));
    }
    if (QFileInfo::exists(root.filePath(QStringLiteral("grimoire.log"))))
        return fail(QStringLiteral("explicit initialization wrote into cwd"));

    // Force existing rotation with known bytes and verify the entire old log.
    QByteArray oversized(2 * 1024 * 1024 + 1, 'x');
    oversized += "\nportable rotation predecessor\n";
    if (!writeFile(logPath, oversized))
        return fail(QStringLiteral("oversized log fixture"));
    Logger::init(QStringLiteral("VITREOUS_LOG_ROTATION"), chosen);
    Logger::error(QStringLiteral("portable rotation successor"));
    Logger::shutdown();
    QByteArray previous;
    if (!readFile(logPath + QStringLiteral(".1"), &previous) ||
        previous != oversized || !readFile(logPath, &content) ||
        !content.contains("VITREOUS_LOG_ROTATION SESSION START") ||
        !content.contains("portable rotation successor") ||
        content.contains("portable rotation predecessor")) {
        return fail(QStringLiteral("rotation did not preserve predecessor and new contents"));
    }

    // Explicit invalid paths must not choose cwd or revive a prior destination.
    const QStringList invalidPaths = {
        QString(), QStringLiteral("   "), QStringLiteral("relative_logs"),
#ifdef Q_OS_WIN
        QStringLiteral("C:relative_logs"),
        QStringLiteral("C:"), QStringLiteral("/root_relative_logs"),
        QStringLiteral("\\root_relative_logs"),
#endif
    };
    for (const QString& invalid : invalidPaths) {
        Logger::init(QStringLiteral("VITREOUS_LOG_REJECTED"), invalid);
        if (!Logger::logPath().isEmpty())
            return fail(QStringLiteral("empty or relative log directory was accepted"));
        Logger::shutdown();
    }
    if (QFileInfo::exists(root.filePath(QStringLiteral("relative_logs"))) ||
        QFileInfo::exists(root.filePath(QStringLiteral("grimoire.log")))) {
        return fail(QStringLiteral("invalid path created a current-directory log"));
    }

    // A regular file cannot be a directory. This exercises failure without
    // changing ACLs or depending on the current account's privilege level.
    const QString blocked = root.filePath(QStringLiteral("blocked_directory"));
    const QByteArray untouched("retain this regular-file fixture\n");
    if (!writeFile(blocked, untouched))
        return fail(QStringLiteral("blocked destination fixture"));
    Logger::init(QStringLiteral("VITREOUS_LOG_FAILED"), blocked);
    if (!Logger::logPath().isEmpty())
        return fail(QStringLiteral("regular-file directory did not fail closed"));
    Logger::shutdown();
    if (!readFile(blocked, &content) || content != untouched)
        return fail(QStringLiteral("failed destination changed its regular file"));

    // Also reach the file-open failure branch after directory creation succeeds.
    const QString blockedFileDirectory = root.filePath(QStringLiteral("blocked_file"));
    if (!QDir().mkpath(QDir(blockedFileDirectory).filePath(
            QStringLiteral("grimoire.log")))) {
        return fail(QStringLiteral("blocked log-file fixture"));
    }
    Logger::init(QStringLiteral("VITREOUS_LOG_FILE_FAILED"), blockedFileDirectory);
    if (!Logger::logPath().isEmpty())
        return fail(QStringLiteral("unopenable log file exposed a successful path"));
    Logger::shutdown();

    const QString recovered = root.filePath(QStringLiteral("recovered_logs"));
    const QString recoveredPath = QDir(recovered).filePath(QStringLiteral("grimoire.log"));
    Logger::init(QStringLiteral("VITREOUS_LOG_RECOVERED"), recovered);
    if (Logger::logPath() != recoveredPath)
        return fail(QStringLiteral("shutdown and reinit did not recover after failure"));
    Logger::error(QStringLiteral("portable recovery marker"));
    Logger::shutdown();
    if (!readFile(recoveredPath, &content) ||
        !content.contains("VITREOUS_LOG_RECOVERED SESSION START") ||
        !content.contains("portable recovery marker")) {
        return fail(QStringLiteral("recovered logger did not write new session contents"));
    }
    return true;
}
