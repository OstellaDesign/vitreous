#include "vitreous_instance.h"
#include "armistice/armistice_runtime.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMetaObject>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#endif

namespace {
constexpr quint32 kProtocolVersion = 1;
constexpr quint32 kMaxPayloadBytes = 1024 * 1024;
constexpr qsizetype kMaxPaths = 256;
constexpr qsizetype kMaxPathCharacters = 32767;
constexpr int kStartupDeadlineMs = 8000;
constexpr int kConnectSliceMs = 150;
constexpr int kPeerDeadlineMs = 3000;
constexpr int kMaxPeers = 32;
constexpr int kMaxQueuedRequests = 64;

bool validUtf16(const QString& text)
{
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c.isHighSurrogate()) {
            if (++i >= text.size() || !text.at(i).isLowSurrogate()) return false;
        } else if (c.isLowSurrogate()) {
            return false;
        }
    }
    return true;
}

bool validPaths(const QStringList& paths)
{
    if (paths.size() > kMaxPaths) return false;
    for (const QString& path : paths) {
        // Existence is intentionally checked by the normal file-opening code.
        // Preserve spelling, spaces, order, Unicode, and duplicate arguments.
        if (path.isEmpty() || path.size() > kMaxPathCharacters ||
            path.contains(QChar(u'\0')) || path.startsWith(QChar(u':')) ||
            !validUtf16(path) || !QFileInfo(path).isAbsolute()) return false;
    }
    return true;
}

QByteArray frame(const QJsonObject& object)
{
    const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (payload.isEmpty() || payload.size() > kMaxPayloadBytes) return {};
    QByteArray result(4, '\0');
    qToBigEndian<quint32>(quint32(payload.size()), result.data());
    result.append(payload);
    return result;
}

bool parseObject(const QByteArray& payload, QJsonObject* result)
{
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded = decoder(payload);
    Q_UNUSED(decoded);
    if (decoder.hasError()) return false;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return false;
    *result = document.object();
    return true;
}

bool protocolVersionMatches(const QJsonObject& object)
{
    const QJsonValue version = object.value(QStringLiteral("version"));
    return version.isDouble() && version.toDouble() == double(kProtocolVersion);
}

bool parseRequest(const QByteArray& payload, QStringList* paths, QString* requestId)
{
    QJsonObject object;
    if (!parseObject(payload, &object) || !protocolVersionMatches(object) ||
        object.value(QStringLiteral("type")).toString() != QStringLiteral("open")) return false;
    const QJsonValue id = object.value(QStringLiteral("id"));
    const QJsonValue values = object.value(QStringLiteral("paths"));
    if (!id.isString() || id.toString().size() != 36 ||
        QUuid(id.toString()).isNull() || !values.isArray()) return false;
    const QJsonArray array = values.toArray();
    if (array.size() > kMaxPaths) return false;
    QStringList parsed;
    parsed.reserve(array.size());
    for (const QJsonValue& value : array) {
        if (!value.isString()) return false;
        parsed.append(value.toString());
    }
    if (!validPaths(parsed)) return false;
    *paths = std::move(parsed);
    *requestId = id.toString();
    return true;
}

#ifdef Q_OS_WIN
bool windowsUserSid(HANDLE process, QByteArray* sid)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return false;
    DWORD required = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &required);
    if (required == 0 || required > 65536) { CloseHandle(token); return false; }
    QByteArray information(int(required), '\0');
    if (!GetTokenInformation(token, TokenUser, information.data(), required, &required)) {
        CloseHandle(token);
        return false;
    }
    const auto* user = reinterpret_cast<const TOKEN_USER*>(information.constData());
    if (!IsValidSid(user->User.Sid)) {
        CloseHandle(token);
        return false;
    }
    *sid = QByteArray(reinterpret_cast<const char*>(user->User.Sid), int(GetLengthSid(user->User.Sid)));
    CloseHandle(token);
    return true;
}

bool authorizeServer(QLocalSocket& socket)
{
    // Ask the OS, not the message payload, which process owns this pipe. This
    // also prevents leaking filenames to another user squatting on its name.
    ULONG serverPid = 0;
    DWORD ourSession = 0, serverSession = 0;
    if (socket.socketDescriptor() == -1 ||
        !GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket.socketDescriptor()), &serverPid) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &ourSession) ||
        !ProcessIdToSessionId(serverPid, &serverSession) || ourSession != serverSession) return false;
    HANDLE serverProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, serverPid);
    if (!serverProcess) return false;
    QByteArray ourSid, serverSid;
    const bool sameUser = windowsUserSid(GetCurrentProcess(), &ourSid) &&
                         windowsUserSid(serverProcess, &serverSid) && ourSid == serverSid;
    if (sameUser) {
        // Explorer's new foreground-authorized process can let its existing
        // sibling raise the workspace. Failure to grant is harmless: normal
        // Windows focus-stealing rules still apply. Never grant ASFW_ANY.
        AllowSetForegroundWindow(serverPid);
    }
    CloseHandle(serverProcess);
    return sameUser;
}
#endif

bool endpointIdentity(QByteArray* identity)
{
#ifdef Q_OS_WIN
    QByteArray sid;
    DWORD session = 0;
    if (!windowsUserSid(GetCurrentProcess(), &sid) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &session)) return false;
    *identity = QByteArray("windows-user-session:") + sid + ':' + QByteArray::number(session);
    return true;
#elif defined(Q_OS_LINUX)
    *identity = QByteArray("linux-user:") + QByteArray::number(qulonglong(geteuid()));
    return true;
#else
    // UserAccessOption is not enforced on every Unix platform. Do not silently
    // expose the protocol there without a native peer-credential check.
    Q_UNUSED(identity);
    return false;
#endif
}

bool definitelyAbsent(QLocalSocket::LocalSocketError error)
{
    return error == QLocalSocket::ServerNotFoundError ||
           error == QLocalSocket::ConnectionRefusedError;
}
} // namespace

class VitreousInstance::Private {
public:
    explicit Private(VitreousInstance* owner, QString suffix)
        : q(owner), endpointSuffix(std::move(suffix)) {}

    ~Private()
    {
        // Stop accepting/close all peers before releasing primary ownership.
        if (server) {
            server->close();
            server.reset();
        }
        lock.reset();
    }

    bool initialize()
    {
        QByteArray identity;
        if (endpointSuffix.size() > 1024 || !validUtf16(endpointSuffix) ||
            !endpointIdentity(&identity)) {
            error = QStringLiteral("Could not establish a user-restricted application endpoint.");
            return false;
        }
        identity.append('\0');
        if (Armistice::Runtime::isPortable()) {
            const QString portableRoot = Armistice::Runtime::portableDirectory(QStringLiteral("state/instance"));
            if (portableRoot.isEmpty()) {
                error = Armistice::Runtime::error();
                return false;
            }
            identity.append("portable-root:");
            identity.append(QDir::cleanPath(portableRoot).toCaseFolded().toUtf8());
            identity.append('\0');
        }
        identity.append(endpointSuffix.toUtf8());
        const QString digest = QString::fromLatin1(
            QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
        endpoint = QStringLiteral("vitreous-tabs-v1-") + digest;
        const bool portable = Armistice::Runtime::isPortable();
        const QString dataRoot = portable
            ? Armistice::Runtime::portableDirectory(QStringLiteral("state/instance"))
            : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        if (dataRoot.isEmpty()) {
            error = QStringLiteral("No per-user storage is available for application ownership.");
            return false;
        }
        const QString lockDirectory = portable ? dataRoot
            : QDir(dataRoot).filePath(QStringLiteral("Armistice/Vitreous/instance"));
        if (!QDir().mkpath(lockDirectory)) {
            error = QStringLiteral("Could not create the per-user application ownership directory.");
            return false;
        }
#ifdef Q_OS_LINUX
        if (QFileInfo(lockDirectory).ownerId() != uint(geteuid()) ||
            !QFile::setPermissions(lockDirectory, QFileDevice::ReadOwner |
                                  QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
            error = QStringLiteral("Application ownership directory is not private to this user.");
            return false;
        }
        // Keep Unix socket path length comfortably below sockaddr_un limits.
        endpoint = QDir::temp().filePath(QStringLiteral("vitreous-") + digest.left(40));
#endif
        lock = std::make_unique<QLockFile>(QDir(lockDirectory).filePath(digest + QStringLiteral(".lock")));
        // A live application may hold this indefinitely. QLockFile still
        // recovers dead-process locks; age alone must never evict a live owner.
        lock->setStaleLockTime(0);
        return true;
    }

    Result forwardConnected(QLocalSocket& socket, const QByteArray& request,
                            const QString& requestId, QElapsedTimer& deadline)
    {
        auto remaining = [&deadline] { return std::max(0, kStartupDeadlineMs - int(deadline.elapsed())); };
#ifdef Q_OS_WIN
        if (!authorizeServer(socket)) {
            error = QStringLiteral("Could not verify the existing window belongs to this user and session.");
            return Result::Failed;
        }
#endif
        if (socket.write(request) != request.size()) {
            error = QStringLiteral("Could not send the complete open request to the existing window.");
            return Result::Failed;
        }
        while (socket.bytesToWrite() > 0) {
            if (remaining() == 0 || !socket.waitForBytesWritten(remaining())) {
                // The peer may ACK and disconnect before the local write
                // notification arrives. Validate any buffered ACK below;
                // write-drain completion alone is not the delivery verdict.
                break;
            }
        }
        QByteArray reply;
        constexpr quint32 maxAckBytes = 1024;
        for (;;) {
            reply.append(socket.readAll());
            if (reply.size() > int(maxAckBytes + 4)) break;
            if (reply.size() >= 4) {
                const quint32 expected = qFromBigEndian<quint32>(reply.constData());
                if (expected == 0 || expected > maxAckBytes || reply.size() > qsizetype(expected + 4)) break;
                if (reply.size() == qsizetype(expected + 4)) {
                    QJsonObject acknowledgement;
                    if (parseObject(reply.mid(4), &acknowledgement) &&
                        protocolVersionMatches(acknowledgement) &&
                        acknowledgement.value(QStringLiteral("type")).toString() == QStringLiteral("ack") &&
                        acknowledgement.value(QStringLiteral("id")).toString() == requestId &&
                        acknowledgement.value(QStringLiteral("accepted")).isBool() &&
                        acknowledgement.value(QStringLiteral("accepted")).toBool()) return Result::Forwarded;
                    break;
                }
            }
            if (remaining() == 0 || !socket.waitForReadyRead(remaining())) {
                // A disconnect may arrive with the final buffered ACK bytes.
                if (socket.bytesAvailable() > 0) continue;
                break;
            }
        }
        // Do not retransmit after an ambiguous delivery, open a duplicate
        // window, remove a live lock, or claim successful forwarding.
        error = QStringLiteral("The existing window did not acknowledge the open request. No second window was opened.");
        return Result::Failed;
    }

    bool listen()
    {
        server = std::make_unique<QLocalServer>();
        server->setSocketOptions(QLocalServer::UserAccessOption);
        server->setMaxPendingConnections(16);
        QObject::connect(server.get(), &QLocalServer::newConnection, q, [this] { acceptPeers(); });
        if (!server->listen(endpoint)) {
#ifdef Q_OS_LINUX
            // startOrForward owns the lock and has just received an explicit
            // connection-refused/not-found result. Never remove on a timeout.
            if (server->serverError() == QAbstractSocket::AddressInUseError &&
                QLocalServer::removeServer(endpoint) && server->listen(endpoint)) return true;
#endif
            error = QStringLiteral("Could not listen for additional file launches: ") + server->errorString();
            server.reset();
            return false;
        }
        return true;
    }

    void acceptPeers()
    {
        if (stopping) return;
        while (server && server->hasPendingConnections()) {
            QLocalSocket* socket = server->nextPendingConnection();
            if (!socket) continue;
            if (activePeers >= kMaxPeers) { socket->abort(); socket->deleteLater(); continue; }
            ++activePeers;
            socket->setReadBufferSize(kMaxPayloadBytes + 4);
            struct Peer { QByteArray bytes; bool finished = false; };
            auto peer = std::make_shared<Peer>();
            auto* timeout = new QTimer(socket);
            timeout->setSingleShot(true);
            QObject::connect(timeout, &QTimer::timeout, socket, [socket] { socket->abort(); });
            QObject::connect(socket, &QLocalSocket::disconnected, q, [this, socket] {
                --activePeers;
                socket->deleteLater();
            });
            auto consume = [this, socket, timeout, peer] {
                if (stopping) { peer->finished = true; socket->abort(); return; }
                if (peer->finished) return;
                peer->bytes.append(socket->readAll());
                auto reject = [socket, peer] { peer->finished = true; socket->abort(); };
                if (peer->bytes.size() > qsizetype(kMaxPayloadBytes + 4)) { reject(); return; }
                if (peer->bytes.size() < 4) return;
                const quint32 size = qFromBigEndian<quint32>(peer->bytes.constData());
                if (size == 0 || size > kMaxPayloadBytes || peer->bytes.size() > qsizetype(size + 4)) { reject(); return; }
                if (peer->bytes.size() < qsizetype(size + 4)) return;
                QStringList paths;
                QString requestId;
                if (queuedRequests >= kMaxQueuedRequests ||
                    !parseRequest(peer->bytes.mid(4), &paths, &requestId)) { reject(); return; }
                peer->finished = true;
                timeout->stop();
                ++queuedRequests;
                const bool queued = QMetaObject::invokeMethod(q, [this, paths = std::move(paths)] {
                    --queuedRequests;
                    if (stopping) return;
                    emit q->openRequested(paths);
                }, Qt::QueuedConnection);
                if (!queued) { --queuedRequests; socket->abort(); return; }
                // Only parsed, bounded, accepted/queued requests receive ACKs.
                const QByteArray acknowledgement = frame({
                    {QStringLiteral("version"), int(kProtocolVersion)},
                    {QStringLiteral("type"), QStringLiteral("ack")},
                    {QStringLiteral("id"), requestId},
                    {QStringLiteral("accepted"), true}
                });
                if (socket->write(acknowledgement) != acknowledgement.size()) { socket->abort(); return; }
                socket->flush();
                socket->disconnectFromServer();
            };
            QObject::connect(socket, &QLocalSocket::readyRead, socket, consume);
            timeout->start(kPeerDeadlineMs);
            consume(); // Data may already be buffered when accepted.
        }
    }

    VitreousInstance* q;
    QString endpointSuffix;
    QString endpoint;
    QString error;
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<QLocalServer> server;
    bool attempted = false;
    bool stopping = false;
    int activePeers = 0;
    int queuedRequests = 0;
};

VitreousInstance::VitreousInstance(QString endpointSuffix, QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(this, std::move(endpointSuffix))) {}

VitreousInstance::~VitreousInstance()
{
    stop();
}

VitreousInstance::Result VitreousInstance::startOrForward(QStringList paths)
{
    if (d->attempted || d->stopping || QThread::currentThread() != thread()) {
        d->error = QStringLiteral("Application ownership must be initialized once on its owning thread.");
        return Result::Failed;
    }
    d->attempted = true;
    if (!validPaths(paths)) {
        d->error = QStringLiteral("The open request contains invalid or excessive file paths.");
        return Result::Failed;
    }
    const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QByteArray request = frame({
        {QStringLiteral("version"), int(kProtocolVersion)},
        {QStringLiteral("type"), QStringLiteral("open")},
        {QStringLiteral("id"), requestId},
        {QStringLiteral("paths"), QJsonArray::fromStringList(paths)}
    });
    if (request.isEmpty()) {
        d->error = QStringLiteral("The open request is too large.");
        return Result::Failed;
    }
    if (!d->initialize()) return Result::Failed;
    QElapsedTimer deadline;
    deadline.start();
    while (deadline.elapsed() < kStartupDeadlineMs) {
        const bool ownsLock = d->lock->tryLock(0);
        if (!ownsLock && d->lock->error() != QLockFile::LockFailedError) {
            d->error = QStringLiteral("Could not access the per-user application ownership lock.");
            return Result::Failed;
        }
        QLocalSocket socket;
        socket.setReadBufferSize(1028);
        socket.connectToServer(d->endpoint, QIODevice::ReadWrite);
        const int connectWait = std::max(0, std::min(kConnectSliceMs, kStartupDeadlineMs - int(deadline.elapsed())));
        if (socket.waitForConnected(connectWait)) {
            const Result result = d->forwardConnected(socket, request, requestId, deadline);
            if (ownsLock) d->lock->unlock();
            return result;
        }
        const auto connectionError = socket.error();
        const bool absent = definitelyAbsent(connectionError);
        socket.abort();
        if (ownsLock) {
            if (!absent) {
                d->lock->unlock();
                d->error = QStringLiteral("An existing application endpoint could not be safely identified.");
                return Result::Failed;
            }
            if (d->listen()) return Result::Primary;
            d->lock->unlock();
            return Result::Failed;
        }
        if (!absent && connectionError == QLocalSocket::SocketAccessError) {
            d->error = QStringLiteral("Access to the existing application's endpoint was denied.");
            return Result::Failed;
        }
        // The winner may own the lock before listen() is ready. Retry only
        // connections; no request has been sent yet. Recheck stale/dead owners.
        QThread::msleep(25);
    }
    d->error = QStringLiteral("The existing window is still starting or unavailable. Please try again.");
    return Result::Failed;
}

QString VitreousInstance::errorString() const
{
    return d->error;
}

void VitreousInstance::stop()
{
    if (d->stopping) return;
    d->stopping = true;
    if (d->server) {
        d->server->close();
        const auto peers = d->server->findChildren<QLocalSocket*>();
        for (QLocalSocket* peer : peers) {
            QObject::disconnect(peer, nullptr, this, nullptr);
            peer->abort();
        }
        d->server.reset();
        d->activePeers = 0;
    }
    // Keep the lock until the object dies: another process must not become
    // primary while the old workspace is still closing its document widgets.
}
