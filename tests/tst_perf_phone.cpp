// A paired phone fetches the copies while the user works: the window must not stall. The phone runs on its own thread, so
// only the PC's work counts. Texts here are synthetic.
#include "FakeKeyStore.h"
#include "PasswordVault.h"
#include "PhoneLink.h"
#include "PhoneSync.h"
#include "StallWatchdog.h"
#include "TestDb.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QScopeGuard>
#include <QTest>
#include <QtEndian>

#include <algorithm>
#include <atomic>
#include <thread>

using namespace clipitto;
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

Key keyFrom(const QByteArray& bytes)
{
    Key key{};
    std::copy_n(bytes.begin(), std::min<qsizetype>(bytes.size(), qsizetype(key.size())), key.begin());
    return key;
}

// One request, as the app makes it, with blocking calls. Empty when it failed.
QByteArray ask(quint16 port, const Key& shared, const QByteArray& request)
{
    const Key ephemeral = keyFrom(PasswordVault::randomBytes(32));
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    socket.connectToHost(QHostAddress::LocalHost, port);
    const auto read = [&](qint64 bytes) {
        while (socket.bytesAvailable() < bytes) {
            if (!socket.waitForReadyRead(20000)) {
                return QByteArray();
            }
        }
        return socket.read(bytes);
    };
    if (!socket.waitForConnected(5000)) {
        return {};
    }
    socket.write(toQt(phonelink::hello(shared, ephemeral)));
    auto channel = phonelink::finish(view(read(phonelink::kAnswerSize)), shared, ephemeral);
    if (!channel) {
        return {};
    }
    const QByteArray sealed = toQt(channel->seal(view(request)));
    QByteArray size(4, 0);
    qToBigEndian(quint32(sealed.size()), size.data());
    socket.write(size + sealed);
    const QByteArray length = read(4);
    if (length.size() != 4) {
        return {};
    }
    const auto plain = channel->open(view(read(qFromBigEndian<quint32>(length.constData()))));
    return plain ? toQt(*plain) : QByteArray();
}

} // namespace

class TestPerfPhone : public QObject {
    Q_OBJECT

private slots:
    void aFetchDoesNotStallTheWindow_data()
    {
        QTest::addColumn<int>("copies");
        QTest::addColumn<int>("length");
        QTest::addColumn<int>("passwords");
        QTest::newRow("usual history") << 500 << 200 << 50;
        QTest::newRow("many small saved copies") << 10000 << 60 << 1000;
        QTest::newRow("as much as fits") << 4000 << 1200 << 200;
    }

    void aFetchDoesNotStallTheWindow()
    {
        QFETCH(int, copies);
        QFETCH(int, length);
        QFETCH(int, passwords);
        TestDb t;
        PasswordVault vault;
        vault.load(PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        vault.setMatchCost({64, 1});
        t.repo->saveVault(*vault.stored());
        for (int i = 0; i < passwords; ++i) {
            t.repo->ingestSecret(vault.seal("pw" + QByteArray::number(i)), QStringLiteral("secret:%1").arg(i), QStringLiteral("App"), {});
        }
        for (int i = 0; i < copies; ++i) {
            const qint64 id = t.repo->ingest(QStringLiteral("copy %1 ").arg(i).leftJustified(length, QLatin1Char('x'))).id;
            t.db.exec(("UPDATE clips SET is_favorite = 1 WHERE id = " + std::to_string(id)).c_str());
        }

        // Paired already: the key is in the keyring and the port in the database.
        const QByteArray key = PasswordVault::randomBytes(32);
        auto keys = std::make_shared<FakeKeyStore>();
        keys->write(QJsonDocument(QJsonArray{QJsonObject{{"name", "Pixel"}, {"key", QString::fromLatin1(key.toBase64())}}}).toJson(), nullptr);
        PhoneSync::Options o;
        o.listenOn = QHostAddress::LocalHost;
        o.startDelayMs = 0;
        t.repo->setPhoneSyncPort(48911);
        PhoneSync sync(*t.repo, keys, o);
        QTRY_VERIFY(sync.isListening());

        QByteArray reply;
        std::atomic<bool> finished = false;
        StallWatchdog wd;
        std::thread phone([&] {
            reply = ask(sync.port(), keyFrom(key), R"({"op":"sync","have":""})");
            finished = true;
        });
        const auto join = qScopeGuard([&] { phone.join(); });
        QTRY_VERIFY_WITH_TIMEOUT(finished, 30000);
        const bool smooth = wd.report(qPrintable(QStringLiteral("phone fetch: %1").arg(QString::fromLatin1(QTest::currentDataTag()))));
        const QJsonObject data = QJsonDocument::fromJson(reply).object()["data"].toObject();
        QCOMPARE(data["passwords"].toArray().size(), passwords);
        QCOMPARE(data["copies"].toArray().size() + data["left"].toInt(), copies);
        QVERIFY(smooth);
    }
};

QTEST_MAIN(TestPerfPhone)
#include "tst_perf_phone.moc"
