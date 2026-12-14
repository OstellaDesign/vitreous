/* ARMISTICE OUTPUT PLAN -- implementation. */

#include "armistice/armistice_output_plan.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryFile>

#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#endif

namespace Armistice {

struct NewFileTransactionPins {
#ifdef Q_OS_WIN
    HANDLE handle = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION identity{};
    HANDLE stageHandle = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION stageIdentity{};
#endif
    QString physicalPath;

    ~NewFileTransactionPins()
    {
#ifdef Q_OS_WIN
        if (stageHandle != INVALID_HANDLE_VALUE)
            CloseHandle(stageHandle);
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
#endif
    }
};

namespace {

QString sanitizedTag(QString tag)
{
    tag = tag.trimmed().toUpper();
    tag.replace(QRegularExpression(QStringLiteral("[^A-Z0-9_]+")),
                QStringLiteral("_"));
    tag.remove(QRegularExpression(QStringLiteral("^_+|_+$")));
    return tag.isEmpty() ? QStringLiteral("OUTPUT") : tag;
}

QString taggedCandidate(const QString& desired, const QString& tag, int ordinal)
{
    const QFileInfo info(desired);
    const QString baseName = info.completeBaseName();
    const QString suffix = info.suffix().isEmpty()
        ? QString()
        : QStringLiteral(".") + info.suffix();

    /* Producers commonly make their preferred name self-describing (for
       example, image_MIOSIS.pdf) and then use the same token as the collision
       tag. Do not manufacture image_MIOSIS_MIOSIS.pdf: the preferred name is
       ordinal one, so its first collision is the stable ordinal two. */
    const bool alreadyTagged =
        baseName.compare(tag, Qt::CaseInsensitive) == 0
        || baseName.endsWith(QStringLiteral("_") + tag,
                             Qt::CaseInsensitive);
    if (alreadyTagged) {
        return info.dir().filePath(
            baseName + QStringLiteral("_%1").arg(ordinal + 1) + suffix);
    }

    const QString number = ordinal <= 1
        ? QString()
        : QStringLiteral("_%1").arg(ordinal);
    return info.dir().filePath(baseName
                               + QStringLiteral("_") + tag + number + suffix);
}

bool flushStageToStorage(QFile& file, QString* error)
{
    if (!file.isOpen() && !file.open(QIODevice::ReadWrite)) {
        if (error) {
            *error = QStringLiteral("could not reopen staged output for durability: %1")
                         .arg(file.errorString());
        }
        return false;
    }
    if (!file.flush()) {
        if (error) {
            *error = QStringLiteral("could not flush staged output: %1")
                         .arg(file.errorString());
        }
        return false;
    }
#ifdef Q_OS_WIN
    const intptr_t native =
        _get_osfhandle(static_cast<int>(file.handle()));
    if (native == -1) {
        if (error) {
            *error = QStringLiteral(
                "could not obtain the staged output's Windows handle");
        }
        return false;
    }
    if (!FlushFileBuffers(reinterpret_cast<HANDLE>(native))) {
        const DWORD flushError = GetLastError();
        if (error) {
            *error = QStringLiteral(
                         "could not durably flush staged output (Windows error %1)")
                         .arg(flushError);
        }
        return false;
    }
#endif
    return true;
}

#ifdef Q_OS_WIN
QString extendedWindowsPath(const QString& path)
{
    QString native = QDir::toNativeSeparators(
        QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    if (native.startsWith(QStringLiteral("\\\\?\\")))
        return native;
    if (native.startsWith(QStringLiteral("\\\\"))) {
        return QStringLiteral("\\\\?\\UNC\\") + native.mid(2);
    }
    return QStringLiteral("\\\\?\\") + native;
}

QString qtPathFromFinalHandlePath(QString path)
{
    if (path.startsWith(QStringLiteral("\\\\?\\UNC\\"),
                        Qt::CaseInsensitive)) {
        path = QStringLiteral("\\\\") + path.mid(8);
    } else if (path.startsWith(QStringLiteral("\\\\?\\"),
                               Qt::CaseInsensitive)) {
        path = path.mid(4);
    }
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

bool sameFileIdentity(const BY_HANDLE_FILE_INFORMATION& left,
                      const BY_HANDLE_FILE_INFORMATION& right)
{
    return left.dwVolumeSerialNumber == right.dwVolumeSerialNumber
        && left.nFileIndexHigh == right.nFileIndexHigh
        && left.nFileIndexLow == right.nFileIndexLow;
}

QString finalPathForHandle(HANDLE handle, const QString& subject,
                           QString* error)
{
    const DWORD required = GetFinalPathNameByHandleW(
        handle, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (required == 0) {
        if (error) {
            *error = QStringLiteral("could not resolve %1 (Windows error %2)")
                         .arg(subject)
                         .arg(GetLastError());
        }
        return {};
    }
    std::vector<wchar_t> buffer(static_cast<std::size_t>(required) + 1, L'\0');
    const DWORD actual = GetFinalPathNameByHandleW(
        handle, buffer.data(), static_cast<DWORD>(buffer.size()),
        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (actual == 0
        || static_cast<std::size_t>(actual) >= buffer.size()) {
        if (error) {
            *error = QStringLiteral("could not read %1 (Windows error %2)")
                         .arg(subject)
                         .arg(GetLastError());
        }
        return {};
    }
    return qtPathFromFinalHandlePath(
        QString::fromWCharArray(buffer.data(), static_cast<qsizetype>(actual)));
}

std::unique_ptr<NewFileTransactionPins> pinPhysicalParent(
    const QString& requestedParent,
    QString* error)
{
    const QString nativeParent = extendedWindowsPath(requestedParent);
    /* Deliberately omit FILE_SHARE_DELETE. Windows then refuses deletion or
       rename of this directory, including a rename of an enclosing ancestor,
       until the transaction releases the handle. Read/write sharing remains
       available to normal producers and concurrent output contenders. */
    const HANDLE handle = CreateFileW(
        reinterpret_cast<LPCWSTR>(nativeParent.utf16()),
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        if (error) {
            *error = QStringLiteral(
                         "could not pin the destination parent (Windows error %1)")
                         .arg(GetLastError());
        }
        return {};
    }

    auto pin = std::make_unique<NewFileTransactionPins>();
    pin->handle = handle;
    const bool identified =
        GetFileInformationByHandle(handle, &pin->identity) != FALSE;
    if (!identified
        || (pin->identity.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        const DWORD identityError = identified ? ERROR_DIRECTORY : GetLastError();
        if (error) {
            *error = QStringLiteral(
                         "could not identify the destination parent (Windows error %1)")
                         .arg(identityError);
        }
        return {};
    }

    pin->physicalPath = finalPathForHandle(
        handle, QStringLiteral("the resolved destination parent"), error);
    if (pin->physicalPath.isEmpty()) {
        if (error)
            *error = QStringLiteral("resolved destination parent is empty");
        return {};
    }
    return pin;
}

bool verifyPhysicalParent(const NewFileTransactionPins& pin,
                          QString* error)
{
    if (pin.handle == INVALID_HANDLE_VALUE || pin.physicalPath.isEmpty()) {
        if (error)
            *error = QStringLiteral("destination parent pin is unavailable");
        return false;
    }

    BY_HANDLE_FILE_INFORMATION heldIdentity{};
    if (!GetFileInformationByHandle(pin.handle, &heldIdentity)
        || !sameFileIdentity(pin.identity, heldIdentity)) {
        if (error) {
            *error = QStringLiteral(
                "destination parent identity changed while the transaction was open");
        }
        return false;
    }

    const QString nativeParent = extendedWindowsPath(pin.physicalPath);
    const HANDLE verification = CreateFileW(
        reinterpret_cast<LPCWSTR>(nativeParent.utf16()),
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (verification == INVALID_HANDLE_VALUE) {
        if (error) {
            *error = QStringLiteral(
                         "could not verify the pinned destination parent (Windows error %1)")
                         .arg(GetLastError());
        }
        return false;
    }
    BY_HANDLE_FILE_INFORMATION pathIdentity{};
    const bool identified =
        GetFileInformationByHandle(verification, &pathIdentity) != FALSE;
    const DWORD identityError = identified ? ERROR_SUCCESS : GetLastError();
    CloseHandle(verification);
    if (!identified || !sameFileIdentity(pin.identity, pathIdentity)) {
        if (error) {
            *error = identified
                ? QStringLiteral(
                    "pinned destination path no longer names the selected directory")
                : QStringLiteral(
                      "could not verify destination identity (Windows error %1)")
                      .arg(identityError);
        }
        return false;
    }
    return true;
}

bool pinStagedFile(NewFileTransactionPins* pin,
                   const QString& stagePath,
                   QString* error)
{
    const QString nativeStage = extendedWindowsPath(stagePath);
    const HANDLE handle = CreateFileW(
        reinterpret_cast<LPCWSTR>(nativeStage.utf16()),
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        if (error) {
            *error = QStringLiteral(
                         "could not pin the staged output (Windows error %1)")
                         .arg(GetLastError());
        }
        return false;
    }

    BY_HANDLE_FILE_INFORMATION identity{};
    const bool identified =
        GetFileInformationByHandle(handle, &identity) != FALSE;
    if (!identified
        || (identity.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0
        || (identity.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        const DWORD identityError = identified ? ERROR_INVALID_DATA
                                               : GetLastError();
        CloseHandle(handle);
        if (error) {
            *error = QStringLiteral(
                         "could not identify the staged output (Windows error %1)")
                         .arg(identityError);
        }
        return false;
    }

    pin->stageHandle = handle;
    pin->stageIdentity = identity;
    return true;
}

bool verifyPinnedStage(const NewFileTransactionPins& pin,
                       const QString& expectedPath,
                       QString* error)
{
    if (pin.stageHandle == INVALID_HANDLE_VALUE || expectedPath.isEmpty()) {
        if (error)
            *error = QStringLiteral("staged output identity pin is unavailable");
        return false;
    }

    BY_HANDLE_FILE_INFORMATION heldIdentity{};
    if (!GetFileInformationByHandle(pin.stageHandle, &heldIdentity)
        || !sameFileIdentity(pin.stageIdentity, heldIdentity)) {
        if (error) {
            *error = QStringLiteral(
                "staged output identity changed while the transaction was open");
        }
        return false;
    }

    QString pathError;
    const QString heldPath = finalPathForHandle(
        pin.stageHandle, QStringLiteral("the staged output path"), &pathError);
    if (heldPath.isEmpty()
        || QDir::cleanPath(heldPath).compare(
               QDir::cleanPath(expectedPath), Qt::CaseInsensitive) != 0) {
        if (error) {
            *error = heldPath.isEmpty()
                ? pathError
                : QStringLiteral(
                    "staged output was renamed after it was opened");
        }
        return false;
    }

    const QString nativeStage = extendedWindowsPath(expectedPath);
    const HANDLE verification = CreateFileW(
        reinterpret_cast<LPCWSTR>(nativeStage.utf16()),
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (verification == INVALID_HANDLE_VALUE) {
        if (error) {
            *error = QStringLiteral(
                         "could not verify the staged output (Windows error %1)")
                         .arg(GetLastError());
        }
        return false;
    }
    BY_HANDLE_FILE_INFORMATION pathIdentity{};
    const bool identified =
        GetFileInformationByHandle(verification, &pathIdentity) != FALSE;
    const DWORD identityError = identified ? ERROR_SUCCESS : GetLastError();
    CloseHandle(verification);
    if (!identified || !sameFileIdentity(pin.stageIdentity, pathIdentity)
        || (pathIdentity.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0
        || (pathIdentity.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        if (error) {
            *error = identified
                ? QStringLiteral(
                    "staged output path no longer names the file created by this transaction")
                : QStringLiteral(
                      "could not identify the staged output (Windows error %1)")
                      .arg(identityError);
        }
        return false;
    }
    return true;
}

HANDLE openPinnedStageForPublication(
    const NewFileTransactionPins& pin,
    const QString& expectedPath,
    QString* error)
{
    const QString nativeStage = extendedWindowsPath(expectedPath);
    /* Acquire the byte/name freeze before the final path verification. A
       writer or renamer that is already live makes this open fail; one that
       races afterward is denied by this handle's restrictive sharing. */
    const HANDLE publication = CreateFileW(
        reinterpret_cast<LPCWSTR>(nativeStage.utf16()),
        GENERIC_READ | GENERIC_WRITE | DELETE,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (publication == INVALID_HANDLE_VALUE) {
        if (error) {
            *error = QStringLiteral(
                         "could not open the staged output for publication (Windows error %1)")
                         .arg(GetLastError());
        }
        return INVALID_HANDLE_VALUE;
    }

    BY_HANDLE_FILE_INFORMATION identity{};
    const bool identified =
        GetFileInformationByHandle(publication, &identity) != FALSE;
    const DWORD identityError = identified ? ERROR_SUCCESS : GetLastError();
    if (!identified || !sameFileIdentity(pin.stageIdentity, identity)
        || (identity.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0
        || (identity.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        CloseHandle(publication);
        if (error) {
            *error = identified
                ? QStringLiteral(
                    "staged output changed while publication was being acquired")
                : QStringLiteral(
                      "could not identify the publication handle (Windows error %1)")
                      .arg(identityError);
        }
        return INVALID_HANDLE_VALUE;
    }
    if (!verifyPinnedStage(pin, expectedPath, error)) {
        CloseHandle(publication);
        return INVALID_HANDLE_VALUE;
    }
    return publication;
}

bool renameOpenedStage(HANDLE stage, const QString& destination,
                       DWORD* error)
{
    const QString nativeDestination = extendedWindowsPath(destination);
    const std::size_t nameCharacters =
        static_cast<std::size_t>(nativeDestination.size());
    if (nameCharacters
            > std::numeric_limits<DWORD>::max() / sizeof(wchar_t)
        || nameCharacters
            > (std::numeric_limits<std::size_t>::max()
               - offsetof(FILE_RENAME_INFO, FileName) - sizeof(wchar_t))
                   / sizeof(wchar_t)) {
        if (error)
            *error = ERROR_FILENAME_EXCED_RANGE;
        return false;
    }

    const DWORD nameBytes = static_cast<DWORD>(
        nameCharacters * sizeof(wchar_t));
    const std::size_t infoSize = offsetof(FILE_RENAME_INFO, FileName)
        + static_cast<std::size_t>(nameBytes) + sizeof(wchar_t);
    if (infoSize > std::numeric_limits<DWORD>::max()) {
        if (error)
            *error = ERROR_FILENAME_EXCED_RANGE;
        return false;
    }
    std::vector<unsigned char> storage(infoSize, 0);
    auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
    rename->ReplaceIfExists = FALSE;
    rename->RootDirectory = nullptr;
    rename->FileNameLength = nameBytes;
    std::memcpy(rename->FileName, nativeDestination.utf16(), nameBytes);
    if (SetFileInformationByHandle(
            stage, FileRenameInfo, rename, static_cast<DWORD>(infoSize))
        == FALSE) {
        if (error)
            *error = GetLastError();
        return false;
    }
    if (error)
        *error = ERROR_SUCCESS;
    return true;
}

bool cleanupIdentityBoundStage(
    HANDLE* stageHandle,
    const BY_HANDLE_FILE_INFORMATION& stageIdentity)
{
    if (!stageHandle || *stageHandle == INVALID_HANDLE_VALUE)
        return true;

    BY_HANDLE_FILE_INFORMATION heldIdentity{};
    if (!GetFileInformationByHandle(*stageHandle, &heldIdentity)
        || !sameFileIdentity(stageIdentity, heldIdentity)) {
        return false;
    }

    QString ignoredError;
    const QString currentPath = finalPathForHandle(
        *stageHandle, QStringLiteral("the staged output during cleanup"),
        &ignoredError);
    if (currentPath.isEmpty())
        return false;

    const QString nativeCurrent = extendedWindowsPath(currentPath);
    const HANDLE cleanup = CreateFileW(
        reinterpret_cast<LPCWSTR>(nativeCurrent.utf16()),
        DELETE | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (cleanup == INVALID_HANDLE_VALUE)
        return false;

    BY_HANDLE_FILE_INFORMATION cleanupIdentity{};
    const bool identified =
        GetFileInformationByHandle(cleanup, &cleanupIdentity) != FALSE;
    if (!identified || !sameFileIdentity(stageIdentity, cleanupIdentity)) {
        CloseHandle(cleanup);
        return false;
    }

    FILE_DISPOSITION_INFO disposition{};
    disposition.DeleteFile = TRUE;
    const bool marked = SetFileInformationByHandle(
        cleanup, FileDispositionInfo, &disposition, sizeof(disposition)) != FALSE;
    CloseHandle(cleanup);
    if (!marked)
        return false;

    CloseHandle(*stageHandle);
    *stageHandle = INVALID_HANDLE_VALUE;
    return true;
}

bool cleanupPinnedStage(NewFileTransactionPins* pin)
{
    return !pin || cleanupIdentityBoundStage(
        &pin->stageHandle, pin->stageIdentity);
}

struct DeferredStagePin {
    HANDLE handle = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION identity{};
};

struct DeferredStageRegistry {
    std::mutex mutex;
    std::vector<DeferredStagePin> stages;

    ~DeferredStageRegistry()
    {
        for (const DeferredStagePin& stage : stages) {
            if (stage.handle != INVALID_HANDLE_VALUE)
                CloseHandle(stage.handle);
        }
    }
};

DeferredStageRegistry& deferredStageRegistry()
{
    static DeferredStageRegistry registry;
    return registry;
}

void deferPinnedStage(NewFileTransactionPins* pin)
{
    if (!pin || pin->stageHandle == INVALID_HANDLE_VALUE)
        return;

    DeferredStagePin deferred{pin->stageHandle, pin->stageIdentity};
    pin->stageHandle = INVALID_HANDLE_VALUE;
    DeferredStageRegistry& registry = deferredStageRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    /* Bound hostile-lock resource use. Exceeding this ceiling may leave the
       newest stage for manual cleanup, but never authorizes path-only delete. */
    constexpr std::size_t kMaxDeferredStages = 256;
    if (registry.stages.size() >= kMaxDeferredStages) {
        CloseHandle(deferred.handle);
        return;
    }
    registry.stages.push_back(deferred);
}

void scavengeDeferredStages()
{
    DeferredStageRegistry& registry = deferredStageRegistry();
    std::vector<DeferredStagePin> pending;
    {
        std::lock_guard<std::mutex> lock(registry.mutex);
        pending.swap(registry.stages);
    }

    std::vector<DeferredStagePin> stillLocked;
    for (DeferredStagePin& stage : pending) {
        if (!cleanupIdentityBoundStage(&stage.handle, stage.identity))
            stillLocked.push_back(stage);
    }

    if (stillLocked.empty())
        return;
    std::lock_guard<std::mutex> lock(registry.mutex);
    constexpr std::size_t kMaxDeferredStages = 256;
    for (const DeferredStagePin& stage : stillLocked) {
        if (registry.stages.size() < kMaxDeferredStages) {
            registry.stages.push_back(stage);
        } else if (stage.handle != INVALID_HANDLE_VALUE) {
            CloseHandle(stage.handle);
        }
    }
}
#endif

}  // namespace

OutputPlan::OutputPlan(const QStringList& protectedPaths)
{
    for (const QString& path : protectedPaths)
        protectPath(path);
}

QString OutputPlan::comparisonKey(const QString& path)
{
    const QFileInfo info(path);
    QString key;
    if (info.exists())
        key = info.canonicalFilePath();
    if (key.isEmpty()) {
        /* The immediate parent can itself be a not-yet-created output tree.
           Walk upward until something exists, canonicalize that physical
           ancestor, then reattach every missing segment. This makes
           `junction/new/sub/file` and `target/new/sub/file` one reservation. */
        QString ancestor = QDir::cleanPath(info.absolutePath());
        QStringList missingSegments;
        while (!QFileInfo::exists(ancestor)) {
            const QFileInfo absent(ancestor);
            const QString parent = QDir::cleanPath(absent.absolutePath());
            if (parent == ancestor)
                break;
            missingSegments.prepend(absent.fileName());
            ancestor = parent;
        }

        QString canonicalAncestor = QFileInfo(ancestor).canonicalFilePath();
        if (canonicalAncestor.isEmpty())
            canonicalAncestor = ancestor;
        for (const QString& segment : std::as_const(missingSegments))
            canonicalAncestor = QDir(canonicalAncestor).filePath(segment);
        key = QDir(canonicalAncestor).filePath(info.fileName());
    }
    key = QDir::cleanPath(key);
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    return key;
}

void OutputPlan::protectPath(const QString& path)
{
    if (!path.trimmed().isEmpty())
        m_protected.insert(comparisonKey(path));
}

bool OutputPlan::unavailable(const QString& path) const
{
    const QString key = comparisonKey(path);
    return m_protected.contains(key)
        || m_reserved.contains(key)
        || QFileInfo::exists(path);
}

QString OutputPlan::reserve(const QString& desiredPath,
                            const QString& collisionTag,
                            QString* error)
{
    if (error) error->clear();
    if (desiredPath.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("output path is empty");
        return {};
    }

    QString candidate = QFileInfo(desiredPath).absoluteFilePath();
    if (!unavailable(candidate)) {
        m_reserved.insert(comparisonKey(candidate));
        return candidate;
    }

    const QString tag = sanitizedTag(collisionTag);
    /* A finite ceiling turns a hostile pre-populated directory into a clear
       failure rather than an unbounded naming loop. */
    constexpr int kMaxCandidates = 10000;
    for (int ordinal = 1; ordinal <= kMaxCandidates; ++ordinal) {
        candidate = taggedCandidate(desiredPath, tag, ordinal);
        if (!unavailable(candidate)) {
            m_reserved.insert(comparisonKey(candidate));
            return QFileInfo(candidate).absoluteFilePath();
        }
    }

    if (error) {
        *error = QStringLiteral("could not reserve a unique output name after %1 attempts")
                     .arg(kMaxCandidates);
    }
    return {};
}

NewFileTransaction::NewFileTransaction(QString destination)
    : m_destination(destination.trimmed().isEmpty()
          ? QString()
          : QFileInfo(std::move(destination)).absoluteFilePath())
{
}

NewFileTransaction::~NewFileTransaction()
{
    cancel();
#ifdef Q_OS_WIN
    /* A foreign delete-denying handle can outlive this object. Preserve our
       live file-ID proof in the bounded process janitor so a later transaction
       can retry safely after that handle closes. */
    deferPinnedStage(m_parentPin.get());
#endif
}

bool NewFileTransaction::open(QString* error)
{
    if (error) error->clear();
#ifdef Q_OS_WIN
    scavengeDeferredStages();
#endif
    if (m_finished || m_committed || m_staging || !m_stagingPath.isEmpty()) {
        if (error) {
            *error = m_committed
                ? QStringLiteral("output transaction is already committed")
                : m_finished
                    ? QStringLiteral("output transaction is already finished")
                    : QStringLiteral("output transaction is already open");
        }
        return false;
    }
    if (m_destination.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("destination path is empty");
        return false;
    }

    const QFileInfo destination(m_destination);
    if (!QDir().mkpath(destination.absolutePath())) {
        if (error) {
            *error = QStringLiteral("could not create output directory: %1")
                         .arg(destination.absolutePath());
        }
        return false;
    }

#ifdef Q_OS_WIN
    m_parentPin = pinPhysicalParent(destination.absolutePath(), error);
    if (!m_parentPin)
        return false;
    m_pinnedDestination = QDir(m_parentPin->physicalPath).filePath(
        destination.fileName());
#else
    m_pinnedDestination = m_destination;
#endif

    const QString suffix = destination.suffix().isEmpty()
        ? QString()
        : QStringLiteral(".") + destination.suffix();
    const QString stageParent = QFileInfo(m_pinnedDestination).absolutePath();
    /* The fixed short leaf avoids exceeding the filesystem component limit
       when the destination itself already has a long base name. */
    const QString pattern = QDir(stageParent).filePath(
        QStringLiteral(".armistice_part_XXXXXX%1").arg(suffix));
    auto staging = std::make_unique<QTemporaryFile>(pattern);
    staging->setAutoRemove(true);
    if (!staging->open()) {
        if (error) {
            *error = QStringLiteral("could not create staged output: %1")
                         .arg(staging->errorString());
        }
        m_parentPin.reset();
        m_pinnedDestination.clear();
        return false;
    }
    m_stagingPath = staging->fileName();
#ifdef Q_OS_WIN
    if (!pinStagedFile(m_parentPin.get(), m_stagingPath, error)) {
        staging->close();
        m_stagingPath.clear();
        m_parentPin.reset();
        m_pinnedDestination.clear();
        return false;
    }
    /* From this point onward cleanup is identity-bound. QTemporaryFile must
       never remove a same-name leaf that replaced the file we created. */
    staging->setAutoRemove(false);
#endif
    m_staging = std::move(staging);
    return true;
}

QFile* NewFileTransaction::device() noexcept
{
    return m_staging.get();
}

QString NewFileTransaction::stagingPath()
{
#ifdef Q_OS_WIN
    if (m_staging && !m_staging->isOpen()) {
        m_staging->setAutoRemove(false);
        m_staging.reset();
    }
#endif
    return m_stagingPath;
}

bool NewFileTransaction::commit(QString* error)
{
    return commitImpl(-1, error);
}

bool NewFileTransaction::commitBounded(qint64 maximumBytes, QString* error)
{
    if (error) error->clear();
    if (maximumBytes < 0) {
        if (error) {
            *error = QStringLiteral(
                "bounded output ceiling cannot be negative");
        }
        return false;
    }
    return commitImpl(maximumBytes, error);
}

bool NewFileTransaction::commitImpl(qint64 maximumBytes, QString* error)
{
    if (error) error->clear();
#ifdef Q_OS_WIN
    if (m_stagingPath.isEmpty() || !m_parentPin
        || m_committed || m_finished) {
        if (error) *error = QStringLiteral("output transaction is not open");
        return false;
    }
    if (!verifyPhysicalParent(*m_parentPin, error))
        return false;

    auto finishTerminalFailure = [this, error]() -> bool {
        m_finished = true;
        m_publicationOutcome =
            NewFilePublicationOutcome::DefinitelyNotPublished;
        if (m_staging) {
            if (m_staging->isOpen())
                m_staging->close();
            m_staging->setAutoRemove(false);
            m_staging.reset();
        }
        if (cleanupPinnedStage(m_parentPin.get())) {
            m_stagingPath.clear();
            m_parentPin.reset();
            m_pinnedDestination.clear();
        } else if (error) {
            *error += QStringLiteral(
                "; staged file retained for cleanup (identity-bound)");
        }
        return false;
    };

    /* The read-attributes pin survives external encoders closing our Qt
       device. Both its current name and the leaf identity must still match
       before any bytes or namespace entry are trusted. */
    if (!verifyPinnedStage(*m_parentPin, m_stagingPath, error))
        return finishTerminalFailure();

    if (m_staging && m_staging->isOpen()) {
        if (!flushStageToStorage(*m_staging, error))
            return false;
        m_staging->close();
    }
    if (m_staging) {
        m_staging->setAutoRemove(false);
        m_staging.reset();
    }

    /* The handle-based rename below is authoritative, but this preflight
       preserves the clearest error and avoids asking for DELETE access when a
       known concurrent winner plus a delete-denying reader owns the outcome. */
    if (QFileInfo::exists(m_pinnedDestination)) {
        if (error) {
            *error = QStringLiteral("output appeared during processing: %1")
                         .arg(m_destination);
        }
        return finishTerminalFailure();
    }

    const HANDLE publication = openPinnedStageForPublication(
        *m_parentPin, m_stagingPath, error);
    if (publication == INVALID_HANDLE_VALUE)
        return finishTerminalFailure();

    if (maximumBytes >= 0) {
        LARGE_INTEGER stagedSize{};
        const BOOL sized = GetFileSizeEx(publication, &stagedSize);
        if (sized == FALSE || stagedSize.QuadPart < 0) {
            const DWORD sizeError = sized == FALSE
                ? GetLastError() : ERROR_INVALID_DATA;
            CloseHandle(publication);
            if (error) {
                *error = QStringLiteral(
                             "could not verify bounded staged output size "
                             "(Windows error %1)")
                             .arg(sizeError);
            }
            return finishTerminalFailure();
        }
        if (stagedSize.QuadPart > maximumBytes) {
            const qint64 actualBytes = stagedSize.QuadPart;
            CloseHandle(publication);
            if (error) {
                *error = QStringLiteral(
                             "staged output is %1 bytes; the ceiling is %2 "
                             "bytes; nothing was published")
                             .arg(actualBytes)
                             .arg(maximumBytes);
            }
            return finishTerminalFailure();
        }
    }

    if (FlushFileBuffers(publication) == FALSE) {
        const DWORD flushError = GetLastError();
        CloseHandle(publication);
        if (error) {
            *error = QStringLiteral(
                         "could not durably flush staged output (Windows error %1)")
                         .arg(flushError);
        }
        return false;
    }

    DWORD renameError = ERROR_SUCCESS;
    if (!renameOpenedStage(publication, m_pinnedDestination, &renameError)) {
        CloseHandle(publication);
        if (error) {
            *error = QFileInfo::exists(m_pinnedDestination)
                ? QStringLiteral("output appeared during processing: %1")
                      .arg(m_destination)
                : QStringLiteral(
                      "could not publish the identity-bound staged output (Windows error %1)")
                      .arg(renameError);
        }
        return finishTerminalFailure();
    }

    const bool durable = FlushFileBuffers(publication) != FALSE;
    const DWORD durabilityError = durable ? ERROR_SUCCESS : GetLastError();
    CloseHandle(publication);
    if (m_parentPin->stageHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(m_parentPin->stageHandle);
        m_parentPin->stageHandle = INVALID_HANDLE_VALUE;
    }
    m_finished = true;
    m_committed = true;
    m_publicationOutcome = durable
        ? NewFilePublicationOutcome::PublishedDurably
        : NewFilePublicationOutcome::PublishedDurabilityUnconfirmed;
    m_stagingPath.clear();
    m_parentPin.reset();
    m_pinnedDestination.clear();
    if (!durable) {
        if (error) {
            *error = QStringLiteral(
                         "output was published, but its final durability flush failed (Windows error %1)")
                         .arg(durabilityError);
        }
        return false;
    }
    return true;
#else
    if (!m_staging || m_committed || m_finished) {
        if (error) *error = QStringLiteral("output transaction is not open");
        return false;
    }
    if (m_staging->isOpen()) {
        if (!flushStageToStorage(*m_staging, error))
            return false;
        m_staging->close();
    } else {
        QFile stage(m_staging->fileName());
        if (!flushStageToStorage(stage, error))
            return false;
        stage.close();
    }

    /* POSIX rename does not provide Windows-style mandatory share denial.
       Check as late as possible after the durable stage flush; this is the
       best-effort equivalent while preserving the existing atomic rename. */
    if (maximumBytes >= 0) {
        const QFileInfo staged(m_staging->fileName());
        if (!staged.isFile() || staged.isSymLink() || staged.size() < 0) {
            if (error) {
                *error = QStringLiteral(
                    "could not verify bounded staged output size");
            }
            cancel();
            return false;
        }
        if (staged.size() > maximumBytes) {
            const qint64 actualBytes = staged.size();
            if (error) {
                *error = QStringLiteral(
                             "staged output is %1 bytes; the ceiling is %2 "
                             "bytes; nothing was published")
                             .arg(actualBytes)
                             .arg(maximumBytes);
            }
            cancel();
            return false;
        }
    }

    const bool renamed = m_staging->rename(m_pinnedDestination);
    m_finished = true;
    if (!renamed) {
        m_publicationOutcome =
            NewFilePublicationOutcome::DefinitelyNotPublished;
        if (error) {
            *error = QFileInfo::exists(m_pinnedDestination)
                ? QStringLiteral("output appeared during processing: %1")
                      .arg(m_destination)
                : QStringLiteral("could not publish staged output: %1")
                      .arg(m_staging->errorString());
        }
        return false;
    }
    m_staging->setAutoRemove(false);
    m_committed = true;
    m_publicationOutcome = NewFilePublicationOutcome::PublishedDurably;
    m_stagingPath.clear();
    m_pinnedDestination.clear();
    return true;
#endif
}

void NewFileTransaction::cancel()
{
    if (m_committed)
        return;
    m_finished = true;
    m_publicationOutcome =
        NewFilePublicationOutcome::DefinitelyNotPublished;
#ifdef Q_OS_WIN
    if (m_staging) {
        if (m_staging->isOpen())
            m_staging->close();
        m_staging->setAutoRemove(false);
        m_staging.reset();
    }
    if (!m_stagingPath.isEmpty()
        && cleanupPinnedStage(m_parentPin.get())) {
        m_stagingPath.clear();
    }
#else
    if (m_staging) {
        if (m_staging->isOpen())
            m_staging->close();
        if (m_staging->remove())
            m_stagingPath.clear();
        m_staging.reset();
    }
    if (!m_stagingPath.isEmpty()) {
        if (QFile::remove(m_stagingPath))
            m_stagingPath.clear();
    }
#endif
    if (m_stagingPath.isEmpty()) {
        m_parentPin.reset();
        m_pinnedDestination.clear();
    }
}

}  // namespace Armistice
