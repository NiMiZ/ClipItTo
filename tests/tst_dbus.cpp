#include "Daemon.h"
#include "DbusControlChannel.h"
#include "DbusNames.h"
#include "GnomeShellIntegration.h"
#include "db/Repository.h"

#include <QBuffer>
#include <QImage>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <tuple>

using clipitto::Daemon;
using clipitto::DaemonOptions;
using clipitto::ipc::DbusControlChannel;
using clipitto::ipc::GnomeShellIntegration;

// Plays the GNOME Shell extension's side of io.github.nimiz.ClipItTo.Shell.
class FakeShellExtension : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.nimiz.ClipItTo.Shell")

public:
    QStringList calls;
    QStringList focused;

public slots:
    Q_SCRIPTABLE void ActivateWindow() { calls << QStringLiteral("ActivateWindow"); }
    Q_SCRIPTABLE void ActivateWindowAt(const QString& position) { calls << QStringLiteral("ActivateWindowAt:") + position; }
    Q_SCRIPTABLE void SetClipboard(const QString& text) { calls << QStringLiteral("SetClipboard:") + text; }
    Q_SCRIPTABLE void Paste(const QString& keys) { calls << QStringLiteral("Paste:") + keys; }
    Q_SCRIPTABLE QStringList FocusedApp()
    {
        calls << QStringLiteral("FocusedApp");
        return focused;
    }
    Q_SCRIPTABLE void SetClipboardContent(const QByteArray& data, const QString& mimeType)
    {
        calls << QStringLiteral("SetClipboardContent:%1:%2").arg(mimeType).arg(data.size());
    }
};

// Integration tests against a real session bus. ctest runs this under dbus-run-session,
// so it never touches the developer's own bus or a running clipitto-daemon.
class TestDbus : public QObject {
    Q_OBJECT

private:
    static QDBusMessage call(const QString& method, const QVariantList& args = {})
    {
        auto msg = QDBusMessage::createMethodCall(QString::fromLatin1(clipitto::ipc::kServiceName),
                                                  QString::fromLatin1(clipitto::ipc::kObjectPath),
                                                  QString::fromLatin1(clipitto::ipc::kInterface), method);
        msg.setArguments(args);
        // Asynchronous call + wait keeps this thread's event loop serving the daemon side.
        QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(msg, 5000);
        QDBusPendingCallWatcher watcher(pending);
        QSignalSpy finished(&watcher, &QDBusPendingCallWatcher::finished);
        if (!watcher.isFinished()) {
            finished.wait(5000);
        }
        return pending.reply();
    }

    // Runs the real CLI binary while our event loop keeps answering its D-Bus calls.
    static std::pair<int, QString> runCli(const QStringList& args, int waitMs = 10000)
    {
        QProcess cli;
        cli.start(QStringLiteral(CLIPITTO_CLI_PATH), args);
        QSignalSpy finished(&cli, &QProcess::finished);
        if (!finished.wait(waitMs)) {
            cli.kill();
            return {-1, QStringLiteral("timeout")};
        }
        return {cli.exitCode(), QString::fromUtf8(cli.readAllStandardOutput() + cli.readAllStandardError())};
    }

    QTemporaryDir m_dir;
    std::unique_ptr<Daemon> m_daemon;
    int m_lastVisibility = -1;

public slots:
    void onVisibilityChanged(bool visible) { m_lastVisibility = visible ? 1 : 0; }

private slots:
    void initTestCase()
    {
        if (!QDBusConnection::sessionBus().isConnected()) {
            QSKIP("no D-Bus session bus (run via ctest, which wraps this in dbus-run-session)");
        }
        QVERIFY(m_dir.isValid());
        DaemonOptions options;
        options.configPath = m_dir.filePath(QStringLiteral("config.toml"));
        options.databasePath = m_dir.filePath(QStringLiteral("data/history.db"));
        // "Receive from phone" listens on the loopback only in tests, and names one made-up network address.
        options.phoneConfig = clipitto::phone::PhoneServer::Config{};
        options.phoneConfig->listenOn = QHostAddress::LocalHost;
        options.phoneInterfaces = [] {
            clipitto::phone::InterfaceInfo info;
            info.name = QStringLiteral("eth0");
            info.addresses = {QHostAddress(QStringLiteral("192.168.1.20"))};
            return QList<clipitto::phone::InterfaceInfo>{info};
        };
        m_daemon = std::make_unique<Daemon>(options, std::make_unique<DbusControlChannel>(QDBusConnection::sessionBus()));
        QString error;
        QVERIFY2(m_daemon->start(&error) == Daemon::StartResult::Ok, qPrintable(error));
    }

    void secondInstanceIsRejected()
    {
        DaemonOptions options;
        options.configPath = m_dir.filePath(QStringLiteral("config.toml"));
        options.databasePath = m_dir.filePath(QStringLiteral("other.db"));
        // A separate connection, as a second process would have.
        Daemon second(options, std::make_unique<DbusControlChannel>(
                                   QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("second"))));
        QVERIFY(second.start() == Daemon::StartResult::AlreadyRunning);
        QVERIFY(!QFile::exists(options.databasePath)); // bailed out before opening a database
        QDBusConnection::disconnectFromBus(QStringLiteral("second"));
    }

    void ingestOverDbusStoresText()
    {
        const auto reply = call(QStringLiteral("Ingest"),
                                {QStringLiteral("from dbus"), QStringList{QStringLiteral("text/plain")}});
        QCOMPARE(reply.type(), QDBusMessage::ReplyMessage);
        QCOMPARE(m_daemon->repository()->recent(1, false).front().content, QStringLiteral("from dbus"));
    }

    void ingestRichKeepsTheFormattedVersion()
    {
        const auto reply = call(QStringLiteral("IngestRich"),
                                {QStringLiteral("rich over dbus"), QStringLiteral("<b>rich</b> over dbus"),
                                 QStringList{QStringLiteral("text/plain"), QStringLiteral("text/html")}});
        QCOMPARE(reply.type(), QDBusMessage::ReplyMessage);
        const auto newest = m_daemon->repository()->recent(1, false).front();
        QCOMPARE(newest.content, QStringLiteral("rich over dbus"));
        QVERIFY(newest.rich);
        QCOMPARE(m_daemon->repository()->richText(newest.id), QStringLiteral("<b>rich</b> over dbus"));

        // A marked copy never carries one (and is not taken from this caller at all).
        const qint64 before = m_daemon->repository()->count();
        const auto refused = call(QStringLiteral("IngestRich"),
                                  {QStringLiteral("hunter2"), QStringLiteral("<b>hunter2</b>"),
                                   QStringList{QStringLiteral("x-kde-passwordManagerHint")}});
        QCOMPARE(refused.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(m_daemon->repository()->count(), before);
    }

    void ingestRespectsSensitiveHint()
    {
        const qint64 before = m_daemon->repository()->count();
        call(QStringLiteral("Ingest"), {QStringLiteral("hunter2"), QStringList{QStringLiteral("x-kde-passwordManagerHint")}});
        QCOMPARE(m_daemon->repository()->count(), before);
    }

    void ingestImageOnlyFromGnomeShell()
    {
        QImage picture(40, 20, QImage::Format_RGB32);
        picture.fill(Qt::magenta);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        picture.save(&buffer, "PNG");
        const QVariantList args{png, QStringLiteral("image/png"), QStringList{QStringLiteral("image/png")}};

        // Any other session client: refused.
        call(QStringLiteral("IngestImage"), args);
        QTest::qWait(300);
        QCOMPARE(m_daemon->repository()->countImages(), 0);

        // From the owner of org.gnome.Shell (where the extension runs): stored.
        QDBusConnection shell = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("gnome-shell"));
        QVERIFY(shell.registerService(QStringLiteral("org.gnome.Shell")));
        auto msg = QDBusMessage::createMethodCall(QString::fromLatin1(clipitto::ipc::kServiceName),
                                                  QString::fromLatin1(clipitto::ipc::kObjectPath),
                                                  QString::fromLatin1(clipitto::ipc::kInterface),
                                                  QStringLiteral("IngestImage"));
        msg.setArguments(args);
        shell.asyncCall(msg);
        QTRY_COMPARE(m_daemon->repository()->countImages(), 1);
        shell.unregisterService(QStringLiteral("org.gnome.Shell"));
        QDBusConnection::disconnectFromBus(QStringLiteral("gnome-shell"));
    }

    // Files copied in Nautilus (roadmap 30): the extension's Ingest carries the clipboard's file list and a pseudo MIME type;
    // the daemon stores the decoded paths as a file-list copy. Same method and signature as any text copy.
    void ingestOfCopiedFilesOnlyFromGnomeShell()
    {
        const QStringList types{QStringLiteral("x-special/gnome-copied-files"), QStringLiteral("x-clipitto-files:gnome")};
        const QVariantList args{QStringLiteral("copy\nfile:///home/me/a%20b.png\nfile:///home/me/c.txt"), types};
        const qint64 before = m_daemon->repository()->count();

        // Any other session client: refused.
        QCOMPARE(call(QStringLiteral("Ingest"), args).type(), QDBusMessage::ErrorMessage);
        QCOMPARE(m_daemon->repository()->count(), before);

        QDBusConnection shell = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("gnome-shell-files"));
        QVERIFY(shell.registerService(QStringLiteral("org.gnome.Shell")));
        const auto fromShell = [&](const QVariantList& arguments) {
            auto msg = QDBusMessage::createMethodCall(QString::fromLatin1(clipitto::ipc::kServiceName),
                                                      QString::fromLatin1(clipitto::ipc::kObjectPath),
                                                      QString::fromLatin1(clipitto::ipc::kInterface), QStringLiteral("Ingest"));
            msg.setArguments(arguments);
            shell.asyncCall(msg);
        };
        // A list that is anything but local `file:` URIs is dropped, not stored as text.
        fromShell({QStringLiteral("copy\nsmb://server/share/a.png"), types});
        fromShell({QStringLiteral("copy\nfile:///home/me/a%0Ab.png"), types});
        fromShell(args);
        QTRY_COMPARE(m_daemon->repository()->count(), before + 1);
        QCOMPARE(m_daemon->repository()->recent(1, false).front().content,
                 QStringLiteral("/home/me/a b.png\n/home/me/c.txt"));
        shell.unregisterService(QStringLiteral("org.gnome.Shell"));
        QDBusConnection::disconnectFromBus(QStringLiteral("gnome-shell-files"));
    }

    // "Check this installation" over the bus: a delayed reply with the report (roadmap 31). The live capture check puts a
    // test text on the clipboard; it must be gone from the history again afterwards.
    void selfTestAnswersWithTheReportAndLeavesNoTestCopy()
    {
        const qint64 before = m_daemon->repository()->count();
        auto msg = QDBusMessage::createMethodCall(QString::fromLatin1(clipitto::ipc::kServiceName),
                                                  QString::fromLatin1(clipitto::ipc::kObjectPath),
                                                  QString::fromLatin1(clipitto::ipc::kInterface), QStringLiteral("SelfTest"));
        // A connection of its own, as another process has: a delayed reply is not possible for a call inside one connection.
        QDBusConnection client = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("selftest-client"));
        QDBusPendingCall pending = client.asyncCall(msg, 120000);
        QDBusPendingCallWatcher watcher(pending);
        QSignalSpy finished(&watcher, &QDBusPendingCallWatcher::finished);
        if (!watcher.isFinished()) {
            QVERIFY(finished.wait(120000));
        }
        const QDBusMessage reply = pending.reply();
        QDBusConnection::disconnectFromBus(QStringLiteral("selftest-client"));
        QCOMPARE(reply.type(), QDBusMessage::ReplyMessage);
        const QVariantMap result = qdbus_cast<QVariantMap>(reply.arguments().constFirst());
        const QString report = result.value(QStringLiteral("report")).toString();
        QVERIFY2(report.contains(QLatin1String("Capture backend")), qPrintable(report));
        QVERIFY2(report.contains(QLatin1String("[PASS] Capture sees a copy")), qPrintable(report));
        QVERIFY(report.contains(QLatin1String("[SKIPPED] Paste works"))); // no Settings window here
        QVERIFY(result.contains(QStringLiteral("fail")));
        QCOMPARE(m_daemon->repository()->count(), before);
        for (const clipitto::Entry& entry : m_daemon->repository()->allEntries()) {
            QVERIFY(!entry.content.contains(QLatin1String("self-test copy")));
        }
    }

    void cliSelfTestExitCodeFollowsTheFailures()
    {
        const auto [code, output] = runCli({QStringLiteral("--selftest")}, 120000);
        QVERIFY2(code == 0 || code == 1, qPrintable(output));
        QVERIFY2(output.contains(QLatin1String("Summary:")), qPrintable(output));
        QCOMPARE(code == 1, output.contains(QLatin1String("[FAIL]")));
    }

    void statusReportsState()
    {
        const auto reply = call(QStringLiteral("Status"));
        QCOMPARE(reply.type(), QDBusMessage::ReplyMessage);
        const QVariantMap status = qdbus_cast<QVariantMap>(reply.arguments().constFirst());
        QCOMPARE(status.value(QStringLiteral("items")).toLongLong(), m_daemon->repository()->count());
        QCOMPARE(status.value(QStringLiteral("backend")).toString(), QStringLiteral("qt-clipboard"));
        QCOMPARE(status.value(QStringLiteral("max_history")).toInt(), 1000);
    }

    void passwordMethodsAreExported()
    {
        // No master password in this daemon: helpers are told not to read marked copies.
        const auto wanted = call(QStringLiteral("WantsPasswords"));
        QCOMPARE(wanted.type(), QDBusMessage::ReplyMessage);
        QCOMPARE(wanted.arguments().constFirst().toBool(), false);
        QCOMPARE(call(QStringLiteral("LockPasswords")).type(), QDBusMessage::ReplyMessage);
        QCOMPARE(call(QStringLiteral("SyncNow")).type(), QDBusMessage::ReplyMessage);
    }

    void reloadConfigMethodTriggersReload()
    {
        QFile file(m_dir.filePath(QStringLiteral("config.toml")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("max_history = 10\n");
        file.close();

        QCOMPARE(call(QStringLiteral("ReloadConfig")).type(), QDBusMessage::ReplyMessage);
        QCOMPARE(m_daemon->config().maxHistory, 10);
        QFile::remove(file.fileName());
        call(QStringLiteral("ReloadConfig"));
    }

    void visibilityIsBroadcast()
    {
        QVERIFY(QDBusConnection::sessionBus().connect(
            QString(), QString::fromLatin1(clipitto::ipc::kObjectPath), QString::fromLatin1(clipitto::ipc::kInterface),
            QStringLiteral("VisibilityChanged"), this, SLOT(onVisibilityChanged(bool))));
        emit m_daemon->control()->visibilityChanged(true);
        QTRY_COMPARE(m_lastVisibility, 1);
    }

    void shellIntegrationFollowsTheExtension()
    {
        GnomeShellIntegration integration(QDBusConnection::sessionBus());
        QSignalSpy availability(&integration, &GnomeShellIntegration::availabilityChanged);
        QVERIFY(!integration.isAvailable());
        integration.setClipboard(QStringLiteral("dropped")); // no extension: silently ignored

        // The extension appears, on its own connection as the shell would have.
        QDBusConnection shell = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("shell"));
        FakeShellExtension extension;
        QVERIFY(shell.registerObject(QString::fromLatin1(clipitto::ipc::kShellObjectPath), &extension,
                                     QDBusConnection::ExportScriptableSlots));
        QVERIFY(shell.registerService(QString::fromLatin1(clipitto::ipc::kShellServiceName)));
        QTRY_VERIFY(integration.isAvailable());
        QCOMPARE(availability.size(), 1);

        integration.activatePopup();
        integration.activatePopup(clipitto::PopupPosition::TopLeft);
        integration.activateDialog();
        integration.setClipboard(QStringLiteral("from history"));
        integration.paste(clipitto::PasteKeys::CtrlV);
        integration.paste(clipitto::PasteKeys::CtrlShiftV);
        integration.setClipboardImage(QByteArray(10, 'p'));
        QTRY_COMPARE(extension.calls, (QStringList{QStringLiteral("ActivateWindow"),
                                                    QStringLiteral("ActivateWindowAt:top-left"),
                                                    QStringLiteral("ActivateWindowAt:dialog"),
                                                    QStringLiteral("SetClipboard:from history"),
                                                    QStringLiteral("Paste:ctrl+v"),
                                                    QStringLiteral("Paste:ctrl+shift+v"),
                                                    QStringLiteral("SetClipboardContent:image/png:10")}));

        // Which program has the focus: asked of the extension, names only; nothing is known before the answer.
        extension.calls.clear();
        extension.focused = {QStringLiteral("konsole"), QStringLiteral("org.kde.konsole"), QString()};
        integration.rememberPasteTarget();
        QVERIFY(integration.pasteTarget() == clipitto::PasteTarget::unknown());
        QTRY_VERIFY(integration.pasteTarget().state == clipitto::PasteTarget::State::Known);
        QCOMPARE(integration.pasteTarget().ids, (QStringList{QStringLiteral("konsole"), QStringLiteral("org.kde.konsole")}));
        QCOMPARE(extension.calls, QStringList{QStringLiteral("FocusedApp")});
        extension.focused = {};
        integration.rememberPasteTarget();
        QTRY_VERIFY(integration.pasteTarget() == clipitto::PasteTarget::unknown()); // a window nobody can name
        QVERIFY(!integration.pasteTarget().ids.contains(QLatin1String("konsole"))); // never the previous answer

        shell.unregisterService(QString::fromLatin1(clipitto::ipc::kShellServiceName));
        QTRY_VERIFY(!integration.isAvailable());
        integration.rememberPasteTarget();
        QVERIFY(integration.pasteTarget() == clipitto::PasteTarget::unsupported());
        QCOMPARE(availability.size(), 2);
        QDBusConnection::disconnectFromBus(QStringLiteral("shell"));
    }

    void cliToggleReachesDaemon()
    {
        const auto [code, output] = runCli({QStringLiteral("--toggle")});
        QVERIFY2(code == 0, qPrintable(output));
    }

    // The AI options over D-Bus, against the daemon as it starts: the setting is off, so the history is refused in one
    // line, and the guide (which says how to turn it on) is printed.
    void cliAssistantIsRefusedWhileOffAndPrintsTheGuide()
    {
        QVERIFY(!m_daemon->config().aiAccess);
        auto [code, output] = runCli({QStringLiteral("--list"), QStringLiteral("--count"), QStringLiteral("5")});
        QCOMPARE(code, 1);
        QVERIFY2(output.contains(QLatin1String("AI access is off")), qPrintable(output));
        std::tie(code, output) = runCli({QStringLiteral("--ask-password"), QStringLiteral("the mail"), QStringLiteral("--where"),
                                         QStringLiteral("the sign-in page")});
        QCOMPARE(code, 1);
        std::tie(code, output) = runCli({QStringLiteral("--ai-guide")});
        QVERIFY2(code == 0, qPrintable(output));
        QVERIFY(output.contains(QLatin1String("Passwords are off limits")));
    }

    void cliStatusPrintsKeys()
    {
        const auto [code, output] = runCli({QStringLiteral("--status")});
        QVERIFY2(code == 0, qPrintable(output));
        QVERIFY(output.contains(QLatin1String("backend: qt-clipboard")));
        QVERIFY(output.contains(QLatin1String("items: ")));
    }

    void cliIngestStoresText()
    {
        const auto [code, output] = runCli({QStringLiteral("--ingest"), QStringLiteral("via cli")});
        QVERIFY2(code == 0, qPrintable(output));
        QCOMPARE(m_daemon->repository()->recent(1, false).front().content, QStringLiteral("via cli"));
    }

    void panicMethodAndCliWipeTheHistoryWhateverTheSettingSays()
    {
        QVERIFY(!m_daemon->config().panicKey); // the setting only gates the shortcut
        QCOMPARE(call(QStringLiteral("Panic")).type(), QDBusMessage::ReplyMessage);
        const auto [code, output] = runCli({QStringLiteral("--panic")});
        QVERIFY2(code == 0, qPrintable(output));
        QCOMPARE(output.trimmed(), QStringLiteral("done"));
        QCOMPARE(m_daemon->repository()->count(), qint64(0));
    }

    // "Receive from phone" (roadmap 28): the method and the CLI open the window and start the server; the panic closes both.
    void receiveFromPhoneMethodAndCliOpenTheWindow()
    {
        QVERIFY(!m_daemon->phoneServer() || !m_daemon->phoneServer()->isListening());
        QCOMPARE(call(QStringLiteral("ReceiveFromPhone")).type(), QDBusMessage::ReplyMessage);
        QVERIFY(m_daemon->phoneServer());
        QVERIFY(m_daemon->phoneServer()->isListening());
        QVERIFY(m_daemon->phoneWindow());
        QVERIFY(m_daemon->status().value(QStringLiteral("phone_receive")).toString().startsWith(QLatin1String("on")));
        const QString token = m_daemon->phoneServer()->token();
        const auto [code, output] = runCli({QStringLiteral("--phone")});
        QVERIFY2(code == 0, qPrintable(output));
        QVERIFY(!output.contains(token)); // the address is shown in the window only
        QVERIFY(m_daemon->phoneServer()->isListening());
        QCOMPARE(m_daemon->phoneServer()->token(), token); // the window that is open was raised, not a second session
        m_daemon->panic();
        QVERIFY(!m_daemon->phoneServer()->isListening());
        QTRY_VERIFY(!m_daemon->phoneWindow());
    }

    void cliRejectsZeroOrMultipleActions()
    {
        QCOMPARE(runCli({}).first, 2);
        QCOMPARE(runCli({QStringLiteral("--show"), QStringLiteral("--hide")}).first, 2);
    }

    void cliReportsUnreachableDaemon()
    {
        m_daemon.reset(); // releases the bus name
        // With ClipItTo installed on this machine, D-Bus activation starts it for the CLI's
        // call, so there is no unreachable daemon to report.
        const QStringList activatable =
            QDBusConnection::sessionBus().interface()->activatableServiceNames().value();
        if (activatable.contains(QString::fromLatin1(clipitto::ipc::kServiceName))) {
            QSKIP("an installed ClipItTo would be started by D-Bus activation");
        }
        const auto [code, output] = runCli({QStringLiteral("--status")});
        QCOMPARE(code, 1);
        QVERIFY(output.contains(QLatin1String("cannot reach the daemon")));
    }
};

QTEST_MAIN(TestDbus)
#include "tst_dbus.moc"
