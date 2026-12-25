#include "PhoneLinkServer.h"

#include "PasswordVault.h"
#include "PhoneNet.h"

#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>

#include <algorithm>
#include <iterator>
#include <optional>

namespace clipitto::phone {

using phonelink::Key;

namespace {

phonelink::View view(const QByteArray& data)
{
    return {reinterpret_cast<const phonelink::Byte*>(data.constData()), size_t(data.size())};
}

QByteArray toQt(phonelink::View data)
{
    return QByteArray(reinterpret_cast<const char*>(data.data()), qsizetype(data.size()));
}

} // namespace

class PhoneLinkServer::Connection : public QObject {
public:
    Connection(PhoneLinkServer* server, QTcpSocket* socket) : QObject(server), m_owner(server), m_socket(socket), m_peer(socket->peerAddress())
    {
        socket->setParent(this);
        socket->setReadBufferSize(qint64(server->m_limits.maxRequestBytes) + 4096);
        m_timeout.setSingleShot(true);
        connect(&m_timeout, &QTimer::timeout, this, &Connection::end);
        connect(socket, &QTcpSocket::readyRead, this, &Connection::read);
        connect(socket, &QTcpSocket::disconnected, this, &Connection::end);
        m_timeout.start(server->m_limits.requestMs);
        server->m_connections.append(this);
    }
    ~Connection() override
    {
        m_socket->disconnect(this);
        m_owner->m_connections.removeOne(this);
    }

    QHostAddress peer() const { return m_peer; }

private:
    void end()
    {
        m_socket->disconnect(this);
        m_socket->abort();
        deleteLater();
    }

    void read()
    {
        if (!m_channel) {
            if (m_socket->bytesAvailable() < qint64(phonelink::kHelloSize)) {
                return;
            }
            if (!greet(m_socket->read(phonelink::kHelloSize))) {
                return end();
            }
        }
        if (m_answered) {
            return;
        }
        if (m_size == 0) {
            if (m_socket->bytesAvailable() < 4) {
                return;
            }
            m_size = qFromBigEndian<quint32>(m_socket->read(4).constData());
            if (m_size < phonelink::kSealOverhead || m_size > m_owner->m_limits.maxRequestBytes) {
                return end();
            }
        }
        if (m_socket->bytesAvailable() < qint64(m_size)) {
            return;
        }
        m_answered = true;
        const auto request = m_channel->open(view(m_socket->read(m_size)));
        if (!request) {
            return end();
        }
        m_timeout.stop();
        // Not from here, the socket's own signal: the answer can run an event loop (a keyring that asks the user), in
        // which this connection and its socket may be deleted.
        QTimer::singleShot(0, this, [this, asked = toQt(*request)] { answer(asked); });
    }

    void answer(const QByteArray& asked)
    {
        const QByteArray request = asked; // copies: the handler may run an event loop, in which this connection goes
        Key key = m_key;
        m_owner->m_handler(key, request, this, [self = QPointer<Connection>(this)](QByteArray reply) {
            if (self) {
                self->send(std::move(reply));
            }
        });
        phonelink::wipe(key);
    }

    void send(QByteArray reply)
    {
        if (reply.isEmpty()) {
            return end();
        }
        const phonelink::Bytes sealed = m_channel->seal(view(reply));
        PasswordVault::wipe(reply);
        QByteArray size(4, Qt::Uninitialized);
        qToBigEndian(quint32(sealed.size()), size.data());
        m_timeout.start(m_owner->m_limits.replyMs);
        m_socket->write(size);
        m_socket->write(toQt(sealed));
        m_socket->disconnectFromHost(); // once everything is sent
    }

    bool greet(const QByteArray& hello)
    {
        const auto& keys = m_owner->m_keys;
        const auto key = std::find_if(keys.begin(), keys.end(), [&](const Key& k) { return phonelink::helloIsFrom(view(hello), k); });
        if (key == keys.end()) {
            return false;
        }
        m_key = *key;
        QByteArray random = PasswordVault::randomBytes(32);
        Key ephemeral;
        std::copy(random.begin(), random.end(), ephemeral.begin());
        PasswordVault::wipe(random);
        auto accepted = phonelink::accept(view(hello), m_key, ephemeral);
        phonelink::wipe(ephemeral);
        if (!accepted) {
            return false;
        }
        m_channel = accepted->channel;
        m_socket->write(toQt(accepted->answer));
        return true;
    }

    PhoneLinkServer* m_owner;
    QTcpSocket* m_socket;
    QHostAddress m_peer;
    QTimer m_timeout;
    Key m_key{};
    std::optional<phonelink::Channel> m_channel;
    quint32 m_size = 0; // of the request
    bool m_answered = false;
};

PhoneLinkServer::PhoneLinkServer(Limits limits, Handler handler, QObject* parent)
    : QObject(parent), m_limits(limits), m_handler(std::move(handler)), m_peerFilter(&isLocalAddress),
      m_server(new QTcpServer(this)), m_finder(new QUdpSocket(this))
{
    // Only the local network: the system's web proxy has no part in it, and Qt would look it up on each listen().
    m_server->setProxy(QNetworkProxy::NoProxy);
    m_finder->setProxy(QNetworkProxy::NoProxy);
    connect(m_server, &QTcpServer::newConnection, this, &PhoneLinkServer::onNewConnection);
    connect(m_finder, &QUdpSocket::readyRead, this, &PhoneLinkServer::onDatagram);
}

PhoneLinkServer::~PhoneLinkServer()
{
    close();
    setKeys({});
}

bool PhoneLinkServer::listen(const QHostAddress& address, quint16 port, QString* error)
{
    if (!m_server->listen(address, port)) {
        if (error) {
            *error = m_server->errorString();
        }
        return false;
    }
    m_finder->bind(address, m_server->serverPort()); // without it the phone still knows the address it was given
    return true;
}

void PhoneLinkServer::close()
{
    m_server->close();
    m_finder->close();
    while (!m_connections.isEmpty()) {
        delete m_connections.constLast(); // takes itself off the list
    }
}

bool PhoneLinkServer::isListening() const
{
    return m_server->isListening();
}

quint16 PhoneLinkServer::port() const
{
    return m_server->serverPort();
}

void PhoneLinkServer::setKeys(std::vector<Key> keys)
{
    for (Key& key : m_keys) {
        phonelink::wipe(key);
    }
    m_keys = std::move(keys);
}

void PhoneLinkServer::onNewConnection()
{
    while (QTcpSocket* socket = m_server->nextPendingConnection()) {
        const QHostAddress peer = socket->peerAddress();
        const auto fromPeer = std::count_if(m_connections.cbegin(), m_connections.cend(), [&](const Connection* c) { return c->peer() == peer; });
        if (m_connections.size() >= m_limits.maxConnections || fromPeer >= m_limits.maxPerAddress || !m_peerFilter(socket->peerAddress())) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        new Connection(this, socket);
    }
}

void PhoneLinkServer::onDatagram()
{
    while (m_finder->hasPendingDatagrams()) {
        const QNetworkDatagram question = m_finder->receiveDatagram(phonelink::kFindSize + 1);
        if (!m_peerFilter(question.senderAddress())) {
            continue;
        }
        for (const Key& key : m_keys) {
            if (const auto here = phonelink::hereMessage(view(question.data()), key)) {
                m_finder->writeDatagram(question.makeReply(toQt(*here)));
                break;
            }
        }
    }
}

} // namespace clipitto::phone
