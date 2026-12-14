/*
 * Runtime corpus discovery and writable application-state locations.
 * Corpus paths stay empty when an explicit ARMISTICE_ROOT is invalid.
 */
#pragma once
#include <QString>
namespace Armistice::Paths {
enum class RootSource { ExplicitEnvironment, ExecutableAncestor, Canonical, Unavailable };
struct RootResolution {
    QString root;
    RootSource source = RootSource::Unavailable;
    QString diagnostic;
};
/* Deterministic discovery seam. An explicit empty candidate is still an override. */
RootResolution resolveRoot(bool hasExplicitOverride,
                           const QString& explicitCandidate,
                           const QString& applicationDirectory,
                           const QString& canonicalFallback);
RootResolution rootResolution();
QString armisticeRoot();
/* Relative paths cannot escape their selected root; empty roots stay empty. */
QString projectPath(const QString& relative);
QString statePath(const QString& relative);
QString exportPath(const QString& relative);
QString codexRoot();
QString artifactsRoot();
QString macrocosmRoot();
QString microcosmRoot();
QString systemRoot();
/* perUserBase is an absolute application-owned directory, e.g. AppData/ARMISTICE. */
QString resolveStateRoot(const RootResolution& root, const QString& perUserBase);
QString gnosisRoot();
QString gnosisLlm();
QString appStateDirectory(const QString& appId);
/* Export producers use this; corpus readers use artifactsRoot(). */
QString exportRoot();
}  // namespace Armistice::Paths
