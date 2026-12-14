/* EMBEDDED BRIDGE LOADER -- implementation. */

#include "embedded_bridge_loader.h"
#include "armistice/armistice_runtime.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVector>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace VitreousBridge {
namespace {

struct Payload {
    QString fileName;
    QByteArray bytes;
    QByteArray sha256;
};

QString systemErrorMessage(unsigned long code)
{
#ifdef Q_OS_WIN
    wchar_t* buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, static_cast<DWORD>(code),
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    const QString message = length && buffer
        ? QString::fromWCharArray(buffer, static_cast<int>(length)).trimmed()
        : QStringLiteral("Windows error %1").arg(code);
    if (buffer) LocalFree(buffer);
    return message;
#else
    return QStringLiteral("platform error %1").arg(code);
#endif
}

bool isSafeFileName(const QString& fileName)
{
    return !fileName.isEmpty() && fileName != QStringLiteral(".") &&
           fileName != QStringLiteral("..") &&
           !fileName.contains(QLatin1Char('/')) &&
           !fileName.contains(QLatin1Char('\\')) &&
           QFileInfo(fileName).fileName() == fileName;
}

bool readEmbeddedResource(int resourceId, QByteArray* bytes, QString* error)
{
#ifdef Q_OS_WIN
    const HMODULE executable = GetModuleHandleW(nullptr);
    const HRSRC resource = FindResourceW(
        executable, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (!resource) {
        *error = QStringLiteral("resource %1 was not found: %2")
                     .arg(resourceId)
                     .arg(systemErrorMessage(GetLastError()));
        return false;
    }

    const HGLOBAL loaded = LoadResource(executable, resource);
    if (!loaded) {
        *error = QStringLiteral("resource %1 could not be loaded: %2")
                     .arg(resourceId)
                     .arg(systemErrorMessage(GetLastError()));
        return false;
    }

    const DWORD size = SizeofResource(executable, resource);
    const void* data = LockResource(loaded);
    if (!data || size == 0) {
        *error = QStringLiteral("resource %1 is empty or inaccessible")
                     .arg(resourceId);
        return false;
    }

    *bytes = QByteArray(static_cast<const char*>(data),
                        static_cast<qsizetype>(size));
    return true;
#else
    Q_UNUSED(resourceId);
    Q_UNUSED(bytes);
    *error = QStringLiteral("embedded bridges are only supported on Windows");
    return false;
#endif
}

bool fileMatches(const QString& path, qint64 expectedSize,
                 const QByteArray& expectedSha256)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() != expectedSize)
        return false;

    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return false;
    return hash.result() == expectedSha256;
}

bool materializePayload(const QString& path, const Payload& payload,
                        QString* error)
{
    if (fileMatches(path, payload.bytes.size(), payload.sha256)) return true;

    QSaveFile output(path);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("could not open atomic bridge destination '%1': %2")
                     .arg(path, output.errorString());
        return false;
    }

    const qint64 written = output.write(payload.bytes);
    if (written != payload.bytes.size()) {
        *error = QStringLiteral("incomplete bridge write for '%1': wrote %2 of %3 bytes (%4)")
                     .arg(path)
                     .arg(written)
                     .arg(payload.bytes.size())
                     .arg(output.errorString());
        output.cancelWriting();
        return false;
    }

    if (!output.commit()) {
        // A concurrent Vitreous process may have won the same atomic replace.
        // Accept that race only when the final destination is byte-identical.
        if (fileMatches(path, payload.bytes.size(), payload.sha256)) return true;
        *error = QStringLiteral("could not commit bridge '%1': %2")
                     .arg(path, output.errorString());
        return false;
    }

    if (!fileMatches(path, payload.bytes.size(), payload.sha256)) {
        *error = QStringLiteral("post-write SHA-256 verification failed for '%1'")
                     .arg(path);
        return false;
    }
    return true;
}

}  // namespace

QString ExtractedBundle::path(const char* fileName) const
{
    return files.value(QString::fromLatin1(fileName ? fileName : ""));
}

ExtractedBundle extractBundle(
    std::initializer_list<EmbeddedResource> resources)
{
    ExtractedBundle result;
    if (resources.size() == 0) {
        result.error = QStringLiteral("bridge bundle has no resources");
        return result;
    }

    // Dependencies live beside the decoder and participate in its content
    // address. LoadLibraryEx's DLL-local search can resolve them without a
    // machine-wide redistributable, PATH edits, or a persistent DLL directory.
    QVector<EmbeddedResource> bundleResources(resources.begin(), resources.end());
    bundleResources.append({210, "msvcp140.dll"});
    bundleResources.append({211, "vcruntime140.dll"});
    bundleResources.append({212, "vcruntime140_1.dll"});

    QVector<Payload> payloads;
    payloads.reserve(bundleResources.size());
    for (const EmbeddedResource& resource : bundleResources) {
        const QString fileName = QString::fromLatin1(
            resource.fileName ? resource.fileName : "");
        if (resource.resourceId <= 0 || !isSafeFileName(fileName)) {
            result.error = QStringLiteral("invalid embedded bridge resource specification");
            return result;
        }

        Payload payload;
        payload.fileName = fileName;
        if (!readEmbeddedResource(resource.resourceId, &payload.bytes,
                                  &result.error)) {
            return result;
        }
        payload.sha256 = QCryptographicHash::hash(
            payload.bytes, QCryptographicHash::Sha256);
        payloads.append(std::move(payload));
    }

    std::sort(payloads.begin(), payloads.end(),
              [](const Payload& a, const Payload& b) {
                  return a.fileName < b.fileName;
              });

    QCryptographicHash bundleHash(QCryptographicHash::Sha256);
    bundleHash.addData(QByteArrayLiteral("vitreous-embedded-bridge-v1"));
    for (const Payload& payload : payloads) {
        bundleHash.addData(QByteArray(1, '\0'));
        bundleHash.addData(payload.fileName.toUtf8());
        bundleHash.addData(QByteArray(1, '\0'));
        bundleHash.addData(QByteArray::number(payload.bytes.size()));
        bundleHash.addData(QByteArray(1, '\0'));
        bundleHash.addData(payload.sha256);
    }

    // A deliberate absolute override keeps automated integrity runs and
    // portable deployments out of the interactive user's cache. Relative
    // paths are rejected so the extraction root never depends on cwd.
    const bool portable = Armistice::Runtime::isPortable();
    QString localData = portable
        ? Armistice::Runtime::portableDirectory(QStringLiteral("cache/vitreous"))
        : qEnvironmentVariable("VITREOUS_BRIDGE_CACHE_ROOT").trimmed();
    if (portable && localData.isEmpty()) {
        result.error = Armistice::Runtime::error();
        return result;
    }
    if (!localData.isEmpty() && !QFileInfo(localData).isAbsolute()) {
        result.error = QStringLiteral(
            "VITREOUS_BRIDGE_CACHE_ROOT must be an absolute path");
        return result;
    }
    if (localData.isEmpty()) {
        localData = QStandardPaths::writableLocation(
            QStandardPaths::AppLocalDataLocation);
    } else {
        localData = QDir::cleanPath(localData);
    }
    if (localData.isEmpty()) {
        result.error = QStringLiteral("the per-user local application-data path is unavailable");
        return result;
    }

    const QString relativeBundle = QStringLiteral("cache/vitreous/bridges/v1/%1")
        .arg(QString::fromLatin1(bundleHash.result().toHex()));
    result.directory = portable
        ? Armistice::Runtime::portableDirectory(relativeBundle)
        : QDir(localData).filePath(QStringLiteral("bridges/v1/%1")
            .arg(QString::fromLatin1(bundleHash.result().toHex())));
    if (result.directory.isEmpty()) {
        result.error = Armistice::Runtime::error();
        return result;
    }
    result.directory = QFileInfo(result.directory).absoluteFilePath();
    if (!QDir().mkpath(result.directory)) {
        result.error = QStringLiteral("could not create private bridge directory '%1'")
                           .arg(result.directory);
        return result;
    }

    for (const Payload& payload : payloads) {
        const QString path = portable
            ? Armistice::Runtime::portableFile(relativeBundle + QLatin1Char('/') + payload.fileName)
            : QDir(result.directory).filePath(payload.fileName);
        if (path.isEmpty()) {
            result.error = Armistice::Runtime::error();
            return result;
        }
        if (!materializePayload(path, payload, &result.error)) return result;
        result.files.insert(payload.fileName, QFileInfo(path).absoluteFilePath());
    }

    result.ok = true;
    return result;
}

void* loadLibrarySecure(const QString& absolutePath, QString* error)
{
#ifdef Q_OS_WIN
    const QFileInfo fileInfo(absolutePath);
    if (!fileInfo.isAbsolute() || !fileInfo.isFile()) {
        if (error) {
            *error = QStringLiteral("bridge path is not an existing absolute file: %1")
                         .arg(absolutePath);
        }
        return nullptr;
    }

    const QString nativePath = QDir::toNativeSeparators(
        fileInfo.absoluteFilePath());
    const HMODULE module = LoadLibraryExW(
        reinterpret_cast<LPCWSTR>(nativePath.utf16()), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module && error) {
        *error = QStringLiteral("LoadLibraryExW failed for '%1': %2")
                     .arg(fileInfo.absoluteFilePath(),
                          systemErrorMessage(GetLastError()));
    }
    return module;
#else
    Q_UNUSED(absolutePath);
    if (error) *error = QStringLiteral("embedded bridges are only supported on Windows");
    return nullptr;
#endif
}

}  // namespace VitreousBridge
