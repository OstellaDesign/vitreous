/*
 * EMBEDDED BRIDGE LOADER -- verified extraction and scoped DLL loading.
 *
 * Embedded bridge bundles are materialized beneath the current user's local
 * application-data directory as bridges/v1/<content-sha256>/. Every file is
 * atomically replaced when absent or stale and hash-verified before loading.
 * Each bundle includes the embedded MSVC runtime dependencies; the external
 * delivery remains one executable even on machines without a VC redist.
 */
#pragma once

#include <QHash>
#include <QString>

#include <initializer_list>

namespace VitreousBridge {

struct EmbeddedResource {
    int resourceId = 0;
    const char* fileName = nullptr;
};

struct ExtractedBundle {
    bool ok = false;
    QString directory;
    QHash<QString, QString> files;
    QString error;

    explicit operator bool() const noexcept { return ok; }
    QString path(const char* fileName) const;
};

ExtractedBundle extractBundle(
    std::initializer_list<EmbeddedResource> resources);

// Returns an HMODULE as an opaque pointer. The caller owns it and must release
// it with FreeLibrary. Only the loaded DLL's directory and Windows' safe
// default directories participate in dependency resolution.
void* loadLibrarySecure(const QString& absolutePath, QString* error = nullptr);

}  // namespace VitreousBridge
