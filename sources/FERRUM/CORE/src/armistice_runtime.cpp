#include "armistice/armistice_runtime.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QTemporaryFile>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#ifndef ARMISTICE_PORTABLE_DEFAULT
#define ARMISTICE_PORTABLE_DEFAULT 0
#endif

namespace Armistice::Runtime {
namespace {
struct Context { QString appId, directory, data; bool portable = false; bool valid = false; };
QMutex contextMutex;
std::unique_ptr<const Context> context;
QString diagnostic;

bool redirected(const QString& path)
{
    const QFileInfo info(path);
    if (info.isSymLink() || info.isJunction()) return true;
#ifdef Q_OS_WIN
    const QString native = QDir::toNativeSeparators(path);
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return true;
#endif
    return false;
}

bool plainFile(const QString& path)
{
    const QFileInfo info(path);
    if (redirected(path) || (info.exists() && !info.isFile())) return false;
#ifdef Q_OS_WIN
    if (info.exists()) {
        const QString native = QDir::toNativeSeparators(path);
        HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), FILE_READ_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION metadata = {};
        const bool safe = GetFileInformationByHandle(file, &metadata)
            && metadata.nNumberOfLinks == 1
            && !(metadata.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
        CloseHandle(file);
        if (!safe) return false;
    }
#endif
    return true;
}

QString absoluteDirectory(const QString& path)
{
    if (path.isEmpty() || !QDir::isAbsolutePath(path)) return {};
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    const bool driveRoot = clean.size() >= 3 && clean[0].isLetter()
        && clean[1] == ':' && clean[2] == '/';
    const bool uncRoot = clean.startsWith(QStringLiteral("//"))
        && clean.mid(2).split('/', Qt::SkipEmptyParts).size() >= 2;
    if (!driveRoot && !uncRoot) return {};
#endif
    const QFileInfo info(clean);
    return info.isDir() && !redirected(clean) ? clean : QString();
}

bool safeRelative(const QString& value)
{
    const QString path = QDir::fromNativeSeparators(value);
    if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(':')
        || path.contains(QChar('\0'))) return false;
    for (const QString& part : path.split('/', Qt::KeepEmptyParts))
        if (part.isEmpty() || part == "." || part == ".." || part.endsWith('.')
            || part.endsWith(' ') || part.contains(QRegularExpression("[<>\"|?*]"))) return false;
    return true;
}

QString ensureDirectory(const QString& anchor, const QString& relative)
{
    if (absoluteDirectory(anchor).isEmpty() || !safeRelative(relative)) return {};
    QString current = anchor;
    for (const QString& part : QDir::fromNativeSeparators(relative).split('/')) {
        current = QDir(current).filePath(part);
        if (redirected(current)) return {};
        if (!QFileInfo::exists(current) && !QDir().mkdir(current)) return {};
        const QFileInfo info(current);
        if (!info.isDir() || redirected(current)) return {};
        const QString actual = info.canonicalFilePath();
        const QString base = QFileInfo(anchor).canonicalFilePath();
        if (base.isEmpty() || !actual.startsWith(base + '/', Qt::CaseInsensitive)) return {};
    }
    QTemporaryFile probe(QDir(current).filePath(QStringLiteral(".runtime_write_XXXXXX")));
    if (!probe.open()) return {};
    return current;
}

void ensureContext()
{
    if (context) return;
    Context initial;
    initial.appId = QCoreApplication::applicationName();
    if (initial.appId.isEmpty()) initial.appId = QStringLiteral("armistice");
    initial.directory = absoluteDirectory(QCoreApplication::applicationDirPath());
    initial.portable = defaultPortable();
    initial.valid = !initial.directory.isEmpty();
    if (initial.portable && initial.valid) {
        initial.data = ensureDirectory(initial.directory, QStringLiteral("data"));
        initial.valid = !initial.data.isEmpty();
    }
    if (!initial.valid)
        diagnostic = QStringLiteral("Cannot create portable application data beside this executable. "
                                    "Extract the complete app to a writable folder without redirected data directories.");
    context = std::make_unique<const Context>(std::move(initial));
}
} // namespace

bool defaultPortable() { return bool(ARMISTICE_PORTABLE_DEFAULT); }

bool initialize(const QString& appId, const QString& directory, const bool portable)
{
    const QMutexLocker lock(&contextMutex);
    const QString resolved = absoluteDirectory(directory.isEmpty()
        ? QCoreApplication::applicationDirPath() : directory);
    if (context) {
        if (context->appId == appId && context->directory == resolved && context->portable == portable)
            return context->valid;
        diagnostic = QStringLiteral("Application runtime was already initialized with a different identity or location.");
        return false;
    }
    Context initial;
    initial.appId = appId;
    initial.directory = resolved;
    initial.portable = portable;
    initial.valid = !appId.trimmed().isEmpty() && !resolved.isEmpty();
    if (portable && initial.valid) {
        initial.data = ensureDirectory(resolved, QStringLiteral("data"));
        initial.valid = !initial.data.isEmpty();
    }
    if (!initial.valid)
        diagnostic = QStringLiteral("Cannot initialize application-owned state. Extract the app into a writable "
                                    "folder and remove links or redirections inside its data directory.");
    context = std::make_unique<const Context>(std::move(initial));
    return context->valid;
}

bool isPortable() { const QMutexLocker lock(&contextMutex); ensureContext(); return context->portable; }
bool isValid() { const QMutexLocker lock(&contextMutex); ensureContext(); return context->valid; }
QString error() { const QMutexLocker lock(&contextMutex); return diagnostic; }
QString applicationDirectory() { const QMutexLocker lock(&contextMutex); ensureContext(); return context->directory; }
QString applicationId() { const QMutexLocker lock(&contextMutex); ensureContext(); return context->appId; }

QString portableDirectory(const QString& relative)
{
    const QMutexLocker lock(&contextMutex);
    ensureContext();
    if (!context->portable || !context->valid) return {};
    const QString result = ensureDirectory(context->directory, QStringLiteral("data/") + relative);
    if (result.isEmpty())
        diagnostic = QStringLiteral("Portable application data is unsafe or unwritable: %1. "
                                    "Choose a writable extracted app folder; Windows profile storage will not be used.").arg(relative);
    return result;
}

QString portableFile(const QString& relative)
{
    if (!safeRelative(relative)) return {};
    const QString normalized = QDir::fromNativeSeparators(relative);
    const int split = normalized.lastIndexOf('/');
    const QString parent = split < 0 ? QStringLiteral("files") : normalized.left(split);
    const QString leaf = split < 0 ? normalized : normalized.mid(split + 1);
    const QString directory = portableDirectory(parent);
    if (directory.isEmpty()) return {};
    const QString result = QDir(directory).filePath(leaf);
    return plainFile(result) ? result : QString();
}

std::unique_ptr<QSettings> settings(const QString& organization, const QString& application,
                                   const QSettings::Format format, const QSettings::Scope scope)
{
    if (!isPortable()) return std::make_unique<QSettings>(format, scope, organization, application);
    const QString directory = portableDirectory(QStringLiteral("settings"));
    if (directory.isEmpty()) return {};
    QByteArray identity = organization.toUtf8(); identity.append('\0'); identity.append(application.toUtf8());
    const QString digest = QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
    QString label = application.toLower();
    label.replace(QRegularExpression(QStringLiteral("[^a-z0-9_-]")), QStringLiteral("_"));
    label = label.left(48);
    const QString file = portableFile(QStringLiteral("settings/") + label + '_' + digest.left(16) + QStringLiteral(".ini"));
    if (file.isEmpty()) return {};
    auto result = std::make_unique<QSettings>(file, QSettings::IniFormat);
    result->setFallbacksEnabled(false);
    return result;
}
} // namespace Armistice::Runtime
