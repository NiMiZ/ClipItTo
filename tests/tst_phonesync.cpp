// The PC's side of the Android app (PhoneSync, PhoneLinkServer) and the protocol both sides compile (PhoneLink): a real
// client over the loopback plays the phone, and opens a password copy the way the app does.
#include "FakeKeyStore.h"
#include "PairedPhones.h"
#include "PasswordVault.h"
#include "PhoneSync.h"
#include "QrImage.h"
#include "TestDb.h"

#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTest>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QtEndian>

using namespace clipitto;
using phonelink::Bytes;
using phonelink::Key;
using phonelink::View;

namespace {

View view(const QByteArray& data)
{
    return {reinterpret_cast<const phonelink::Byte*>(data.constData()), size_t(data.size())};
}

QByteArray toQt(View data)
{
    return QByteArray(reinterpret_cast<const char*>(data.data()), qsizetype(data.size()));
}

Key keyOf(char fill)
{
    Key key;
    key.fill(phonelink::Byte(fill));
    return key;
}

Key toKey(const QByteArray& data)
{
    Key key{};
    std::copy_n(data.begin(), qMin<qsizetype>(data.size(), 32), key.begin());
    return key;
}

QByteArray fromBase32(const QString& text)
{
    QByteArray out;
    quint32 bits = 0;
    int count = 0;
    for (const QChar c : text) {
        bits = (bits << 5) | quint32(QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ234567").indexOf(c));
        count += 5;
        if (count >= 8) {
            count -= 8;
            out += char(bits >> count);
        }
    }
    return out;
}

QByteArray json(const QJsonObject& o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QPointer<QTcpSocket> g_client; // the connection of the ask() that is running

// What the app does for one request. Empty: the PC closed the connection.
QByteArray ask(quint16 port, const Key& shared, const QByteArray& request)
{
    const Key ephemeral = toKey(PasswordVault::randomBytes(32));
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    g_client = &socket;
    QByteArray in;
    QObject::connect(&socket, &QTcpSocket::readyRead, &socket, [&] { in += socket.readAll(); });
    socket.connectToHost(QHostAddress::LocalHost, port);
    const auto wait = [&](qsizetype bytes) {
        return QTest::qWaitFor([&] { return in.size() >= bytes || socket.state() == QTcpSocket::UnconnectedState; }, 10000)
            && in.size() >= bytes;
    };
    if (!QTest::qWaitFor([&] { return socket.state() == QTcpSocket::ConnectedState; }, 5000)) {
        return {};
    }
    socket.write(toQt(phonelink::hello(shared, ephemeral)));
    if (!wait(phonelink::kAnswerSize)) {
        return {};
    }
    auto channel = phonelink::finish(view(in.first(phonelink::kAnswerSize)), shared, ephemeral);
    if (!channel) {
        return {};
    }
    const QByteArray sealed = toQt(channel->seal(view(request)));
    QByteArray size(4, 0);
    qToBigEndian(quint32(sealed.size()), size.data());
    socket.write(size + sealed);
    in.remove(0, phonelink::kAnswerSize);
    if (!wait(4)) {
        return {};
    }
    const qsizetype length = qFromBigEndian<quint32>(in.constData());
    if (!wait(4 + length)) {
        return {};
    }
    const auto plain = channel->open(view(in.mid(4, length)));
    return plain ? toQt(*plain) : QByteArray();
}

struct Rig {
    TestDb t;
    std::shared_ptr<FakeKeyStore> keys = std::make_shared<FakeKeyStore>();
    std::unique_ptr<PhoneSync> sync;

    Rig() { restart(); }

    static PhoneSync::Options options()
    {
        PhoneSync::Options o;
        o.listenOn = QHostAddress::LocalHost;
        o.firstPort = 0;
        o.startDelayMs = 0;
        o.interfaces = [] {
            phone::InterfaceInfo wifi;
            wifi.name = QStringLiteral("wlan0");
            wifi.addresses = {QHostAddress(QStringLiteral("192.168.1.20"))};
            return QList<phone::InterfaceInfo>{wifi};
        };
        return o;
    }

    void restart()
    {
        sync.reset();
        sync = std::make_unique<PhoneSync>(*t.repo, keys, options());
    }

    Key code()
    {
        QString error;
        const QString link = sync->startPairing(&error);
        if (link.isEmpty()) {
            qFatal("no pairing code: %s", qPrintable(error));
        }
        return phonelink::pairingKey(view(fromBase32(QUrlQuery(QUrl(link)).queryItemValue(QStringLiteral("s")))));
    }

    QJsonObject request(const Key& key, const QJsonObject& o)
    {
        return QJsonDocument::fromJson(ask(sync->port(), key, json(o))).object();
    }

    Key pair(const QString& name = QStringLiteral("Pixel"))
    {
        const QJsonObject reply = request(code(), {{"op", "pair"}, {"name", name}});
        return toKey(QByteArray::fromBase64(reply["key"].toString().toLatin1()));
    }

    QJsonObject fetch(const Key& key, const QString& have = {}) { return request(key, {{"op", "sync"}, {"have", have}}); }
};

} // namespace

class TestPhoneSync : public QObject {
    Q_OBJECT

private slots:
    void bothSidesAgreeAndNobodyElse()
    {
        const Key shared = keyOf(1);
        const Bytes hello = phonelink::hello(shared, keyOf(2));
        QVERIFY(phonelink::helloIsFrom(hello, shared));
        QVERIFY(!phonelink::helloIsFrom(hello, keyOf(9)));
        QVERIFY(!phonelink::accept(hello, keyOf(9), keyOf(3)));
        auto pc = phonelink::accept(hello, shared, keyOf(3));
        QVERIFY(pc.has_value());
        QVERIFY(!phonelink::finish(pc->answer, keyOf(9), keyOf(2))); // a PC without the key is not believed
        auto phone = phonelink::finish(pc->answer, shared, keyOf(2));
        QVERIFY(phone.has_value());

        const Bytes first = phone->seal(view("one"));
        const Bytes second = phone->seal(view("two"));
        QVERIFY(!pc->channel.open(second)); // out of order
        QCOMPARE(toQt(*pc->channel.open(first)), QByteArray("one"));
        QVERIFY(!pc->channel.open(first)); // repeated
        Bytes changed = second;
        changed.back() ^= 1;
        QVERIFY(!pc->channel.open(changed));
        QCOMPARE(toQt(*pc->channel.open(second)), QByteArray("two"));
        QCOMPARE(toQt(*phone->open(pc->channel.seal(view("back")))), QByteArray("back"));
        QVERIFY(!pc->channel.open(Bytes(3)));

        Bytes bad = hello; // an ephemeral key of zeros: no shared secret
        std::fill(bad.begin() + 4, bad.begin() + 36, phonelink::Byte(0));
        QVERIFY(!phonelink::accept(bad, shared, keyOf(3)));
    }

    void thePhoneOpensWhatTheVaultSealed()
    {
        const PasswordVault::Stored stored = PasswordVault::create("master", {64, 1});
        PasswordVault vault;
        vault.load(stored);
        const QByteArray sealed = vault.seal("hunter2 \xc3\xa9");
        const auto unwrap = [&](const QByteArray& password) {
            return phonelink::unwrapVault(view(password), view(stored.salt), stored.kdfBlocks, stored.kdfPasses,
                                          view(stored.wrappedSecret));
        };
        QVERIFY(!unwrap("wrong"));
        const auto secret = unwrap("master");
        QVERIFY(secret.has_value());
        QCOMPARE(toQt(phonelink::publicKeyOf(*secret)), stored.publicKey);
        QCOMPARE(toQt(*phonelink::openSealed(*secret, view(sealed))), QByteArray("hunter2 \xc3\xa9"));
        QVERIFY(!phonelink::openSealed(keyOf(5), view(sealed)));
        QVERIFY(!phonelink::openSealed(*secret, view(sealed.first(40))));
        QVERIFY(!phonelink::unwrapVault(view("master"), view(stored.salt), 0xffffffff, 1, view(stored.wrappedSecret)));
    }

    void aCodePairsOnePhoneOnce()
    {
        Rig r;
        QVERIFY(!r.sync->isListening()); // nothing listens before a phone is paired
        QCOMPARE(r.keys->reads, 0); // and the keyring is not asked
        QSignalSpy paired(r.sync.get(), &PhoneSync::phonePaired);
        const Key code = r.code();
        QVERIFY(r.sync->isListening());
        QVERIFY(r.request(code, {{"op", "sync"}}).isEmpty()); // a code can only pair
        const QJsonObject reply = r.request(code, {{"op", "pair"}, {"name", "Pixel\n8"}});
        QCOMPARE(reply["key"].toString().size(), 44);
        QCOMPARE(paired.count(), 1);
        QCOMPARE(r.sync->phones().size(), size_t(1));
        QCOMPARE(r.sync->phones().front().name, QStringLiteral("Pixel 8"));
        QVERIFY(ask(r.sync->port(), code, json({{"op", "pair"}, {"name", "Thief"}})).isEmpty());
        QCOMPARE(r.sync->phones().size(), size_t(1));
        const Key key = toKey(QByteArray::fromBase64(reply["key"].toString().toLatin1()));
        QVERIFY(r.request(key, {{"op", "pair"}, {"name", "Again"}}).isEmpty()); // a phone can only sync
        QVERIFY(ask(r.sync->port(), keyOf(7), json({{"op", "sync"}})).isEmpty());
    }

    void anUnusedCodeStopsListening()
    {
        Rig r;
        r.code();
        r.sync->stopPairing();
        QVERIFY(!r.sync->isListening());
        QCOMPARE(r.t.repo->phoneSyncPort(), 0);
    }

    void aPairedPhoneIsKnownAfterARestart()
    {
        Rig r;
        const Key key = r.pair();
        r.t.repo->ingest(QStringLiteral("hello"));
        const quint16 port = r.sync->port();
        r.restart();
        QTRY_VERIFY(r.sync->isListening());
        QCOMPARE(r.sync->port(), port);
        QCOMPARE(r.fetch(key)["data"].toObject()["copies"].toArray().size(), 1);
        QVERIFY(r.sync->phones().front().lastSync.isValid());

        QString error;
        QVERIFY(r.sync->remove(0, &error));
        QVERIFY(!r.sync->isListening());
        QVERIFY(!r.keys->stored.has_value());
        QCOMPARE(r.t.repo->phoneSyncPort(), 0);
    }

    void onlyWhatMayLeaveIsSent()
    {
        Rig r;
        db::Repository& repo = *r.t.repo;
        PasswordVault vault;
        const PasswordVault::Stored stored = PasswordVault::create("master", {64, 1});
        vault.load(stored);
        repo.saveVault(stored);
        const qint64 kept = repo.ingest(QStringLiteral("kept")).id;
        repo.setGroup(kept, QStringLiteral("Work"));
        repo.setNote(kept, QStringLiteral("a note"));
        repo.setPasteOnce(repo.ingest(QStringLiteral("once")).id, true);
        CopyMarks marks;
        marks.forgetAt = QDateTime::currentDateTimeUtc().addSecs(600);
        repo.ingestCopy(QStringLiteral("forgotten soon"), {}, 100, marks);
        repo.ingest(QString(PhoneSync::kMaxCopyBytes + 1, QLatin1Char('x')));
        repo.ingestSecret(vault.seal("hunter2"), QStringLiteral("secret:1"), QStringLiteral("Bank"), {});

        const Key key = r.pair();
        const QByteArray raw = ask(r.sync->port(), key, json({{"op", "sync"}}));
        QVERIFY(!raw.contains("hunter2") && !raw.contains("once\"") && !raw.contains("forgotten soon"));
        const QJsonObject reply = QJsonDocument::fromJson(raw).object();
        const QJsonObject data = reply["data"].toObject();
        const QJsonObject copy = data["copies"].toArray().at(0).toObject();
        const QJsonObject password = data["passwords"].toArray().at(0).toObject();
        QCOMPARE(data["copies"].toArray().size(), 1);
        QCOMPARE(copy["text"].toString(), QStringLiteral("kept"));
        QCOMPARE(copy["group"].toString(), QStringLiteral("Work"));
        QCOMPARE(copy["note"].toString(), QStringLiteral("a note"));
        QCOMPARE(data["left"].toInt(), 1);
        QCOMPARE(password["note"].toString(), QStringLiteral("Bank"));
        QCOMPARE(reply["addresses"].toArray().at(0).toString(), QStringLiteral("192.168.1.20"));

        // As the app opens it.
        const auto bytes = [](const QJsonValue& v) { return QByteArray::fromBase64(v.toString().toLatin1()); };
        const QJsonObject v = data["vault"].toObject();
        const auto secret = phonelink::unwrapVault(view("master"), view(bytes(v["salt"])), quint32(v["blocks"].toInt()),
                                                   quint32(v["passes"].toInt()), view(bytes(v["wrapped"])));
        QVERIFY(secret.has_value());
        QCOMPARE(toQt(*phonelink::openSealed(*secret, view(bytes(password["sealed"])))), QByteArray("hunter2"));
    }

    void anUnchangedHistoryIsNotSentAgain()
    {
        Rig r;
        const Key key = r.pair();
        r.t.repo->ingest(QStringLiteral("one"));
        const QString have = r.fetch(key)["fingerprint"].toString();
        QCOMPARE(have.size(), 64);
        QVERIFY(!r.fetch(key, have).contains("data"));
        r.t.repo->ingest(QStringLiteral("two"));
        const QJsonObject next = r.fetch(key, have);
        QCOMPARE(next["data"].toObject()["copies"].toArray().size(), 2);
        QVERIFY(r.fetch(key, QStringLiteral("something else")).contains("data")); // the phone lost its copy
    }

    void aPhoneFindsAPcWhoseAddressChanged()
    {
        Rig r;
        const Key key = r.pair();
        QUdpSocket phone;
        phone.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(phone.bind(QHostAddress::LocalHost, 0));
        const QByteArray nonce = PasswordVault::randomBytes(phonelink::kNonceSize);
        phone.writeDatagram(toQt(phonelink::findMessage(keyOf(7), view(nonce))), QHostAddress::LocalHost, r.sync->port());
        phone.writeDatagram("junk", QHostAddress::LocalHost, r.sync->port());
        phone.writeDatagram(toQt(phonelink::findMessage(key, view(nonce))), QHostAddress::LocalHost, r.sync->port());
        QTRY_VERIFY(phone.hasPendingDatagrams());
        const QByteArray here = phone.receiveDatagram().data();
        QVERIFY(phonelink::isHere(view(here), key, view(nonce)));
        QVERIFY(!phonelink::isHere(view(here), key, view(PasswordVault::randomBytes(phonelink::kNonceSize))));
        QTest::qWait(50);
        QVERIFY(!phone.hasPendingDatagrams()); // the strangers got no answer
    }

    void aPhoneThatLeavesWhileTheKeyringAsks()
    {
        Rig r;
        const Key code = r.code();
        r.keys->duringWrite = [&] {
            g_client->abort();
            QTest::qWait(100); // the connection and its socket are deleted in here
            QString error;
            QVERIFY(r.sync->startPairing(&error).isEmpty()); // one change at a time
            QVERIFY(!error.isEmpty());
        };
        QVERIFY(ask(r.sync->port(), code, json({{"op", "pair"}, {"name", "Pixel"}})).isEmpty());
        QTRY_COMPARE(r.sync->phones().size(), size_t(1)); // it is in the list, to be removed there
        r.keys->duringWrite = {};
        QCOMPARE(r.fetch(r.pair())["data"].toObject()["copies"].toArray().size(), 0); // and the next one works
    }

    // The copies are read in slices: what is wiped meanwhile (the panic key) must not go out any more.
    void whatIsWipedDuringAFetchIsNotSent()
    {
        Rig r;
        const Key key = r.pair();
        for (int i = 0; i < 3000; ++i) {
            const qint64 id = r.t.repo->ingest(QStringLiteral("copy %1").arg(i)).id;
            r.t.repo->setFavorite(id, true);
        }
        bool wipedInTime = false;
        QTimer::singleShot(10, r.sync.get(), [&] {
            wipedInTime = !r.sync->phones().front().lastSync.isValid();
            r.t.repo->clearHistory(true, true);
        });
        const QJsonObject data = r.fetch(key)["data"].toObject();
        QVERIFY(data.contains("copies"));
        if (wipedInTime) {
            QCOMPARE(data["copies"].toArray().size(), 0);
        }
        QCOMPARE(r.fetch(key)["data"].toObject()["copies"].toArray().size(), 0);
    }

    void aPhoneRemovedDuringAFetchGetsNothing()
    {
        Rig r;
        const Key key = r.pair();
        r.t.repo->ingest(QStringLiteral("a copy"));
        QTimer remove;
        connect(&remove, &QTimer::timeout, this, [&] {
            if (g_client && g_client->state() == QTcpSocket::ConnectedState && !r.sync->phones().empty()) {
                QString error;
                r.sync->remove(0, &error);
            }
        });
        remove.start(0);
        QVERIFY(ask(r.sync->port(), key, json({{"op", "sync"}})).isEmpty());
    }

    void aConversionKeepsTheDatabaseToItself()
    {
        Rig r;
        bool converting = false;
        r.sync->setBlockedCheck([&] { return converting; });
        const Key code = r.code();
        r.keys->duringWrite = [&] { converting = true; };
        QVERIFY(r.request(code, {{"op", "pair"}, {"name", "Pixel"}}).contains("key"));
        QCOMPARE(r.t.repo->phoneSyncPort(), 0);
        converting = false;
        QTRY_COMPARE(r.t.repo->phoneSyncPort(), int(r.sync->port()));
    }

    void aKeyringThatFailsPairsNothing()
    {
        Rig r;
        const Key code = r.code();
        r.keys->failWrites = true;
        QCOMPARE(r.request(code, {{"op", "pair"}, {"name", "Pixel"}})["error"].toString(), QStringLiteral("keyring"));
        QVERIFY(r.sync->phones().empty());
        QCOMPARE(r.t.repo->phoneSyncPort(), 0);
        QTRY_VERIFY(!r.sync->isListening());

        r.keys->isAvailable = false;
        r.restart();
        QString error;
        QVERIFY(r.sync->startPairing(&error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void strangersAndSilenceAreDropped()
    {
        phone::PhoneLinkServer::Limits limits;
        limits.requestMs = 2000; // also what a valid phone gets below, on a busy test machine
        limits.maxConnections = 1;
        int asked = 0;
        phone::PhoneLinkServer server(limits, [&](const Key&, const QByteArray&, QObject*, const auto& reply) { ++asked; reply(QByteArray("x")); });
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.setKeys({keyOf(1)});
        QTcpSocket silent;
        silent.setProxy(QNetworkProxy::NoProxy);
        silent.connectToHost(QHostAddress::LocalHost, server.port());
        QTRY_COMPARE(silent.state(), QTcpSocket::ConnectedState);
        QTRY_COMPARE_WITH_TIMEOUT(silent.state(), QTcpSocket::UnconnectedState, 5000);
        QCOMPARE(ask(server.port(), keyOf(1), "hi"), QByteArray("x"));
        QVERIFY(ask(server.port(), keyOf(1), QByteArray(5000, 'x')).isEmpty()); // too long
        server.setPeerFilter([](const QHostAddress&) { return false; });
        QVERIFY(ask(server.port(), keyOf(1), "hi").isEmpty());
        QCOMPARE(asked, 1);
    }

    // Not a test: a PC with made-up copies for trying the Android app in the emulator, which reaches this computer as
    // 10.0.2.2. CLIPITTO_SERVE_PHONE is a file for the pairing link; master password "master"; ends when the file is deleted.
    void serveThePhoneApp()
    {
        const QString path = qEnvironmentVariable("CLIPITTO_SERVE_PHONE");
        if (path.isEmpty()) {
            QSKIP("only by hand: set CLIPITTO_SERVE_PHONE");
        }
        Rig r;
        db::Repository& repo = *r.t.repo;
        if (qEnvironmentVariableIsSet("CLIPITTO_SERVE_LAN")) { // as ClipItTo itself does: for the iPhone simulator
            PhoneSync::Options options;
            options.pairingMs = 60 * 60 * 1000; // a slow Mac needs more than the usual 5 minutes to get to the test
            r.sync = std::make_unique<PhoneSync>(repo, r.keys, options);
        }
        r.t.clock = QDateTime::currentDateTimeUtc().addSecs(-3600);
        PasswordVault vault;
        const PasswordVault::Stored stored = PasswordVault::create("master");
        vault.load(stored);
        repo.saveVault(stored);
        for (int i = 1; i <= 30; ++i) {
            repo.ingest(QStringLiteral("Copy number %1\nwith a second line").arg(i));
        }
        repo.setGroup(repo.ingest(QStringLiteral("ssh admin@db-01")).id, QStringLiteral("Work/Servers"));
        repo.ingestSecret(vault.seal("hunter2 \xc3\xa9"), QStringLiteral("secret:1"), QStringLiteral("Example Bank"), {});
        repo.ingestSecret(vault.seal("correct horse"), QStringLiteral("secret:2"), QStringLiteral("Example Mail"), {});
        QString error;
        const auto writeLink = [&] {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const QString link = r.sync->startPairing(&error);
            file.write(link.toUtf8());
            // What the emulator's camera sees (-camera-back imagefile:<path>.png): the code, small, turned and not alone.
            // 10.0.2.2 is this PC, seen from the emulator.
            const QString there = QString(link).replace(QRegularExpression(QStringLiteral("a=[^&]*")), QStringLiteral("a=10.0.2.2"));
            QImage seen(960, 1280, QImage::Format_RGB32); // the emulator shows a part of it: left, middle height
            seen.fill(QColor(120, 130, 125));
            QPainter painter(&seen);
            painter.fillRect(60, 380, 800, 560, QColor(235, 235, 240));
            painter.translate(280, 640);
            painter.rotate(12);
            const QImage code = ui::qrImage(there, 260);
            painter.drawImage(-code.width() / 2, -code.height() / 2, code);
            painter.end();
            QVERIFY(seen.save(path + QStringLiteral(".png")));
        };
        writeLink();
        QFile more(path + QStringLiteral(".copy")); // its text becomes a copy: to see a change arrive
        for (int i = 0; i < 60 * 60 && QFile::exists(path); ++i) {
            QTest::qWait(500);
            if (more.exists() && more.open(QIODevice::ReadOnly)) {
                repo.ingest(QString::fromUtf8(more.readAll()));
                more.remove();
            }
        }
    }

    void theWindowShowsTheCodeAndThePhones()
    {
        Rig r;
        bool allowed = false;
        ui::PairedPhonesSupport support{
            .phones = [&] {
                QStringList names;
                for (const auto& p : r.sync->phones()) {
                    names << p.name;
                }
                return names;
            },
            .problem = [&] { return r.sync->problem(); },
            .remove = [&](int i, QString* e) { return r.sync->remove(size_t(i), e); },
            .startPairing = [&](QString* e) { return r.sync->startPairing(e); },
            .stopPairing = [&] { r.sync->stopPairing(); },
            .pairing = [&] { return r.sync->isPairing(); },
            .authorize = [&](QWidget*, std::function<void()> proceed) {
                if (allowed) {
                    proceed();
                }
            },
            .onChange = [&](QObject* c, std::function<void()> f) { connect(r.sync.get(), &PhoneSync::changed, c, std::move(f)); },
            .onPaired = [&](QObject* c, std::function<void(const QString&)> f) {
                connect(r.sync.get(), &PhoneSync::phonePaired, c, std::move(f));
            },
        };
        {
            ui::PairedPhonesDialog dialog(support);
            dialog.pairButton()->click();
            QVERIFY(!r.sync->isPairing() && dialog.codeLabel()->text().isEmpty()); // no master password, no code
            allowed = true;
            dialog.pairButton()->click();
            QVERIFY(!dialog.qrLabel()->pixmap().isNull());
            const QString typed = dialog.codeLabel()->text();
            QVERIFY(typed.contains(QStringLiteral("192.168.1.20:%1").arg(r.sync->port())));
            const QString code = typed.section(QStringLiteral("Code: "), 1).remove(QLatin1Char(' '));
            QCOMPARE(code.size(), 26);
            r.request(phonelink::pairingKey(view(fromBase32(code))), {{"op", "pair"}, {"name", "Pixel"}});
            QCOMPARE(dialog.list()->count(), 1);
            QVERIFY(dialog.codeLabel()->text().isEmpty()); // used: gone from the screen
            QVERIFY(dialog.statusLabel()->text().contains(QStringLiteral("Pixel")));
            bool yes = false;
            dialog.setConfirm([&](QWidget*, const QString&) { return yes; });
            dialog.list()->setCurrentRow(0);
            dialog.removeButton()->click();
            QCOMPARE(dialog.list()->count(), 1);
            yes = true;
            dialog.removeButton()->click();
            QCOMPARE(dialog.list()->count(), 0);
            dialog.pairButton()->click();
            QVERIFY(!dialog.codeLabel()->text().isEmpty());
            r.sync->stopPairing(); // as when its 5 minutes are over
            QVERIFY(dialog.codeLabel()->text().isEmpty() && dialog.qrLabel()->pixmap().isNull());
            QVERIFY(dialog.statusLabel()->text().contains(QStringLiteral("no longer works")));
            // The keyring refuses the key of the phone that used the code.
            dialog.pairButton()->click();
            const QString used = dialog.codeLabel()->text().section(QStringLiteral("Code: "), 1).remove(QLatin1Char(' '));
            r.keys->isAvailable = false;
            r.request(phonelink::pairingKey(view(fromBase32(used))), {{"op", "pair"}, {"name", "Pixel"}});
            r.keys->isAvailable = true;
            QVERIFY(dialog.codeLabel()->text().isEmpty());
            QVERIFY(dialog.statusLabel()->text().contains(QStringLiteral("no longer works")));
            dialog.pairButton()->click();
            QVERIFY(r.sync->isPairing());
        }
        QVERIFY(!r.sync->isPairing()); // closed: the code is dead
    }
};

QTEST_MAIN(TestPhoneSync)
#include "tst_phonesync.moc"
