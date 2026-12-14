/* GS TEMP LIFECYCLE -- implementation. */

#include "gs_temp_lifecycle.h"
#include "armistice/armistice_runtime.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

#include <limits>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace VitreousGsTemp {
namespace {

constexpr qint64 kLegacyGraceSeconds = 7LL * 24LL * 60LL * 60LL;

enum class OwnerState {
    Live,
    Dead,
    Unknown,
};

QString resolvedDirectory(const QString& requested)
{
    if (Armistice::Runtime::isPortable())
        return Armistice::Runtime::portableDirectory(QStringLiteral("temp"));
    const QString directory = requested.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
        : requested;
    return QFileInfo(directory).absoluteFilePath();
}

#ifdef Q_OS_WIN
quint64 fileTimeToken(const FILETIME& value)
{
    return (quint64(value.dwHighDateTime) << 32U) |
           quint64(value.dwLowDateTime);
}

quint64 processCreationToken(HANDLE process)
{
    FILETIME creation = {};
    FILETIME exit = {};
    FILETIME kernel = {};
    FILETIME user = {};
    return GetProcessTimes(process, &creation, &exit, &kernel, &user)
        ? fileTimeToken(creation)
        : 0;
}

OwnerState ownerState(DWORD pid, quint64 expectedCreation)
{
    const HANDLE process = OpenProcess(
        SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return GetLastError() == ERROR_INVALID_PARAMETER
            ? OwnerState::Dead
            : OwnerState::Unknown;
    }

    const DWORD wait = WaitForSingleObject(process, 0);
    if (wait == WAIT_OBJECT_0) {
        CloseHandle(process);
        return OwnerState::Dead;
    }
    if (wait != WAIT_TIMEOUT) {
        CloseHandle(process);
        return OwnerState::Unknown;
    }

    // A zero creation token means the producer could not query itself. In
    // that exceptional case, a live PID is preserved rather than risking a
    // cross-instance delete.
    if (expectedCreation == 0) {
        CloseHandle(process);
        return OwnerState::Live;
    }

    const quint64 actualCreation = processCreationToken(process);
    if (actualCreation == 0) {
        const bool exited = WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
        CloseHandle(process);
        return exited ? OwnerState::Dead : OwnerState::Unknown;
    }

    CloseHandle(process);
    return actualCreation == expectedCreation
        ? OwnerState::Live
        : OwnerState::Dead;  // PID was reused by a different process.
}
#endif

bool removeOwnedFile(const QString& path, ScavengeResult* result)
{
    if (QFile::remove(path)) {
        ++result->removed;
        return true;
    }
    ++result->failures;
    return false;
}

}  // namespace

QString processOwnedTemplate(const QString& directory)
{
    const QString root = resolvedDirectory(directory);
    if (root.isEmpty()) return {};
#ifdef Q_OS_WIN
    const DWORD pid = GetCurrentProcessId();
    const quint64 creation = processCreationToken(GetCurrentProcess());
#else
    const quint64 pid = 0;
    const quint64 creation = 0;
#endif
    const QString creationHex = QString::number(creation, 16)
                                    .rightJustified(16, QLatin1Char('0'));
    return QDir(root).filePath(
        QStringLiteral("vitreous_ps_p%1_t%2_XXXXXX.pdf")
            .arg(pid)
            .arg(creationHex));
}

ScavengeResult scavengeOrphans(const QString& directory)
{
    ScavengeResult result;
    const QString root = resolvedDirectory(directory);
    if (root.isEmpty()) {
        ++result.failures;
        return result;
    }
    const QDir temp(root);
    if (!temp.exists()) return result;

    const QRegularExpression ownedName(
        QStringLiteral(
            R"(^vitreous_ps_p([1-9][0-9]*)_t([0-9a-f]{16})_[A-Za-z0-9]{6}\.pdf$)"),
        QRegularExpression::CaseInsensitiveOption);
    const QFileInfoList candidates = temp.entryInfoList(
        {QStringLiteral("vitreous_ps_*.pdf")},
        QDir::Files | QDir::NoSymLinks,
        QDir::Name);
    const QDateTime now = QDateTime::currentDateTimeUtc();

    for (const QFileInfo& candidate : candidates) {
        const QRegularExpressionMatch match = ownedName.match(candidate.fileName());
        if (match.hasMatch()) {
#ifdef Q_OS_WIN
            bool pidOk = false;
            bool creationOk = false;
            const qulonglong pidValue = match.captured(1).toULongLong(&pidOk, 10);
            const qulonglong creation = match.captured(2).toULongLong(&creationOk, 16);
            if (pidOk && creationOk && pidValue > 0 &&
                pidValue <= (std::numeric_limits<DWORD>::max)()) {
                switch (ownerState(static_cast<DWORD>(pidValue), creation)) {
                case OwnerState::Dead:
                    removeOwnedFile(candidate.absoluteFilePath(), &result);
                    break;
                case OwnerState::Live:
                    ++result.preservedLive;
                    break;
                case OwnerState::Unknown:
                    ++result.preservedUnknown;
                    break;
                }
                continue;
            }
#endif
            // A syntactically owned name with unparseable ownership is safer
            // under the same conservative age policy as a legacy file.
        }

        const QDateTime modified = candidate.lastModified().toUTC();
        if (modified.isValid() && modified.secsTo(now) >= kLegacyGraceSeconds) {
            removeOwnedFile(candidate.absoluteFilePath(), &result);
        } else {
            ++result.preservedRecentLegacy;
        }
    }

    return result;
}

}  // namespace VitreousGsTemp
