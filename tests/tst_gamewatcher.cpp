// "Ignore while gaming": the decision (GameMode.h) and the watcher with a fake full-screen probe and a fake zNiM.

#include "GameMode.h"
#include "GameWatcher.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTest>
#include <QUuid>

using namespace clipitto;

namespace {

QString uniqueName()
{
    // Short: a Unix socket path holds about 100 characters, and the temporary folder on macOS already takes half.
    return QStringLiteral("cg-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
}

} // namespace

class TestGameWatcher : public QObject {
    Q_OBJECT

private slots:
    void onlyStatusLinesSayWhichGameRuns()
    {
        using gamemode::znimGame;
        QCOMPARE(znimGame(R"({"v":1,"device":"connected","game":"cs2.exe"})"), std::optional<QString>(QStringLiteral("cs2.exe")));
        QCOMPARE(znimGame(R"({"v":1,"device":"connected","game":""})"), std::optional<QString>(QString()));
        QCOMPARE(znimGame(R"({"v":1,"device":"connected"})"), std::optional<QString>(QString())); // an older zNiM
        QVERIFY(!znimGame(R"({"reply":"setProfile","ok":true,"name":"x"})"));
        QVERIFY(!znimGame(R"({"v":2,"game":"x.exe"})"));
        QVERIFY(!znimGame("not json"));
        QVERIFY(!znimGame("[1,2]"));
    }

    void eitherSourcePausesOnlyWhileTheSettingIsOn()
    {
        using gamemode::paused;
        QVERIFY(!paused(true, false, QString()));
        QVERIFY(paused(true, true, QString()));
        QVERIFY(paused(true, false, QStringLiteral("cs2.exe")));
        QVERIFY(!paused(false, true, QStringLiteral("cs2.exe")));
    }

    void theFullScreenProbeIsAskedOnlyWhileOn()
    {
        bool busy = true;
        int asked = 0;
        GameWatcher watcher([&] { ++asked; return busy; }, QString());
        watcher.setTimings(10, 10);
        QVERIFY(!watcher.paused());
        QCOMPARE(asked, 0);

        QSignalSpy changed(&watcher, &GameWatcher::pausedChanged);
        watcher.setEnabled(true);
        QVERIFY(watcher.paused());
        QCOMPARE(changed.size(), 1);
        busy = false; // noticed by the timer
        QTRY_COMPARE(changed.size(), 2);
        QCOMPARE(changed.at(1).at(0).toBool(), false);
        busy = true;
        QTRY_COMPARE(changed.size(), 3);
        watcher.setEnabled(false);
        QVERIFY(!watcher.paused());
    }

    void zNiMsGameCountsUntilItsChannelCloses()
    {
        const QString name = uniqueName();
        GameWatcher watcher([] { return false; }, name);
        watcher.setTimings(10, 20);
        watcher.setEnabled(true); // nothing listens yet: it keeps trying
        QVERIFY(!watcher.paused());

        QLocalServer server;
        QVERIFY(server.listen(name));
        QTRY_VERIFY(server.hasPendingConnections());
        QLocalSocket* client = server.nextPendingConnection();
        const auto say = [&](const QByteArray& text) {
            client->write(text);
            client->flush();
        };
        say("{\"v\":1,\"game\":\"cs2.");
        say("exe\"}\n"); // split across writes
        QTRY_VERIFY(watcher.paused());
        say("{\"v\":1,\"game\":\"\"}\n");
        QTRY_VERIFY(!watcher.paused());
        say("{\"v\":1,\"game\":\"doom.exe\"}\n");
        QTRY_VERIFY(watcher.paused());

        client->abort(); // zNiM quits: its game is gone with it
        QTRY_VERIFY(!watcher.paused());
        QTRY_VERIFY(server.hasPendingConnections()); // and it reconnects
    }
};

QTEST_GUILESS_MAIN(TestGameWatcher)
#include "tst_gamewatcher.moc"
