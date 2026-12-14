#include "armistice/armistice_runtime.h"
#include "armistice/armistice_paths.h"
#include "armistice/armistice_logging.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <cstdio>
#include <cstring>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <winioctl.h>
#endif

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #test); return 1; } } while (0)

int scenario(const QString& mode, const QString& root)
{
    using namespace Armistice;
    if (mode == "blocked") {
        CHECK(!Runtime::initialize(QStringLiteral("probe"), root, true));
        CHECK(Runtime::isPortable() && !Runtime::isValid());
        CHECK(!Runtime::error().isEmpty());
        CHECK(Runtime::portableDirectory(QStringLiteral("cache")).isEmpty());
        CHECK(!Runtime::settings(QStringLiteral("Armistice"), QStringLiteral("probe")));
        CHECK(Paths::gnosisRoot().isEmpty() && Paths::exportRoot().isEmpty());
        Logger::init(QStringLiteral("BLOCKED_RUNTIME_FIXTURE"));
        CHECK(Logger::logPath().isEmpty());
        Logger::shutdown();
        return 0;
    }
    if (mode == "standard") {
        CHECK(Runtime::initialize(QStringLiteral("probe"), root, false));
        CHECK(!Runtime::isPortable() && Runtime::isValid());
        CHECK(Runtime::portableDirectory(QStringLiteral("cache")).isEmpty());
        const QString ownedSettings = QDir(root).filePath(QStringLiteral("owned_standard_settings"));
        CHECK(QDir().mkpath(ownedSettings));
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, ownedSettings);
        auto settings = Runtime::settings(QStringLiteral("RuntimeFixture"), QStringLiteral("probe"),
                                          QSettings::IniFormat);
        CHECK(settings && settings->format() == QSettings::IniFormat);
        CHECK(settings->scope() == QSettings::UserScope && settings->fallbacksEnabled());
        CHECK(settings->organizationName() == QStringLiteral("RuntimeFixture"));
        CHECK(settings->applicationName() == QStringLiteral("probe"));
        CHECK(settings->fileName().startsWith(ownedSettings + '/'));
        settings->setValue(QStringLiteral("standard"), 7);
        settings->sync();
        CHECK(settings->status() == QSettings::NoError);
        CHECK(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("data"))));
        return 0;
    }
    CHECK(Runtime::initialize(QStringLiteral("probe"), root, true));
    CHECK(Runtime::isPortable() && Runtime::isValid());
    CHECK(Runtime::initialize(QStringLiteral("probe"), root, true));
    CHECK(!Runtime::initialize(QStringLiteral("different"), root, true));
    CHECK(Runtime::applicationId() == QStringLiteral("probe"));
    const QString settingsDirectory = Runtime::portableDirectory(QStringLiteral("settings"));
    CHECK(settingsDirectory == QDir(root).filePath(QStringLiteral("data/settings")));
    for (const QString& invalid : {QStringLiteral("../outside"), QStringLiteral("C:/outside"),
                                   QStringLiteral("a//b"), QStringLiteral("a:ads"), QStringLiteral("x/..")})
        CHECK(Runtime::portableDirectory(invalid).isEmpty());
    auto settings = Runtime::settings(QStringLiteral("Armistice"), QStringLiteral("probe"));
    CHECK(settings && settings->format() == QSettings::IniFormat && !settings->fallbacksEnabled());
    CHECK(settings->fileName().startsWith(settingsDirectory + '/'));
    if (mode == "moved") {
        CHECK(settings->value(QStringLiteral("geometry")).toByteArray() == QByteArray("portable-geometry"));
        CHECK(settings->value(QStringLiteral("unicode")).toString() == QString::fromUtf8("\xce\xa9 value"));
    } else {
        settings->setValue(QStringLiteral("geometry"), QByteArray("portable-geometry"));
        settings->setValue(QStringLiteral("unicode"), QString::fromUtf8("\xce\xa9 value"));
        settings->setValue(QStringLiteral("root"), root);
        settings->sync();
        CHECK(settings->status() == QSettings::NoError);
    }
    CHECK(Paths::gnosisRoot() == QDir(root).filePath(QStringLiteral("data/state")));
    CHECK(Paths::exportRoot() == QDir(root).filePath(QStringLiteral("data/exports")));
    CHECK(Paths::appStateDirectory(QStringLiteral("probe"))
          == QDir(root).filePath(QStringLiteral("data/state/PROBE")));
    CHECK(Paths::armisticeRoot().isEmpty() && Paths::codexRoot().isEmpty());
    CHECK(Paths::projectPath(QStringLiteral("CODEX/Translexicon.txt")).isEmpty());
    CHECK(Runtime::portableDirectory(QStringLiteral("cache/bridges"))
          == QDir(root).filePath(QStringLiteral("data/cache/bridges")));
    Logger::init(QStringLiteral("PORTABLE_RUNTIME_FIXTURE"));
    const QString managedLog = Runtime::portableFile(QStringLiteral("logs/grimoire.log"));
    CHECK(!managedLog.isEmpty() && Logger::logPath() == managedLog);
    Logger::error(QStringLiteral("owned portable default marker"));
    Logger::shutdown();
    CHECK(QFileInfo::exists(managedLog));
    const QString explicitLogs = QDir(root).filePath(QString::fromUtf8("selected logs \xce\xa9"));
    Logger::init(QStringLiteral("EXPLICIT_RUNTIME_FIXTURE"), explicitLogs);
    CHECK(Logger::logPath() == QDir(explicitLogs).filePath(QStringLiteral("grimoire.log")));
    Logger::error(QStringLiteral("owned explicit destination marker"));
    Logger::shutdown();
    CHECK(QFileInfo::exists(QDir(explicitLogs).filePath(QStringLiteral("grimoire.log"))));
    return 0;
}

bool runScenario(const QString& mode, const QString& root)
{
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    // This deliberately points at a different corpus. PUBLIC_SAMPLE runtime
    // must ignore it without loading or writing any of its data.
    environment.insert(QStringLiteral("ARMISTICE_ROOT"), QDir(root).filePath(QStringLiteral("private_corpus")));
    process.setProcessEnvironment(environment);
    process.setProgram(QCoreApplication::applicationFilePath());
    process.setArguments({QStringLiteral("--scenario"), mode, root});
    process.setProcessChannelMode(QProcess::ForwardedChannels);
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
        arguments->flags |= CREATE_NO_WINDOW;
        arguments->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
        arguments->startupInfo->wShowWindow = SW_HIDE;
    });
#endif
    process.start();
    if (!process.waitForStarted(5000)) return false;
    if (!process.waitForFinished(10000)) { process.kill(); process.waitForFinished(5000); return false; }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

#ifdef Q_OS_WIN
bool makeJunction(const QString& link, const QString& target)
{
    const QString nativeLink = QDir::toNativeSeparators(link);
    if (!CreateDirectoryW(reinterpret_cast<LPCWSTR>(nativeLink.utf16()), nullptr)) return false;
    HANDLE directory = CreateFileW(reinterpret_cast<LPCWSTR>(nativeLink.utf16()), GENERIC_WRITE, 0,
                                   nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (directory == INVALID_HANDLE_VALUE) { RemoveDirectoryW(reinterpret_cast<LPCWSTR>(nativeLink.utf16())); return false; }
    struct MountPoint { DWORD tag; WORD dataLength; WORD reserved; WORD substituteOffset;
        WORD substituteLength; WORD printOffset; WORD printLength; WCHAR path[4096]; } buffer = {};
    const QString printable = QDir::toNativeSeparators(target);
    const QString substitute = QStringLiteral("\\??\\") + printable;
    buffer.tag = IO_REPARSE_TAG_MOUNT_POINT;
    buffer.substituteLength = WORD(substitute.size() * sizeof(WCHAR));
    buffer.printOffset = WORD(buffer.substituteLength + sizeof(WCHAR));
    buffer.printLength = WORD(printable.size() * sizeof(WCHAR));
    memcpy(buffer.path, substitute.utf16(), buffer.substituteLength);
    memcpy(reinterpret_cast<char*>(buffer.path) + buffer.printOffset, printable.utf16(), buffer.printLength);
    buffer.dataLength = WORD(8 + buffer.printOffset + buffer.printLength + sizeof(WCHAR));
    DWORD returned = 0;
    const bool ok = DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT, &buffer,
                                    DWORD(buffer.dataLength + 8), nullptr, 0, &returned, nullptr);
    CloseHandle(directory);
    if (!ok) RemoveDirectoryW(reinterpret_cast<LPCWSTR>(nativeLink.utf16()));
    return ok;
}
#endif

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    if (arguments.size() == 4 && arguments[1] == QStringLiteral("--scenario"))
        return scenario(arguments[2], arguments[3]);
    QTemporaryDir temporary;
    CHECK(temporary.isValid());
    const QString first = QDir(temporary.path()).filePath(QString::fromUtf8("portable \xce\xa9 first"));
    const QString second = QDir(temporary.path()).filePath(QStringLiteral("portable second"));
    const QString moved = QDir(temporary.path()).filePath(QStringLiteral("moved copy"));
    const QString blocked = QDir(temporary.path()).filePath(QStringLiteral("blocked"));
    const QString standard = QDir(temporary.path()).filePath(QStringLiteral("standard"));
    for (const QString& root : {first, second, moved, blocked, standard}) CHECK(QDir().mkpath(root));
    CHECK(runScenario(QStringLiteral("portable"), first));
    CHECK(runScenario(QStringLiteral("portable"), second));
    CHECK(QDir().mkpath(QDir(moved).filePath(QStringLiteral("data/settings"))));
    for (const QString& file : QDir(first + "/data/settings").entryList(QDir::Files))
        CHECK(QFile::copy(first + "/data/settings/" + file, moved + "/data/settings/" + file));
    CHECK(runScenario(QStringLiteral("moved"), moved));
    QFile obstruction(blocked + "/data");
    CHECK(obstruction.open(QIODevice::WriteOnly) && obstruction.write("owned obstruction") > 0);
    obstruction.close();
    CHECK(runScenario(QStringLiteral("blocked"), blocked));
    CHECK(runScenario(QStringLiteral("standard"), standard));
#ifdef Q_OS_WIN
    const QString redirectedRoot = QDir(temporary.path()).filePath(QStringLiteral("redirected"));
    const QString outside = QDir(temporary.path()).filePath(QStringLiteral("outside"));
    CHECK(QDir().mkpath(redirectedRoot) && QDir().mkpath(outside));
    const QString junction = redirectedRoot + "/data";
    CHECK(makeJunction(junction, outside));
    const bool refused = runScenario(QStringLiteral("blocked"), redirectedRoot);
    const QString nativeJunction = QDir::toNativeSeparators(junction);
    const bool removed = RemoveDirectoryW(reinterpret_cast<LPCWSTR>(nativeJunction.utf16()));
    CHECK(refused && removed && QDir(outside).isEmpty());
#endif
    std::puts("PASS: portable settings, state/export isolation, moved copies, Unicode, blocked data, standard settings and redirection refusal");
    return 0;
}
