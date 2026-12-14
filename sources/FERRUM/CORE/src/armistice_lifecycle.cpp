/*
 * ARMISTICE LIFECYCLE -- Implementation
 * AUTHOR: Star Seeker
 */

#include "armistice/armistice_lifecycle.h"
#include "armistice/armistice_paths.h"   // Paths::gnosisRoot()
#include "armistice/armistice_persistence.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <map>
#include <memory>
#include <mutex>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace Armistice {

namespace {
#ifdef Q_OS_WIN
struct CloseGate {
    void operator()(void* handle) const {
        if (handle) CloseHandle(handle);
    }
};
#endif
struct InstanceState {
    bool previousAbnormalShutdown = false;
#ifdef Q_OS_WIN
    std::unique_ptr<void, CloseGate> gate;
#endif
};

// Each successful acquisition owns exactly one gate and the pre-launch
// sentinel snapshot. Repeated calls must neither replace that handle nor
// re-read the sentinel this process just created.
std::mutex s_instancesMutex;
std::map<QString, InstanceState> s_instances;
}

QString Lifecycle::gnosisDir(const QString& appId) {
    const QString root = Paths::gnosisRoot();
    return root.isEmpty() ? QString() : root + "/" + appId.toUpper();
}

QString Lifecycle::sessionFile(const QString& appId) {
    const QString directory = gnosisDir(appId);
    return directory.isEmpty() ? QString() : directory + "/session_state.json";
}

QString Lifecycle::sentinelFile(const QString& appId) {
    const QString directory = gnosisDir(appId);
    return directory.isEmpty() ? QString() : directory + "/.running";
}

bool Lifecycle::acquireInstance(const QString& appId)
{
    const QString key = appId.toUpper();
    std::unique_lock<std::mutex> lock(s_instancesMutex);
    if (s_instances.find(key) != s_instances.end()) return true;

    InstanceState state;
#ifdef Q_OS_WIN
    // Object existence is the single-instance protocol, not thread ownership.
    // Keeping the handle alive is sufficient; FALSE avoids a thread-affine
    // ReleaseMutex requirement when clean shutdown arrives on another thread.
    const QString mutexName = "Global\\Armistice_" + key;
    state.gate.reset(CreateMutexW(nullptr, FALSE, mutexName.toStdWString().c_str()));
    const DWORD gateError = GetLastError();
    if (!state.gate) {
        lock.unlock();
        qWarning("Lifecycle: could not acquire instance gate '%s' (Windows error %lu)",
                 qUtf8Printable(mutexName), static_cast<unsigned long>(gateError));
        return false;
    }
    if (gateError == ERROR_ALREADY_EXISTS) return false;
#endif

    // Snapshot only after winning the gate, before writing our own sentinel.
    // A failed contender must not acquire cleanup rights or alter evidence.
    state.previousAbnormalShutdown = QFile::exists(sentinelFile(key));
    s_instances.emplace(key, std::move(state));

    // Create the current-run marker. Its failure does not change the captured
    // previous-run state, but may prevent crash detection on the next launch.
    // Keep the acquired gate and warn rather than silently losing that signal.
    QDir().mkpath(gnosisDir(appId));
    QFile sentinel(sentinelFile(appId));
    if (!sentinel.open(QIODevice::WriteOnly)) {
        lock.unlock();
        qWarning("Lifecycle: could not open sentinel '%s' — future crash detection may be unavailable",
                 qUtf8Printable(sentinel.fileName()));
        return true;
    }
    const QByteArray marker = QByteArrayLiteral("running");
    if (sentinel.write(marker) != marker.size() || !sentinel.flush()) {
        const QString error = sentinel.errorString();
        sentinel.close();
        lock.unlock();
        qWarning("Lifecycle: could not write sentinel '%s': %s — future crash detection may be unavailable",
                 qUtf8Printable(sentinel.fileName()), qUtf8Printable(error));
        return true;
    }
    sentinel.close();

    return true;
}

void Lifecycle::saveSession(const QString& appId, const QJsonObject& state)
{
    QDir().mkpath(gnosisDir(appId));
    /* QSaveFile keeps the last valid session intact until the replacement is
       fully written and committed atomically. Delete-live-then-rename creates
       a crash window in exactly the recovery path this file exists to serve. */
    const QString path = sessionFile(appId);
    const QByteArray bytes = QJsonDocument(state).toJson(QJsonDocument::Compact);
    const AtomicWriteResult result = writeFileAtomically(path, bytes);
    if (!result) {
        qWarning("Lifecycle: could not save session '%s': %s",
                 qUtf8Printable(path), qUtf8Printable(result.error));
    }
}

QJsonObject Lifecycle::restoreSession(const QString& appId)
{
    QFile f(sessionFile(appId));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool Lifecycle::wasAbnormalShutdown(const QString& appId)
{
    std::lock_guard<std::mutex> lock(s_instancesMutex);
    const auto owned = s_instances.find(appId.toUpper());
    if (owned != s_instances.end()) return owned->second.previousAbnormalShutdown;
    return QFile::exists(sentinelFile(appId));
}

void Lifecycle::markCleanShutdown(const QString& appId)
{
    std::lock_guard<std::mutex> lock(s_instancesMutex);
    const auto owned = s_instances.find(appId.toUpper());
    if (owned == s_instances.end()) return;
    // Remove our sentinel while still holding the gate. The next process can
    // acquire only after cleanup; a losing/repeated cleanup is a no-op.
    QFile::remove(sentinelFile(appId));
    s_instances.erase(owned);
}

}  // namespace Armistice
