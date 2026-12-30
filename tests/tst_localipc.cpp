#include "LocalClient.h"
#include "LocalControlChannel.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <barrier>
#include <future>

using clipitto::ControlChannel;
using clipitto::localipc::LocalControlChannel;
using clipitto::localipc::Reply;
using clipitto::localipc::Request;

// The local-socket control channel (Windows' transport) and the CLI built on it.
class TestLocalIpc : public QObject {
    Q_OBJECT

private:
    // A unique name per test run, so tests never meet a real daemon.
    const QString m_name = QStringLiteral("clipitto-test-%1").arg(QCoreApplication::applicationPid());

    // The client blocks, so it runs on another thread while this one serves requests.
    Reply call(const Request& request)
    {
        auto future = std::async(std::launch::async, [&] { return clipitto::localipc::call(m_name, request, 5000); });
        while (future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        return future.get();
    }

    std::pair<int, QString> runCli(const QStringList& args)
    {
        QProcess cli;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("CLIPITTO_SERVER_NAME"), m_name);
        cli.setProcessEnvironment(env);
        cli.start(QStringLiteral(CLIPITTO_CLI_PATH), args);
        QSignalSpy finished(&cli, &QProcess::finished);
        if (!finished.wait(10000)) {
            cli.kill();
            return {-1, QStringLiteral("timeout")};
        }
        return {cli.exitCode(), QString::fromUtf8(cli.readAllStandardOutput() + cli.readAllStandardError())};
    }

private slots:
    void singleInstance()
    {
        LocalControlChannel first(m_name);
        QVERIFY(first.start() == ControlChannel::StartResult::Ok);
        LocalControlChannel second(m_name);
        QString error;
        QVERIFY(second.start(&error) == ControlChannel::StartResult::AlreadyRunning);
        QVERIFY(error.contains(m_name));
    }

#ifdef Q_OS_WIN
    // Two versions starting at sign-in: Windows lets two servers listen on one name, so only one may get that far.
    void onlyOneOfTwoStartsAtTheSameMomentWins()
    {
        for (int round = 0; round < 50; ++round) {
            std::barrier together(2);
            std::barrier finished(2); // both servers live until both answers are in
            const auto start = [&] {
                LocalControlChannel channel(m_name);
                together.arrive_and_wait();
                const auto result = channel.start();
                finished.arrive_and_wait();
                return result == ControlChannel::StartResult::Ok ? 1 : 0;
            };
            auto other = std::async(std::launch::async, start);
            const int here = start();
            QCOMPARE(here + other.get(), 1);
        }
    }
#endif

    void requestsBecomeSignals()
    {
        LocalControlChannel channel(m_name);
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        QSignalSpy toggled(&channel, &ControlChannel::toggleRequested);
        QSignalSpy ingested(&channel, &ControlChannel::ingestRequested);
        QSignalSpy hidden(&channel, &ControlChannel::hideRequested);
        QSignalSpy reloaded(&channel, &ControlChannel::reloadRequested);
        QSignalSpy quit(&channel, &ControlChannel::quitRequested);
        QSignalSpy syncRequested(&channel, &ControlChannel::syncRequested);

        QVERIFY(call({QStringLiteral("SyncNow"), {}}).ok);
        QCOMPARE(syncRequested.size(), 1);
        QVERIFY(call({QStringLiteral("Toggle"), {QStringLiteral("token")}}).ok);
        QCOMPARE(toggled.size(), 1);
        QCOMPARE(toggled.at(0).at(0).toString(), QStringLiteral("token"));

        QVERIFY(call({QStringLiteral("Ingest"), {QStringLiteral("text"), QJsonArray{QStringLiteral("text/plain")}}}).ok);
        QCOMPARE(ingested.at(0).at(0).toString(), QStringLiteral("text"));
        QCOMPARE(ingested.at(0).at(1).toStringList(), QStringList{QStringLiteral("text/plain")});

        QVERIFY(call({QStringLiteral("Hide"), {}}).ok);
        QVERIFY(call({QStringLiteral("ReloadConfig"), {}}).ok);
        QCOMPARE(hidden.size(), 1);
        QCOMPARE(reloaded.size(), 1);

        QVERIFY(call({QStringLiteral("Quit"), {}}).ok);
        QTRY_COMPARE(quit.size(), 1); // delivered after the reply
    }

    void statusReturnsTheProvidersMap()
    {
        LocalControlChannel channel(m_name);
        channel.setStatusProvider([] { return QVariantMap{{QStringLiteral("items"), 3}, {QStringLiteral("visible"), true}}; });
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        const Reply reply = call({QStringLiteral("Status"), {}});
        QVERIFY(reply.ok);
        QCOMPARE(reply.result.toObject().value(QStringLiteral("items")).toInt(), 3);
        QCOMPARE(reply.result.toObject().value(QStringLiteral("visible")).toBool(), true);
    }

    void badRequestsGetErrorsAndTheConnectionSurvives()
    {
        LocalControlChannel channel(m_name);
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        const Reply unknown = call({QStringLiteral("FormatDisk"), {}});
        QVERIFY(!unknown.ok);
        QVERIFY(unknown.error.contains(QLatin1String("unknown method")));

        // Raw socket: garbage then a valid request on the same connection.
        auto future = std::async(std::launch::async, [this] {
            QLocalSocket socket;
            socket.connectToServer(m_name);
            socket.waitForConnected(2000);
            socket.write("this is not json\n{\"method\":\"Hide\",\"args\":[]}\n");
            socket.flush();
            QByteArray data;
            while (data.count('\n') < 2 && socket.waitForReadyRead(2000)) {
                data += socket.readAll();
            }
            return data;
        });
        while (future.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        const QList<QByteArray> lines = future.get().trimmed().split('\n');
        QCOMPARE(lines.size(), 2);
        QVERIFY(!clipitto::localipc::decodeReply(lines[0]).ok);
        QVERIFY(clipitto::localipc::decodeReply(lines[1]).ok);
    }

    void clientReportsAMissingDaemon()
    {
        const Reply reply = clipitto::localipc::call(m_name + QStringLiteral("-nobody"), {QStringLiteral("Status"), {}}, 1000);
        QVERIFY(!reply.ok);
        QCOMPARE(reply.error, QStringLiteral("the daemon is not running"));
    }

    // The AI options of the command line: the request and its words reach the daemon, the JSON goes to standard
    // output, and a refusal is one line with exit code 1.
    void cliAssistantOptionsReachTheProvider()
    {
        LocalControlChannel channel(m_name);
        QList<QPair<QString, QStringList>> seen;
        channel.setAssistantProvider([&seen](const QString& command, const QStringList& args) {
            seen << qMakePair(command, args);
            return command == QLatin1String("get")
                       ? QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("off limits")}}
                       : QVariantMap{{QStringLiteral("ok"), true}, {QStringLiteral("json"), QStringLiteral("{\"copies\":[]}")}};
        });
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);

        auto [code, output] = runCli({QStringLiteral("--list"), QStringLiteral("--count"), QStringLiteral("5")});
        QVERIFY2(code == 0, qPrintable(output));
        QVERIFY(output.contains(QLatin1String("{\"copies\":[]}")));
        std::tie(code, output) = runCli({QStringLiteral("--search"), QStringLiteral("two words")});
        QCOMPARE(code, 0);
        std::tie(code, output) = runCli({QStringLiteral("--ask-password"), QStringLiteral("the mail"), QStringLiteral("--where"),
                                         QStringLiteral("the sign-in page")});
        QCOMPARE(code, 0);
        std::tie(code, output) = runCli({QStringLiteral("--ai-guide")});
        QCOMPARE(code, 0);
        std::tie(code, output) = runCli({QStringLiteral("--get"), QStringLiteral("7")});
        QCOMPARE(code, 1);
        QVERIFY(output.contains(QLatin1String("off limits")));

        QCOMPARE(seen.size(), 5);
        QCOMPARE(seen.at(0), qMakePair(QStringLiteral("list"), QStringList{QStringLiteral("5")}));
        QCOMPARE(seen.at(1), qMakePair(QStringLiteral("search"), (QStringList{QStringLiteral("two words"), QString()})));
        QCOMPARE(seen.at(2), qMakePair(QStringLiteral("ask-password"),
                                       (QStringList{QStringLiteral("the mail"), QStringLiteral("the sign-in page")})));
        QCOMPARE(seen.at(3).first, QStringLiteral("guide"));
        QCOMPARE(seen.at(4), qMakePair(QStringLiteral("get"), QStringList{QStringLiteral("7")}));
    }

    void cliTalksToTheChannel()
    {
        LocalControlChannel channel(m_name);
        channel.setStatusProvider([] { return QVariantMap{{QStringLiteral("backend"), QStringLiteral("qt-clipboard")}}; });
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        QSignalSpy shown(&channel, &ControlChannel::showRequested);
        QSignalSpy quit(&channel, &ControlChannel::quitRequested);

        auto [code, output] = runCli({QStringLiteral("--status")});
        QVERIFY2(code == 0, qPrintable(output));
        QVERIFY(output.contains(QLatin1String("backend: qt-clipboard")));

        std::tie(code, output) = runCli({QStringLiteral("--show")});
        QVERIFY2(code == 0, qPrintable(output));
        QCOMPARE(shown.size(), 1);

        std::tie(code, output) = runCli({QStringLiteral("--quit")});
        QVERIFY2(code == 0, qPrintable(output));
        QTRY_COMPARE(quit.size(), 1);
    }

    void panicBecomesASignalAndTheCliPrintsDone()
    {
        LocalControlChannel channel(m_name);
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        QSignalSpy panic(&channel, &ControlChannel::panicRequested);
        QVERIFY(call({QStringLiteral("Panic"), {}}).ok);
        QCOMPARE(panic.size(), 1);
        const auto [code, output] = runCli({QStringLiteral("--panic")});
        QVERIFY2(code == 0, qPrintable(output));
        QCOMPARE(output.trimmed(), QStringLiteral("done"));
        QCOMPARE(panic.size(), 2);
    }

    void phoneBecomesASignalAndTheCliSaysTheWindowIsOpen()
    {
        LocalControlChannel channel(m_name);
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        QSignalSpy phone(&channel, &ControlChannel::phoneRequested);
        QVERIFY(call({QStringLiteral("ReceiveFromPhone"), {}}).ok);
        QCOMPARE(phone.size(), 1);
        const auto [code, output] = runCli({QStringLiteral("--phone")});
        QVERIFY2(code == 0, qPrintable(output));
        QVERIFY(output.contains(QLatin1String("window is open")));
        QCOMPARE(phone.size(), 2);
    }

    // The self-test is answered when the checks are done, not when the request arrives (roadmap 31).
    void selfTestReplyComesLaterOverTheSameConnection()
    {
        LocalControlChannel channel(m_name);
        channel.setSelfTestProvider([](ControlChannel::SelfTestReply reply) {
            QTimer::singleShot(150, [reply] {
                reply({{QStringLiteral("report"), QStringLiteral("[PASS] A: fine\n")}, {QStringLiteral("fail"), 0}});
            });
        });
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        const Reply reply = call({QStringLiteral("SelfTest"), {}});
        QVERIFY(reply.ok);
        QCOMPARE(reply.result.toObject().value(QStringLiteral("report")).toString(), QStringLiteral("[PASS] A: fine\n"));
    }

    void selfTestWithoutAProviderIsAnErrorMapNotAHang()
    {
        LocalControlChannel channel(m_name);
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        const Reply reply = call({QStringLiteral("SelfTest"), {}});
        QVERIFY(reply.ok);
        QVERIFY(reply.result.toObject().contains(QStringLiteral("error")));
    }

    void cliSelfTestPrintsTheReportAndExitsNonZeroOnlyForAFail()
    {
        LocalControlChannel channel(m_name);
        int failures = 0;
        channel.setSelfTestProvider([&failures](ControlChannel::SelfTestReply reply) {
            QTimer::singleShot(50, [reply, failures] {
                reply({{QStringLiteral("report"), QStringLiteral("the report text\n")},
                       {QStringLiteral("fail"), failures},
                       {QStringLiteral("warn"), 2}});
            });
        });
        QVERIFY(channel.start() == ControlChannel::StartResult::Ok);
        auto [code, output] = runCli({QStringLiteral("--selftest")});
        QCOMPARE(code, 0); // warnings do not count
        QCOMPARE(QString(output).replace(QStringLiteral("\r\n"), QStringLiteral("\n")), QStringLiteral("the report text\n")); // Windows writes CRLF
        failures = 1;
        std::tie(code, output) = runCli({QStringLiteral("--selftest")});
        QCOMPARE(code, 1);
        QVERIFY(output.contains(QLatin1String("the report text")));
        // Exactly one action may be given.
        std::tie(code, output) = runCli({QStringLiteral("--selftest"), QStringLiteral("--status")});
        QCOMPARE(code, 2);
    }

    void cliSelfTestReportsAMissingDaemon()
    {
        const auto [code, output] = runCli({QStringLiteral("--selftest")});
        QCOMPARE(code, 1);
        QVERIFY(output.contains(QLatin1String("the daemon is not running")));
    }

    void cliReportsAMissingDaemon()
    {
        const auto [code, output] = runCli({QStringLiteral("--toggle")});
        QCOMPARE(code, 1);
        QVERIFY(output.contains(QLatin1String("the daemon is not running")));
    }
};

QTEST_GUILESS_MAIN(TestLocalIpc)
#include "tst_localipc.moc"
