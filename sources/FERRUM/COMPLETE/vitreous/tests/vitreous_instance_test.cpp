// Standalone QCoreApplication test: no QWidget, shell input, or visible app.
// Compile this with vitreous_instance.cpp, AUTOMOC, Qt6::Core/Network and
// advapi32/user32 on Windows. Every child is this same test executable.
#include "vitreous_instance.h"
#include "armistice/armistice_runtime.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <QUuid>
#include <cstdio>
#include <initializer_list>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
QString ownedRuntimeRoot;
QByteArray ownedRuntimeToken;

bool initializeOwnedRuntime(const QString& root, const QByteArray& token)
{
    const QFileInfo directory(root);
    const QString canonical = directory.canonicalFilePath();
    const QString temp = QFileInfo(QDir::tempPath()).canonicalFilePath();
    if (root.isEmpty() || !directory.isAbsolute() || !directory.isDir()
        || directory.isSymLink() || directory.isJunction() || canonical.isEmpty()
        || canonical.compare(QDir::cleanPath(root), Qt::CaseInsensitive) != 0
        || temp.isEmpty() || !canonical.startsWith(temp + '/', Qt::CaseInsensitive)
        || !directory.fileName().startsWith(QStringLiteral("vitreous_instance_owned_"))
        || token.size() < 32 || token.size() > 128) return false;
    const QString markerPath = QDir(canonical).filePath(QStringLiteral("_instance_test_owner.txt"));
    const QFileInfo markerInfo(markerPath);
    if (!markerInfo.isFile() || markerInfo.isSymLink() || markerInfo.isJunction()) return false;
    QFile marker(markerPath);
    if (!marker.open(QIODevice::ReadOnly) || marker.read(129) != token) return false;
    if (!Armistice::Runtime::initialize(QStringLiteral("vitreous_instance_test"), canonical, true))
        return false;
    return Armistice::Runtime::isPortable() && Armistice::Runtime::isValid()
        && Armistice::Runtime::applicationDirectory() == canonical
        && Armistice::Runtime::portableDirectory(QStringLiteral("state/instance"))
            == QDir(canonical).filePath(QStringLiteral("data/state/instance"));
}

void event(const QString& name, const QStringList& paths = {}, const QString& error = {})
{
    QJsonObject value{{QStringLiteral("event"), name},
                      {QStringLiteral("paths"), QJsonArray::fromStringList(paths)}};
    if (!error.isEmpty()) value.insert(QStringLiteral("error"), error);
    const QByteArray output = QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n';
    fwrite(output.constData(), 1, size_t(output.size()), stdout);
    fflush(stdout);
}

QString suffix()
{
    return QStringLiteral("ipc-test-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString samplePath(const QString& name)
{
    // Files need not exist: this protocol transports absolute launch paths;
    // the workspace remains responsible for decode/missing-file reporting.
    return QDir::temp().absoluteFilePath(name);
}

struct Child {
    QProcess process;
    QByteArray output;
    QByteArray unfinished;
    QList<QJsonObject> events;

    ~Child()
    {
        if (process.state() != QProcess::NotRunning) {
            process.kill(); // Only the test's own QCoreApplication child.
            process.waitForFinished(2000);
        }
    }

    bool start(const QString& role, const QString& endpoint, const QStringList& paths = {})
    {
        QStringList args{role, endpoint};
        args.append(paths);
        if (ownedRuntimeRoot.isEmpty() || ownedRuntimeToken.isEmpty()) return false;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("VITREOUS_TEST_INSTANCE_ROOT"), ownedRuntimeRoot);
        environment.insert(QStringLiteral("VITREOUS_TEST_INSTANCE_TOKEN"), QString::fromLatin1(ownedRuntimeToken));
        process.setProcessEnvironment(environment);
#ifdef Q_OS_WIN
        process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
            args->flags |= CREATE_NO_WINDOW;
        });
#endif
        process.start(QCoreApplication::applicationFilePath(), args);
        return process.waitForStarted(3000);
    }

    void collect()
    {
        const QByteArray bytes = process.readAllStandardOutput();
        output += bytes;
        unfinished += bytes;
        for (;;) {
            const qsizetype newline = unfinished.indexOf('\n');
            if (newline < 0) break;
            const QByteArray line = unfinished.left(newline);
            unfinished.remove(0, newline + 1);
            const QJsonDocument parsed = QJsonDocument::fromJson(line);
            if (parsed.isObject()) events.append(parsed.object());
        }
    }

    void diagnose(const char* stage)
    {
        collect();
        const QByteArray errors = process.readAllStandardError();
        constexpr qsizetype limit = 65536;
        QJsonArray arguments{process.program()};
        for (const auto& argument : process.arguments()) arguments.append(argument);
        QJsonArray recorded;
        for (const auto& value : events) recorded.append(value);
        const bool finished = process.state() == QProcess::NotRunning;
        const QJsonObject diagnostic{
            {QStringLiteral("stage"), QString::fromLatin1(stage)},
            {QStringLiteral("role"), process.arguments().value(0)},
            {QStringLiteral("argv"), arguments},
            {QStringLiteral("process_state"), int(process.state())},
            {QStringLiteral("process_error"), int(process.error())},
            {QStringLiteral("error_string"), process.errorString()},
            {QStringLiteral("exit_code"), finished ? QJsonValue(process.exitCode()) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("exit_status"), finished ? QJsonValue(int(process.exitStatus())) : QJsonValue(QJsonValue::Null)},
            {QStringLiteral("stdout"), QString::fromUtf8(output.right(limit))},
            {QStringLiteral("stderr"), QString::fromUtf8(errors.right(limit))},
            {QStringLiteral("stdout_truncated"), output.size() > limit},
            {QStringLiteral("stderr_truncated"), errors.size() > limit},
            {QStringLiteral("events"), recorded}
        };
        const QByteArray bytes = QByteArrayLiteral("IPC_DIAGNOSTIC ")
            + QJsonDocument(diagnostic).toJson(QJsonDocument::Compact) + '\n';
        fwrite(bytes.constData(), 1, size_t(bytes.size()), stderr);
        fflush(stderr);
    }

    int count(const QString& name)
    {
        collect();
        int result = 0;
        for (const auto& value : events)
            if (value.value(QStringLiteral("event")).toString() == name) ++result;
        return result;
    }

    bool waitCount(const QString& name, int wanted, int timeoutMs = 10000)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < timeoutMs) {
            if (count(name) >= wanted) return true;
            if (process.state() == QProcess::NotRunning) return count(name) >= wanted;
            process.waitForReadyRead(100);
        }
        return count(name) >= wanted;
    }

    bool finishedNormally(int timeoutMs = 10000)
    {
        if (process.state() != QProcess::NotRunning && !process.waitForFinished(timeoutMs)) return false;
        collect();
        return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }

    QList<QStringList> opened()
    {
        collect();
        QList<QStringList> result;
        for (const auto& value : events) {
            if (value.value(QStringLiteral("event")).toString() != QStringLiteral("opened")) continue;
            QStringList paths;
            for (const auto& path : value.value(QStringLiteral("paths")).toArray()) paths.append(path.toString());
            result.append(paths);
        }
        return result;
    }
};

bool failure(const char* stage, std::initializer_list<Child*> children)
{
    for (Child* child : children) child->diagnose(stage);
    return false;
}

int childMain(QCoreApplication& application, const QStringList& args)
{
    if (args.size() < 3) return 64;
    if (!initializeOwnedRuntime(qEnvironmentVariable("VITREOUS_TEST_INSTANCE_ROOT"),
                                qgetenv("VITREOUS_TEST_INSTANCE_TOKEN"))) {
        event(QStringLiteral("failed"), {}, QStringLiteral("Owned test runtime root is missing or invalid."));
        return 2;
    }
    const QString role = args.at(1);
    const QStringList initial = args.mid(3);
    VitreousInstance instance(args.at(2));
    int opened = 0;
    const int expected = (role == QStringLiteral("--server") || role == QStringLiteral("--race")) ? 2 : -1;
    auto record = [&](const QStringList& paths) {
        event(QStringLiteral("opened"), paths);
        if (++opened == expected) QTimer::singleShot(0, &application, &QCoreApplication::quit);
    };
    QObject::connect(&instance, &VitreousInstance::openRequested, &application, record);
    QObject::connect(&application, &QCoreApplication::aboutToQuit, &instance, &VitreousInstance::stop);
    const auto result = instance.startOrForward(initial);
    if (result == VitreousInstance::Result::Failed) {
        event(QStringLiteral("failed"), {}, instance.errorString());
        return 1;
    }
    if (result == VitreousInstance::Result::Forwarded) {
        event(QStringLiteral("forwarded"));
        return 0;
    }
    event(QStringLiteral("primary"));
    if (role == QStringLiteral("--probe")) return 0;
    if (role == QStringLiteral("--race")) record(initial);
    if (role == QStringLiteral("--send")) {
        event(QStringLiteral("unexpected-primary"));
        return 1;
    }
    QTimer::singleShot(12000, &application, [&application] { application.exit(2); });
    return application.exec();
}

bool forwardingTest()
{
    const QString endpoint = suffix();
    Child server;
    if (!server.start(QStringLiteral("--server"), endpoint) || !server.waitCount(QStringLiteral("primary"), 1))
        return failure("server-start-or-primary-event", {&server});
    const QStringList paths{samplePath(QStringLiteral("na\u00efve study \u4e00.png")),
                            samplePath(QStringLiteral("\u0434\u043e\u043a\u0443\u043c\u0435\u043d\u0442 two.pdf")),
                            samplePath(QStringLiteral("a name with spaces.svg"))};
    Child sender;
    if (!sender.start(QStringLiteral("--send"), endpoint, paths) || !sender.finishedNormally() ||
        sender.count(QStringLiteral("forwarded")) != 1 || !server.waitCount(QStringLiteral("opened"), 1))
        return failure("unicode-forwarding", {&server, &sender});
    Child activation;
    if (!activation.start(QStringLiteral("--send"), endpoint) || !activation.finishedNormally() ||
        activation.count(QStringLiteral("forwarded")) != 1 || !server.finishedNormally())
        return failure("empty-activation", {&server, &sender, &activation});
    return server.opened() == QList<QStringList>{paths, QStringList{}}
        || failure("exact-forwarded-paths", {&server, &sender, &activation});
}

bool coldRaceTest()
{
    const QString endpoint = suffix();
    const QStringList a{samplePath(QStringLiteral("cold launch a.png"))};
    const QStringList b{samplePath(QStringLiteral("cold launch b.pdf"))};
    Child first, second;
    if (!first.start(QStringLiteral("--race"), endpoint, a) ||
        !second.start(QStringLiteral("--race"), endpoint, b) ||
        !first.finishedNormally() || !second.finishedNormally())
        return failure("cold-race-start-or-exit", {&first, &second});
    if (first.count(QStringLiteral("primary")) + second.count(QStringLiteral("primary")) != 1 ||
        first.count(QStringLiteral("forwarded")) + second.count(QStringLiteral("forwarded")) != 1)
        return failure("cold-race-ownership-events", {&first, &second});
    const QList<QStringList> requests = first.opened() + second.opened();
    return (requests.size() == 2 && requests.contains(a) && requests.contains(b))
        || failure("cold-race-exact-requests", {&first, &second});
}

bool staleRecoveryTest()
{
    const QString endpoint = suffix();
    Child previous;
    if (!previous.start(QStringLiteral("--hold"), endpoint) || !previous.waitCount(QStringLiteral("primary"), 1))
        return failure("stale-owner-start", {&previous});
    previous.process.kill();
    if (!previous.process.waitForFinished(3000)) return failure("owned-stale-process-exit", {&previous});
    Child replacement;
    return (replacement.start(QStringLiteral("--probe"), endpoint) && replacement.finishedNormally() &&
            replacement.count(QStringLiteral("primary")) == 1)
        || failure("stale-owner-recovery", {&previous, &replacement});
}

bool invalidRequestTest()
{
    VitreousInstance relative(suffix());
    if (relative.startOrForward({QStringLiteral("relative.png")}) != VitreousInstance::Result::Failed ||
        relative.errorString().isEmpty()) return false;
    QStringList tooMany;
    for (int i = 0; i < 257; ++i) tooMany.append(samplePath(QStringLiteral("file-%1.png").arg(i)));
    VitreousInstance excessive(suffix());
    if (excessive.startOrForward(tooMany) != VitreousInstance::Result::Failed) return false;
    QString bad = samplePath(QStringLiteral("bad.png"));
    bad.append(QChar(u'\0'));
    VitreousInstance embeddedNull(suffix());
    return embeddedNull.startOrForward({bad}) == VitreousInstance::Result::Failed;
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("vitreous_instance_test"));
    if (application.arguments().size() > 1) return childMain(application, application.arguments());
    // Parent ignores inherited test-root variables and creates fresh storage.
    // QStandardPaths on Windows resolves known folders through the OS, so
    // changing LOCALAPPDATA cannot isolate this test's production lock path.
    QTemporaryDir owned(QDir::tempPath() + QStringLiteral("/vitreous_instance_owned_XXXXXX"));
    if (!owned.isValid()) {
        QTextStream(stderr) << "IPC FAIL: owned runtime directory" << Qt::endl;
        return 2;
    }
    ownedRuntimeRoot = QFileInfo(owned.path()).canonicalFilePath();
    ownedRuntimeToken = QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1();
    QFile marker(QDir(ownedRuntimeRoot).filePath(QStringLiteral("_instance_test_owner.txt")));
    if (!marker.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || marker.write(ownedRuntimeToken) != ownedRuntimeToken.size()) {
        QTextStream(stderr) << "IPC FAIL: owned runtime marker" << Qt::endl;
        return 2;
    }
    marker.close();
    if (!initializeOwnedRuntime(ownedRuntimeRoot, ownedRuntimeToken)) {
        QTextStream(stderr) << "IPC FAIL: portable owned-root storage" << Qt::endl;
        return 2;
    }
    QTextStream(stdout) << "IPC STORAGE: owned portable root" << Qt::endl;
    struct Check { const char* name; bool (*run)(); };
    const Check checks[]{{"unicode-multifile-and-empty-activation", forwardingTest},
                         {"simultaneous-cold-launches", coldRaceTest},
                         {"dead-owner-lock-recovery", staleRecoveryTest},
                         {"invalid-and-excessive-arguments", invalidRequestTest}};
    for (const auto& check : checks) {
        if (!check.run()) { QTextStream(stderr) << "IPC FAIL: " << check.name << Qt::endl; return 1; }
        QTextStream(stdout) << "IPC PASS: " << check.name << Qt::endl;
    }
    return 0;
}
