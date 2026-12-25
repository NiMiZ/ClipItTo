#pragma once

#include "PhoneLink.h"

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <vector>

class QTcpServer;
class QTcpSocket;
class QUdpSocket;

namespace clipitto::phone {

// The PC's end of the encrypted link to a paired phone (PhoneLink.h): one request and one reply per connection. A caller
// that holds none of the keys gets no byte back, and is not told why. (A recorded greeting can be sent again; its answer tells only that this PC is here.) It knows nothing about copies: `handler` answers.
class PhoneLinkServer : public QObject {
    Q_OBJECT

public:
    struct Limits {
        int maxConnections = 4;
        int maxPerAddress = 2; // one device on the network cannot keep the phones out
        int requestMs = 10000; // from connecting to the whole request
        int replyMs = 120000; // and to take the reply
        quint32 maxRequestBytes = 4096;
    };
    // Sends the answer; empty: the connection is closed without one. It may be called later, and does nothing once the
    // caller has gone.
    using Reply = std::function<void(QByteArray)>;
    // The key the caller proved to hold, and its request. `caller` lives as long as the connection: work on an answer
    // belongs to it, so that it ends when nobody waits for it any more.
    using Handler = std::function<void(const phonelink::Key& key, const QByteArray& request, QObject* caller, Reply reply)>;

    PhoneLinkServer(Limits limits, Handler handler, QObject* parent = nullptr);
    explicit PhoneLinkServer(Handler handler, QObject* parent = nullptr) : PhoneLinkServer(Limits{}, std::move(handler), parent) {}
    ~PhoneLinkServer() override;

    // TCP for the exchange and UDP for "where is my PC?", on the same port.
    bool listen(const QHostAddress& address, quint16 port, QString* error = nullptr);
    void close();
    bool isListening() const;
    quint16 port() const;

    void setKeys(std::vector<phonelink::Key> keys);
    void setPeerFilter(std::function<bool(const QHostAddress&)> filter) { m_peerFilter = std::move(filter); } // tests

private:
    class Connection;
    void onNewConnection();
    void onDatagram();

    Limits m_limits;
    Handler m_handler;
    std::vector<phonelink::Key> m_keys;
    std::function<bool(const QHostAddress&)> m_peerFilter;
    QTcpServer* m_server;
    QUdpSocket* m_finder;
    QList<Connection*> m_connections;
};

} // namespace clipitto::phone
