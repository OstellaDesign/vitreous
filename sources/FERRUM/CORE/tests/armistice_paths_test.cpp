#include "armistice/armistice_paths.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); return false; } } while (0)
namespace {
bool makeCorpus(const QString& root)
{
    for (const QString& pillar : {QStringLiteral("ANIMA"), QStringLiteral("FERRUM"),
                                  QStringLiteral("CODEX")})
        if (!QDir().mkpath(QDir(root).filePath(pillar))) return false;
    return true;
}
bool writeFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write("test", 4) == 4;
}
bool setRootOverride(const QString& value)
{
#ifdef Q_OS_WIN
    return ::_wputenv_s(L"ARMISTICE_ROOT", value.toStdWString().c_str()) == 0;
#else
    return qputenv("ARMISTICE_ROOT", value.toUtf8());
#endif
}
struct EnvironmentRestore {
    bool wasSet = qEnvironmentVariableIsSet("ARMISTICE_ROOT");
    QString previous = qEnvironmentVariable("ARMISTICE_ROOT");
    ~EnvironmentRestore() {
#ifdef Q_OS_WIN
        (void)::_wputenv_s(L"ARMISTICE_ROOT",
                           wasSet ? previous.toStdWString().c_str() : L"");
#else
        if (wasSet) qputenv("ARMISTICE_ROOT", previous.toUtf8());
        else qunsetenv("ARMISTICE_ROOT");
#endif
    }
};
bool runTests()
{
    using namespace Armistice::Paths;
    QTemporaryDir temporary;
    CHECK(temporary.isValid());
    const QString relocated = QDir(temporary.path()).filePath(QString::fromUtf8("relocated \xce\xa9 corpus"));
    const QString fallback = QDir(temporary.path()).filePath(QStringLiteral("canonical"));
    const QString missing = QDir(temporary.path()).filePath(QStringLiteral("missing"));
    const QString executable = QDir(relocated).filePath(QStringLiteral("FERRUM/EXE/UTILIS"));
    CHECK(makeCorpus(relocated) && makeCorpus(fallback) && QDir().mkpath(executable));
    auto resolved = resolveRoot(true, relocated, executable, fallback);
    CHECK(resolved.root == relocated && resolved.source == RootSource::ExplicitEnvironment);
    CHECK(resolved.diagnostic.isEmpty());
    resolved = resolveRoot(false, {}, executable, fallback);
    CHECK(resolved.root == relocated && resolved.source == RootSource::ExecutableAncestor);
    resolved = resolveRoot(false, {}, temporary.path(), fallback);
    CHECK(resolved.root == fallback && resolved.source == RootSource::Canonical);
    for (const QString& invalid : {missing, QStringLiteral("relative/root"), QString(),
                                   QStringLiteral("C:relative"), QStringLiteral("\\current_drive")}) {
        resolved = resolveRoot(true, invalid, executable, fallback);
        CHECK(resolved.root.isEmpty() && resolved.source == RootSource::Unavailable);
        CHECK(resolved.diagnostic.contains(QStringLiteral("ARMISTICE_ROOT")));
        CHECK(resolved.diagnostic.contains(QStringLiteral("No other corpus")));
    }
    const QString incomplete = QDir(temporary.path()).filePath(QStringLiteral("incomplete"));
    CHECK(QDir().mkpath(QDir(incomplete).filePath(QStringLiteral("CODEX"))));
    CHECK(resolveRoot(true, incomplete, executable, fallback).root.isEmpty());
    CHECK(resolveRoot(false, {}, temporary.path(), missing).root.isEmpty());
    resolved = resolveRoot(false, {}, temporary.path(), {});
    CHECK(resolved.root.isEmpty() && resolved.source == RootSource::Unavailable);
    CHECK(resolved.diagnostic.contains(QStringLiteral("Set ARMISTICE_ROOT")));
    CHECK(!resolved.diagnostic.contains(QStringLiteral("C:/ARMISTICE")));
    CHECK(!resolved.diagnostic.contains(QStringLiteral("at \"\"")));
    resolved = resolveRoot(true, relocated, temporary.path(), {});
    CHECK(resolved.root == relocated && resolved.source == RootSource::ExplicitEnvironment);
    resolved = resolveRoot(false, {}, executable, {});
    CHECK(resolved.root == relocated && resolved.source == RootSource::ExecutableAncestor);

    EnvironmentRestore restore;
#if defined(ARMISTICE_CANONICAL_PATH_FALLBACK) && !ARMISTICE_CANONICAL_PATH_FALLBACK
#ifdef Q_OS_WIN
    CHECK(setRootOverride({}));
#else
    CHECK(qunsetenv("ARMISTICE_ROOT"));
#endif
    const RootResolution expected = resolveRoot(false, {}, QCoreApplication::applicationDirPath(), {});
    const RootResolution configured = rootResolution();
    CHECK(configured.root == expected.root && configured.source == expected.source);
    CHECK(!configured.diagnostic.contains(QStringLiteral("C:/ARMISTICE")));
#endif
    CHECK(setRootOverride(relocated));
    CHECK(qEnvironmentVariable("ARMISTICE_ROOT") == relocated);
    CHECK(armisticeRoot() == relocated);
    CHECK(codexRoot() == relocated + QStringLiteral("/CODEX"));
    CHECK(artifactsRoot() == relocated + QStringLiteral("/CODEX/ARTIFACTS"));
    CHECK(macrocosmRoot() == relocated + QStringLiteral("/CODEX/ARTIFACTS/MACROCOSM"));
    CHECK(microcosmRoot() == relocated + QStringLiteral("/CODEX/ARTIFACTS/MICROCOSM"));
    CHECK(systemRoot() == relocated + QStringLiteral("/CODEX/ARTIFACTS/_SYSTEM"));
    CHECK(gnosisRoot() == systemRoot() + QStringLiteral("/.GNOSIS"));
    CHECK(gnosisLlm() == gnosisRoot() + QStringLiteral("/.LLM"));
    CHECK(appStateDirectory(QStringLiteral("oculus")) == gnosisRoot() + QStringLiteral("/OCULUS"));
    CHECK(appStateDirectory(QStringLiteral("../escape")).isEmpty());
    CHECK(exportRoot() == artifactsRoot());
    CHECK(projectPath(QString::fromUtf8("CODEX/Unicode \xce\xa9.txt"))
          == relocated + QString::fromUtf8("/CODEX/Unicode \xce\xa9.txt"));
    CHECK(statePath(QStringLiteral(".ORACLE/history.json"))
          == gnosisRoot() + QStringLiteral("/.ORACLE/history.json"));
    CHECK(exportPath(QStringLiteral("QUICK/EGREGORE"))
          == artifactsRoot() + QStringLiteral("/QUICK/EGREGORE"));
    for (const QString& invalid : {QStringLiteral("../escape"), QStringLiteral("C:/escape"),
                                  QStringLiteral("/absolute"), QStringLiteral("a//b"), QString()}) {
        CHECK(projectPath(invalid).isEmpty());
        CHECK(statePath(invalid).isEmpty());
        CHECK(exportPath(invalid).isEmpty());
    }

    const QString perUser = QDir(temporary.path()).filePath(QStringLiteral("user profile/ARMISTICE"));
    resolved = resolveRoot(true, missing, executable, fallback);
    const QString state = resolveStateRoot(resolved, perUser);
    CHECK(state == perUser + QStringLiteral("/.GNOSIS"));
    CHECK(QFileInfo(state).isDir() && writeFile(QDir(state).filePath(QStringLiteral("state.txt"))));
    CHECK(setRootOverride(missing));
    CHECK(armisticeRoot().isEmpty() && codexRoot().isEmpty() && artifactsRoot().isEmpty());
    CHECK(projectPath(QStringLiteral("CODEX/Translexicon.txt")).isEmpty());
    CHECK(macrocosmRoot().isEmpty() && microcosmRoot().isEmpty() && systemRoot().isEmpty());

    const QString blockedRoot = QDir(temporary.path()).filePath(QStringLiteral("state_blocked"));
    CHECK(makeCorpus(blockedRoot));
    CHECK(QDir().mkpath(QDir(blockedRoot).filePath(QStringLiteral("CODEX/ARTIFACTS/_SYSTEM"))));
    CHECK(writeFile(QDir(blockedRoot).filePath(QStringLiteral("CODEX/ARTIFACTS/_SYSTEM/.GNOSIS"))));
    resolved = resolveRoot(true, blockedRoot, {}, {});
    CHECK(resolveStateRoot(resolved, perUser) == state);

    /* A validated local default keeps its historical spelling. */
    const QString canonical = QStringLiteral("C:/ARMISTICE");
    if (QFileInfo(QDir(canonical).filePath(QStringLiteral("ANIMA"))).isDir()
        && QFileInfo(QDir(canonical).filePath(QStringLiteral("FERRUM"))).isDir()
        && QFileInfo(QDir(canonical).filePath(QStringLiteral("CODEX"))).isDir()) {
        resolved = resolveRoot(false, {}, temporary.path(), canonical);
        CHECK(resolved.root == canonical && resolved.source == RootSource::Canonical);
    }
    return true;
}
}
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (!runTests()) return 1;
    std::puts("PASS: explicit/relocated roots, invalid override isolation, derived paths, writable state fallback");
    return 0;
}
