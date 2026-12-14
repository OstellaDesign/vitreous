/*
 * ARMISTICE LIFECYCLE -- Single-instance, session state, crash detection.
 *
 * Usage:
 *   if (!Armistice::Lifecycle::acquireInstance("ANANKE"))
 *       return 0;  // another instance is already running
 *
 *   // On startup:
 *   if (Lifecycle::wasAbnormalShutdown("ANANKE"))
 *       auto state = Lifecycle::restoreSession("ANANKE");
 *
 *   // On clean exit:
 *   Lifecycle::saveSession("ANANKE", myState);
 *   Lifecycle::markCleanShutdown("ANANKE");
 *
 * AUTHOR: Star Seeker
 */

#ifndef ARMISTICE_LIFECYCLE_H
#define ARMISTICE_LIFECYCLE_H

#include <QString>
#include <QJsonObject>

namespace Armistice {

class Lifecycle {
public:
    // Acquire a named gate. Returns false if another instance holds it or
    // Windows cannot create the gate. Repeated acquisition of an app ID in this
    // process is idempotent; different IDs retain independent ownership.
    // The OS releases the gate automatically when the process exits.
    static bool acquireInstance(const QString& appId);

    // Session state persistence (JSON blob, stored in .GNOSIS/{appId}/)
    static void saveSession(const QString& appId, const QJsonObject& state);
    static QJsonObject restoreSession(const QString& appId);

    // Crash detection: a sentinel file is created on startup, deleted on clean exit.
    // After successful acquisition, returns the sentinel state captured BEFORE
    // this process created its marker. Before acquisition, checks disk directly;
    // acquire first to exclude a currently running instance from that inference.
    static bool wasAbnormalShutdown(const QString& appId);
    // Cleans only an ID acquired successfully by this process. Repeated calls
    // and calls from a losing contender do nothing.
    static void markCleanShutdown(const QString& appId);

    // Called automatically by acquireInstance — creates sentinel.
    // App should call markCleanShutdown on clean exit.

private:
    static QString gnosisDir(const QString& appId);
    static QString sessionFile(const QString& appId);
    static QString sentinelFile(const QString& appId);
};

}  // namespace Armistice

#endif
