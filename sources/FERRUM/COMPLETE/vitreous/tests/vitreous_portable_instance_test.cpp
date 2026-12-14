/* Owned nonvisual IPC fixture: portable copies must not share instance state. */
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
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <cstdio>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
void event(const QString& kind, const QStringList& paths = {}, const QString& error = {})
{
    QJsonObject data{{QStringLiteral("event"), kind}};
    if (!paths.isEmpty()) data.insert(QStringLiteral("paths"), QJsonArray::fromStringList(paths));
    if (!error.isEmpty()) data.insert(QStringLiteral("error"), error);
    const QByteArray line = QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fflush(stdout);
}

QString stopFile(const QString& root)
{
    return QDir(root).filePath(QStringLiteral("data/test_control/stop"));
}

int child(QCoreApplication& app, const QStringList& args)
{
    if (args.size() < 4) return 64;
    const QString role = args[1];
    const QString root = args[2];
    if (!Armistice::Runtime::initialize(QStringLiteral("vitreous"), root, true)) {
        event(QStringLiteral("failed"), {}, Armistice::Runtime::error());
        return 2;
    }
    if (!Armistice::Runtime::isPortable() || !Armistice::Runtime::isValid()) return 2;
    VitreousInstance instance(args[3]);
    QObject::connect(&instance, &VitreousInstance::openRequested, &app,
                     [](const QStringList& paths) { event(QStringLiteral("opened"), paths); });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &instance, &VitreousInstance::stop);
    const auto result = instance.startOrForward(args.mid(4));
    if (result == VitreousInstance::Result::Failed) {
        event(QStringLiteral("failed"), {}, instance.errorString());
        return 1;
    }
    if (role == QStringLiteral("--send")) {
        event(result == VitreousInstance::Result::Forwarded
            ? QStringLiteral("forwarded") : QStringLiteral("unexpected-primary"));
        return result == VitreousInstance::Result::Forwarded ? 0 : 1;
    }
    if (role != QStringLiteral("--server") || result != VitreousInstance::Result::Primary) {
        event(QStringLiteral("unexpected-forward"));
        return 1;
    }
    event(QStringLiteral("primary"));
    QTimer stop;
    stop.setInterval(20);
    QObject::connect(&stop, &QTimer::timeout, &app, [&] {
        if (QFileInfo::exists(stopFile(root))) app.quit();
    });
    stop.start();
    QTimer::singleShot(15000, &app, [&] { app.exit(70); });
    return app.exec();
}

struct Child {
    QProcess process;
    QByteArray pending;
    QList<QJsonObject> events;
    QString root;
    bool invalidOutput = false;

    ~Child() { stop(); }

    bool start(const QString& role, const QString& selectedRoot, const QString& suffix,
               const QStringList& paths = {})
    {
        root = selectedRoot;
        process.setProgram(QCoreApplication::applicationFilePath());
        QStringList args{role, root, suffix};
        args.append(paths);
        process.setArguments(args);
        auto environment = QProcessEnvironment::systemEnvironment();
        // No production corpus or settings override is needed. Every child
        // explicitly selects its own temporary portable root before IPC.
        environment.remove(QStringLiteral("ARMISTICE_ROOT"));
        process.setProcessEnvironment(environment);
#ifdef Q_OS_WIN
        process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
            args->flags |= CREATE_NO_WINDOW;
            args->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
            args->startupInfo->wShowWindow = SW_HIDE;
        });
#endif
        process.start();
        return process.waitForStarted(5000);
    }

    void collect()
    {
        pending.append(process.readAllStandardOutput());
        if (pending.size() > 65536) { invalidOutput = true; return; }
        for (qsizetype newline = pending.indexOf('\n'); newline >= 0;
             newline = pending.indexOf('\n')) {
            const QByteArray line = pending.left(newline).trimmed();
            pending.remove(0, newline + 1);
            const QJsonDocument parsed = QJsonDocument::fromJson(line);
            if (!parsed.isObject()) { invalidOutput = true; continue; }
            events.append(parsed.object());
        }
    }

    int count(const QString& kind)
    {
        collect();
        int result = 0;
        for (const auto& item : events)
            if (item.value(QStringLiteral("event")).toString() == kind) ++result;
        return result;
    }

    QList<QStringList> opened()
    {
        collect();
        QList<QStringList> result;
        for (const auto& item : events) {
            if (item.value(QStringLiteral("event")).toString() != QStringLiteral("opened")) continue;
            QStringList paths;
            for (const auto& path : item.value(QStringLiteral("paths")).toArray()) paths.append(path.toString());
            result.append(paths);
        }
        return result;
    }

    bool waitCount(const QString& kind, int wanted)
    {
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 6000) {
            if (count(kind) >= wanted) return !invalidOutput;
            if (process.state() == QProcess::NotRunning) break;
            process.waitForReadyRead(25);
        }
        return count(kind) >= wanted && !invalidOutput;
    }

    bool finished()
    {
        if (process.state() != QProcess::NotRunning && !process.waitForFinished(9000)) return false;
        collect();
        return !invalidOutput && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    }

    bool stop()
    {
        if (process.state() == QProcess::NotRunning) return true;
        const QString path = stopFile(root);
        bool signalled = QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        signalled = signalled && file.open(QIODevice::WriteOnly | QIODevice::NewOnly);
        if (signalled) { signalled = file.write("stop\n") == 5; file.close(); }
        if (signalled && process.waitForFinished(1500)) return finished();
        // These handles are only ever created by start() above. Never look up
        // or terminate a user application by name or a discovered PID.
        process.terminate();
        if (!process.waitForFinished(500)) { process.kill(); process.waitForFinished(3000); }
        return false;
    }

    void diagnose(const char* stage)
    {
        collect();
        const QByteArray detail = process.readAllStandardError().right(8192);
        std::fprintf(stderr, "%s: child state=%d exit=%d stderr=%s\n", stage,
                     int(process.state()), process.exitCode(), detail.constData());
        for (const auto& item : events) {
            const QByteArray encoded = QJsonDocument(item).toJson(QJsonDocument::Compact);
            std::fprintf(stderr, "  %s\n", encoded.constData());
        }
    }
};

bool run()
{
    QTemporaryDir temporary;
    if (!temporary.isValid()) return false;
    const QString rootA = QDir(temporary.path()).filePath(QString::fromUtf8("copy A \xcf\x80"));
    const QString rootB = QDir(temporary.path()).filePath(QStringLiteral("copy B with spaces"));
    if (!QDir().mkpath(rootA) || !QDir().mkpath(rootB)) return false;
    const QString suffix = QStringLiteral("portable-contract-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    Child a, b;
    if (!a.start(QStringLiteral("--server"), rootA, suffix) || !a.waitCount(QStringLiteral("primary"), 1)) {
        a.diagnose("first portable primary"); return false;
    }
    if (!b.start(QStringLiteral("--server"), rootB, suffix) || !b.waitCount(QStringLiteral("primary"), 1)) {
        b.diagnose("second portable primary"); return false;
    }
    const QString aPath = QDir(rootA).filePath(QString::fromUtf8("first \xce\xa9 input.png"));
    const QString bPath = QDir(rootB).filePath(QStringLiteral("second input.png"));
    const QString repeatPath = QDir(rootA).filePath(QStringLiteral("same-root-again.pdf"));
    Child sendA, sendB, repeat;
    if (!sendA.start(QStringLiteral("--send"), rootA, suffix, {aPath}) || !sendA.finished()
        || sendA.count(QStringLiteral("forwarded")) != 1 || !a.waitCount(QStringLiteral("opened"), 1)) {
        sendA.diagnose("first same-root ACK"); a.diagnose("first primary"); return false;
    }
    if (b.count(QStringLiteral("opened")) != 0) return false;
    if (!sendB.start(QStringLiteral("--send"), rootB, suffix, {bPath}) || !sendB.finished()
        || sendB.count(QStringLiteral("forwarded")) != 1 || !b.waitCount(QStringLiteral("opened"), 1)) {
        sendB.diagnose("second same-root ACK"); b.diagnose("second primary"); return false;
    }
    if (!repeat.start(QStringLiteral("--send"), rootA, suffix, {repeatPath}) || !repeat.finished()
        || repeat.count(QStringLiteral("forwarded")) != 1 || !a.waitCount(QStringLiteral("opened"), 2)) {
        repeat.diagnose("repeat same-root ACK"); a.diagnose("first primary"); return false;
    }
    const QList<QStringList> expectedA{QStringList{aPath}, QStringList{repeatPath}};
    const QList<QStringList> expectedB{QStringList{bPath}};
    if (a.opened() != expectedA || b.opened() != expectedB
        || a.count(QStringLiteral("primary")) != 1 || b.count(QStringLiteral("primary")) != 1) {
        a.diagnose("cross-root delivery"); b.diagnose("cross-root delivery"); return false;
    }
    const bool stoppedA = a.stop();
    const bool stoppedB = b.stop();
    return stoppedA && stoppedB;
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() > 1) return child(app, args);
    if (!run()) return 1;
    std::puts("PASS: two portable roots own independent primaries; matching-root forwarding and repeated ACK preserve exact paths");
    return 0;
}
