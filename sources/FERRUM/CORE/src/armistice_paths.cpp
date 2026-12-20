#include "armistice/armistice_paths.h"
#include "armistice/armistice_runtime.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryFile>
#include <QDebug>

#ifndef ARMISTICE_CANONICAL_PATH_FALLBACK
#define ARMISTICE_CANONICAL_PATH_FALLBACK 1
#endif

namespace Armistice::Paths {
namespace {
QString normalizedAbsolute(const QString& raw)
{
    const QString path = QDir::fromNativeSeparators(raw.trimmed());
    if (path.isEmpty() || !QDir::isAbsolutePath(path)) return {};
#ifdef Q_OS_WIN
    const bool driveRoot = path.size() >= 3 && path.at(0).isLetter()
        && path.at(1) == QChar(':') && path.at(2) == QChar('/');
    const bool uncRoot = path.startsWith(QStringLiteral("//"))
        && path.split(QChar('/'), Qt::SkipEmptyParts).size() >= 2;
    if (!driveRoot && !uncRoot) return {};
#endif
    return QDir::cleanPath(path);
}

QString validCorpus(const QString& candidate)
{
    const QString root = normalizedAbsolute(candidate);
    if (root.isEmpty() || !QFileInfo(root).isDir()) return {};
    const QDir directory(root);
    for (const QString& pillar : {QStringLiteral("ANIMA"), QStringLiteral("FERRUM"),
                                  QStringLiteral("CODEX")}) {
        if (!QFileInfo(directory.filePath(pillar)).isDir()) return {};
    }
    return root;
}

QString corpusChild(const QString& suffix)
{
    const QString root = armisticeRoot();
    return root.isEmpty() ? QString() : QDir(root).filePath(suffix);
}

void warnOnce(const QString& diagnostic)
{
    if (diagnostic.isEmpty()) return;
    static QMutex mutex;
    static QString lastDiagnostic;
    const QMutexLocker lock(&mutex);
    if (diagnostic == lastDiagnostic) return;
    lastDiagnostic = diagnostic;
    qWarning().noquote() << "ARMISTICE paths:" << diagnostic;
}

QString perUserBase()
{
    QString base = normalizedAbsolute(
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
    if (!base.isEmpty()) return QDir(base).filePath(QStringLiteral("ARMISTICE"));
    base = normalizedAbsolute(QDir::homePath());
    if (!base.isEmpty()) return QDir(base).filePath(QStringLiteral(".armistice"));
    warnOnce(QStringLiteral("No absolute per-user data directory is available. "
                            "Restore the user profile before starting this application."));
    return {};
}

bool writableDirectory(const QString& path)
{
    if (path.isEmpty() || !QDir().mkpath(path)) return false;
    QTemporaryFile probe(QDir(path).filePath(QStringLiteral(".armistice_write_XXXXXX")));
    return probe.open();
}

QString writableChoice(const QString& corpusCandidate, const QString& fallback,
                       const QString& purpose)
{
    if (!corpusCandidate.isEmpty() && writableDirectory(corpusCandidate))
        return corpusCandidate;
    if (writableDirectory(fallback)) return fallback;
    warnOnce(QStringLiteral("Cannot write %1 directory %2. Check user-profile permissions "
                            "or choose a writable ARMISTICE_ROOT.")
                 .arg(purpose, fallback));
    /* Never return cwd or a drive-root-relative path after a write failure.
       Callers will receive an ordinary permission error at this absolute path. */
    return fallback;
}
}  // namespace

RootResolution resolveRoot(const bool hasExplicitOverride,
                           const QString& explicitCandidate,
                           const QString& applicationDirectory,
                           const QString& canonicalFallback)
{
    if (hasExplicitOverride) {
        const QString root = validCorpus(explicitCandidate);
        if (!root.isEmpty()) return {root, RootSource::ExplicitEnvironment, {}};
        return {{}, RootSource::Unavailable,
                QStringLiteral("ARMISTICE_ROOT is invalid: \"%1\". Set it to an absolute "
                               "directory containing ANIMA, FERRUM, and CODEX, or unset it "
                               "to allow executable-relative discovery. No other corpus was selected.")
                    .arg(explicitCandidate)};
    }

    QString ancestor = normalizedAbsolute(applicationDirectory);
    while (!ancestor.isEmpty()) {
        const QString root = validCorpus(ancestor);
        if (!root.isEmpty()) return {root, RootSource::ExecutableAncestor, {}};
        QDir directory(ancestor);
        if (!directory.cdUp()) break;
        const QString parent = QDir::cleanPath(directory.absolutePath());
        if (parent == ancestor) break;
        ancestor = parent;
    }

    const QString fallback = validCorpus(canonicalFallback);
    if (!fallback.isEmpty()) return {fallback, RootSource::Canonical, {}};
    const QString searched = canonicalFallback.isEmpty()
        ? QStringLiteral("No ARMISTICE corpus was found beside this executable. ")
        : QStringLiteral("No ARMISTICE corpus was found beside this executable or at \"%1\". ")
              .arg(canonicalFallback);
    return {{}, RootSource::Unavailable,
            searched + QStringLiteral("Set ARMISTICE_ROOT to an absolute directory containing ANIMA, FERRUM, "
                           "and CODEX. Application state will use the per-user data directory.")
            };
}

RootResolution rootResolution()
{
#if defined(ARMISTICE_PUBLIC_SAMPLE) && ARMISTICE_PUBLIC_SAMPLE
    // Public candidates never discover a private corpus merely because they
    // run inside an ARMISTICE checkout or inherit its environment.
    return {{}, RootSource::Unavailable, {}};
#else
    if (Runtime::isPortable()) return {{}, RootSource::Unavailable, {}};
    const RootResolution result = resolveRoot(
        qEnvironmentVariableIsSet("ARMISTICE_ROOT"), qEnvironmentVariable("ARMISTICE_ROOT"),
        QCoreApplication::applicationDirPath(),
#if ARMISTICE_CANONICAL_PATH_FALLBACK
        QStringLiteral("C:/ARMISTICE")
#else
        QString()
#endif
    );
    if (result.root.isEmpty()) warnOnce(result.diagnostic);
    return result;
#endif
}

QString armisticeRoot() { return rootResolution().root; }

static QString relativeChild(const QString& base, const QString& relative)
{
    const QString suffix = QDir::fromNativeSeparators(relative);
    const QStringList parts = suffix.split(QChar('/'), Qt::KeepEmptyParts);
    if (base.isEmpty() || suffix.isEmpty() || QDir::isAbsolutePath(suffix)
        || suffix.contains(QChar(':')) || suffix.contains(QChar('\0'))
        || parts.contains(QString()) || parts.contains(QStringLiteral("."))
        || parts.contains(QStringLiteral(".."))) return {};
    return QDir(base).filePath(suffix);
}

QString projectPath(const QString& relative) { return relativeChild(armisticeRoot(), relative); }
QString statePath(const QString& relative) { return relativeChild(gnosisRoot(), relative); }
QString exportPath(const QString& relative) { return relativeChild(exportRoot(), relative); }
QString codexRoot() { return corpusChild(QStringLiteral("CODEX")); }
QString artifactsRoot() { return corpusChild(QStringLiteral("CODEX/ARTIFACTS")); }
QString macrocosmRoot() { return corpusChild(QStringLiteral("CODEX/ARTIFACTS/MACROCOSM")); }
QString microcosmRoot() { return corpusChild(QStringLiteral("CODEX/ARTIFACTS/MICROCOSM")); }
QString systemRoot() { return corpusChild(QStringLiteral("CODEX/ARTIFACTS/_SYSTEM")); }

QString resolveStateRoot(const RootResolution& root, const QString& userBase)
{
    const QString base = normalizedAbsolute(userBase);
    if (base.isEmpty()) {
        warnOnce(QStringLiteral("Application state requires an absolute per-user data directory."));
        return {};
    }
    const QString corpus = root.root.isEmpty() ? QString()
        : QDir(root.root).filePath(QStringLiteral("CODEX/ARTIFACTS/_SYSTEM/.GNOSIS"));
    return writableChoice(corpus, QDir(base).filePath(QStringLiteral(".GNOSIS")),
                          QStringLiteral("application state"));
}

QString gnosisRoot()
{
    if (Runtime::isPortable()) return Runtime::portableDirectory(QStringLiteral("state"));
    static const QString root = resolveStateRoot(rootResolution(), perUserBase());
    return root;
}
QString gnosisLlm()
{
    const QString root = gnosisRoot();
    return root.isEmpty() ? QString() : QDir(root).filePath(QStringLiteral(".LLM"));
}
QString appStateDirectory(const QString& appId)
{
    const QString name = appId.trimmed().toUpper();
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..")
        || name.contains(QChar('/')) || name.contains(QChar('\\'))
        || name.contains(QChar(':'))) {
        warnOnce(QStringLiteral("Application state ID must be a single directory name."));
        return {};
    }
    const QString root = gnosisRoot();
    return root.isEmpty() ? QString() : QDir(root).filePath(name);
}

QString exportRoot()
{
    if (Runtime::isPortable()) return Runtime::portableDirectory(QStringLiteral("exports"));
    const QString base = perUserBase();
    if (base.isEmpty()) return {};
    return writableChoice(artifactsRoot(),
                          QDir(base).filePath(QStringLiteral("artifacts")),
                          QStringLiteral("export"));
}
}  // namespace Armistice::Paths
