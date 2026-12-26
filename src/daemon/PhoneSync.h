#pragma once

#include "KeyStore.h"
#include "PhoneLinkServer.h"
#include "PhoneNet.h"

#include <QDateTime>
#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

namespace clipitto {

namespace db {
class Repository;
}

// The phone apps' PC side (docs/android-design.md, docs/ios-design.md): pairing by a code that works once, and answering a paired phone
// with the copies. One way only: nothing a phone sends changes the history. Password copies go out as they are stored,
// sealed; the vault's key goes out as it is stored, wrapped with the master password.
//
// Each phone has a key of its own, kept with its name in the system keyring (entry "phone-keys"). The port is kept in the
// database: 0 = no phone is paired, so nothing listens and the keyring is not asked. Nothing here logs names or contents.
class PhoneSync : public QObject {
    Q_OBJECT

public:
    struct Options {
        QHostAddress listenOn = QHostAddress::AnyIPv4;
        quint16 firstPort = 48211; // the first free one from here is taken when the first phone is paired
        int pairingMs = 5 * 60 * 1000;
        int startDelayMs = 3000; // the keyring is not asked in the middle of the program's start
        std::function<QList<phone::InterfaceInfo>()> interfaces = &phone::systemInterfaces;
    };
    struct Phone {
        QString name;
        phonelink::Key key{};
        QDateTime lastSync; // since ClipItTo started
    };
    static constexpr int kMaxPhones = 5;
    static constexpr int kMaxUnsaved = 500; // the newest unsaved copies; every saved copy goes besides
    static constexpr qsizetype kMaxCopyBytes = 256 * 1024;
    static constexpr qsizetype kMaxTotalBytes = 4 * 1024 * 1024; // a phone holds it several times over while it reads it

    PhoneSync(db::Repository& repo, std::shared_ptr<KeyStore> keys, Options options, QObject* parent = nullptr);
    ~PhoneSync() override;

    void setBlockedCheck(std::function<bool()> blocked) { m_blocked = std::move(blocked); }
    void start(); // listens when a phone is paired

    // The link for the QR code; empty with an error. It works for one phone and for Options::pairingMs.
    QString startPairing(QString* error);
    void stopPairing();
    bool isPairing() const { return m_pairing.isActive(); }

    const std::vector<Phone>& phones() const { return m_phones; }
    bool remove(std::size_t index, QString* error);
    QString problem() const { return m_problem; } // why a paired phone cannot reach this PC; empty when it can
    bool isListening() const { return m_server.isListening(); }
    quint16 port() const { return m_server.port(); }

signals:
    void phonePaired(const QString& name);
    void changed(); // phones, last syncs, pairing

private:
    bool load();
    void savePort(int port);
    bool save(const std::vector<Phone>& phones, QString* error);
    bool listen(quint16 port, QString* error);
    void applyKeys();
    void endPairing(); // the code stops working
    void closeIfUnused();
    QStringList addresses() const;
    using Reply = phone::PhoneLinkServer::Reply;
    class Fetch; // one phone's request for the copies
    Phone* phoneWith(const phonelink::Key& key); // null: not paired (any more)
    void answer(const phonelink::Key& key, const QByteArray& request, QObject* caller, const Reply& reply);
    QByteArray pair(const QString& name);

    db::Repository& m_repo;
    std::shared_ptr<KeyStore> m_keys;
    Options m_options;
    std::function<bool()> m_blocked;
    phone::PhoneLinkServer m_server;
    std::vector<Phone> m_phones;
    bool m_loaded = false;
    bool m_saving = false; // the keyring is writing
    QString m_problem;
    QTimer m_retry; // the start, and again after the keyring or the port failed
    QTimer m_pairing;
    phonelink::Key m_pairingKey{};
    // The history's change count when the fingerprint was made: an unchanged history is not collected again.
    qint64 m_collectedAt = -1;
    QString m_fingerprint;
};

} // namespace clipitto
