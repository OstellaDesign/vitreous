/* Explicit, application-owned runtime state for standalone portable builds.
 * Standard builds retain their existing QSettings identities and path policy.
 */
#pragma once
#include <QSettings>
#include <QString>
#include <memory>

namespace Armistice::Runtime {
bool defaultPortable();
/* Call after QCoreApplication exists and before settings/cache/IPC use.
 * Reinitialization with a different identity or directory is rejected.
 */
bool initialize(const QString& appId, const QString& applicationDirectory = {},
                bool portable = defaultPortable());
bool isPortable();
bool isValid();
QString error();
QString applicationDirectory();
QString applicationId();
/* Portable-only, confined directory beneath executable-relative data/.
 * Returns empty on unsafe/unwritable paths; never selects a profile fallback.
 */
QString portableDirectory(const QString& relative);
/* Prospective portable file with validated parent and no existing redirection. */
QString portableFile(const QString& relative);
std::unique_ptr<QSettings> settings(const QString& organization,
                                   const QString& application,
                                   QSettings::Format format = QSettings::defaultFormat(),
                                   QSettings::Scope scope = QSettings::UserScope);
} // namespace Armistice::Runtime
