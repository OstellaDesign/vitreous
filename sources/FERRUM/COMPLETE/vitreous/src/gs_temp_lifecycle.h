/*
 * GS TEMP LIFECYCLE -- crash-safe ownership and conservative scavenging.
 *
 * Current outputs encode the owner PID and process-creation token. Startup
 * removes them only when that exact owner is proven dead. Legacy unowned
 * names are removed only after a seven-day grace period.
 */
#pragma once

#include <QString>

namespace VitreousGsTemp {

struct ScavengeResult {
    int removed = 0;
    int preservedLive = 0;
    int preservedUnknown = 0;
    int preservedRecentLegacy = 0;
    int failures = 0;
};

// QTemporaryFile template for the current process. An empty directory uses
// the platform temp directory.
QString processOwnedTemplate(const QString& directory = {});

// Scavenge only Vitreous PS conversion files in `directory`. An empty
// directory uses the platform temp directory.
ScavengeResult scavengeOrphans(const QString& directory = {});

}  // namespace VitreousGsTemp
