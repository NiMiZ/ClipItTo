#include "LocalControlChannel.h"

#include "Previews.h"

#include "ClipFilter.h"

#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace clipitto::localipc {

#ifdef Q_OS_WIN
namespace {

// One start at a time for this server name, in the whole Windows session: a second process waits here until the first
// listens. Without it, two versions starting at sign-in could both find nobody and both listen.
class StartLock {
public:
    explicit StartLock(const QString& serverName)
        : m_mutex(CreateMutexW(nullptr, FALSE, reinterpret_cast<LPCWSTR>((QStringLiteral("Local\\") + serverName + QStringLiteral("-start")).utf16())))
    {
        if (m_mutex) {
            const DWORD got = WaitForSingleObject(m_mutex, 5000);
            m_held = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED; // abandoned: the other one ended while it had it
        }
    }
    ~StartLock()
    {
        if (m_held) {
            ReleaseMutex(m_mutex);
        }
        if (m_mutex) {
            CloseHandle(m_mutex);
        }
    }
    Q_DISABLE_COPY_MOVE(StartLock)

private:
    HANDLE m_mutex;
    bool m_held = false;
};

} // namespace
#endif

LocalControlChannel::LocalControlChannel(QString serverName, QObject* parent)
    : ControlChannel(parent)
    , m_serverName(std::move(serverName))
    , m_server(new QLocalServer(this))
{
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, &LocalControlChannel::onNewConnection);
}

LocalControlChannel::~LocalControlChannel() = default;

ControlChannel::StartResult LocalControlChannel::start(QString* error)
{
#ifdef Q_OS_WIN
    const StartLock lock(m_serverName);
#endif
    // Ask first: on Windows two servers may listen on one pipe name, so listen() alone
    // cannot tell us that another instance is running.
    {
        QLocalSocket probe;
        probe.connectToServer(m_serverName);
        if (probe.waitForConnected(500)) {
            if (error) {
                *error = QStringLiteral("another ClipItTo daemon is listening on %1").arg(m_serverName);
            }
            return StartResult::AlreadyRunning;
        }
    }
    if (m_server->listen(m_serverName)) {
        return StartResult::Ok;
    }
    // Nobody answered, so a leftover Unix socket file from a crashed daemon is in the way.
    if (m_server->serverError() == QAbstractSocket::AddressInUseError) {
        QLocalServer::removeServer(m_serverName);
        if (m_server->listen(m_serverName)) {
            return StartResult::Ok;
        }
    }
    if (error) {
        *error = QStringLiteral("cannot listen on %1: %2").arg(m_serverName, m_server->errorString());
    }
    return StartResult::Failed;
}

void LocalControlChannel::onNewConnection()
{
    while (QLocalSocket* socket = m_server->nextPendingConnection()) {
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    }
}

void LocalControlChannel::onReadyRead(QLocalSocket* socket)
{
    while (socket->canReadLine()) {
        const QByteArray line = socket->readLine().trimmed();
        if (line.isEmpty()) {
            continue;
        }
        QString error;
        const auto request = decodeRequest(line, &error);
        if (request && request->method == QLatin1String("SelfTest")) {
            // Answered when the checks are done; the connection stays open until then.
            runSelfTest([guard = QPointer<QLocalSocket>(socket)](const QVariantMap& result) {
                if (guard) {
                    guard->write(encodeReply({true, QJsonObject::fromVariantMap(result), {}}));
                    guard->flush();
                }
            });
            continue;
        }
        socket->write(encodeReply(request ? dispatch(*request) : Reply{false, {}, error}));
        // Out to the operating system now: Quit makes the daemon exit on the next event-loop
        // turn, and a reply still in our buffer would be lost (a Unix socket, unlike a pipe,
        // shows the client "remote closed" then).
        socket->flush();
    }
    if (socket->bytesAvailable() > kMaxLineBytes) {
        socket->write(encodeReply({false, {}, QStringLiteral("request too large")}));
        socket->disconnectFromServer();
    }
}

Reply LocalControlChannel::dispatch(const Request& request)
{
    const QString& m = request.method;
    const QString firstArg = request.args.at(0).toString();
    if (m == QLatin1String("Toggle")) {
        emit toggleRequested(firstArg);
    } else if (m == QLatin1String("Show")) {
        emit showRequested(firstArg);
    } else if (m == QLatin1String("Hide")) {
        emit hideRequested();
    } else if (m == QLatin1String("Ingest")) {
        QStringList mimeTypes;
        for (const QJsonValue& v : request.args.at(1).toArray()) {
            mimeTypes << v.toString();
        }
        // Copies marked by a password manager become password copies: the Windows daemon
        // captures them itself, so none is accepted from a socket client.
        if (ClipFilter::isSensitive(mimeTypes)) {
            return {false, {}, QStringLiteral("marked copies are not accepted")};
        }
        // The labels for a copied file list and for the source app are the GNOME extension's alone.
        emit ingestRequested(firstArg, ClipFilter::withoutSource(preview::withoutFilesMimeType(mimeTypes)));
    } else if (m == QLatin1String("ReloadConfig")) {
        emit reloadRequested();
    } else if (m == QLatin1String("SyncNow")) {
        emit syncRequested();
    } else if (m == QLatin1String("LockPasswords")) {
        emit lockPasswordsRequested();
    } else if (m == QLatin1String("Panic")) {
        emit panicRequested();
    } else if (m == QLatin1String("ReceiveFromPhone")) {
        emit phoneRequested();
    } else if (m == QLatin1String("TranslateSelection")) {
        emit translateSelectionRequested();
    } else if (m == QLatin1String("TranslateText")) {
        emit translateTextRequested(firstArg);
    } else if (m == QLatin1String("Quit")) {
        // Reply first; quitting tears down this socket.
        QTimer::singleShot(0, this, &ControlChannel::quitRequested);
    } else if (m == QLatin1String("Assistant")) {
        QStringList args;
        for (const QJsonValue& v : request.args.at(1).toArray()) {
            args << v.toString();
        }
        return {true, QJsonObject::fromVariantMap(assistant(firstArg, args)), {}};
    } else if (m == QLatin1String("Status")) {
        return {true, QJsonObject::fromVariantMap(status()), {}};
    } else {
        return {false, {}, QStringLiteral("unknown method %1").arg(m)};
    }
    return {true, {}, {}};
}

} // namespace clipitto::localipc
