#include "BuildInfo.h"
#include "Notify.h"
#include "AppIcon.h"
#include "Theme.h"
#include "Daemon.h"
#include "GameWatcher.h"
#include "ScreenLockWatcher.h"
#include "MacApp.h"
#include "Paths.h"
#include "PopupWindow.h"
#include "SyntheticPaste.h"
#include "KeyStore.h"
#include "SystemKeyStore.h"
#include "TranslateCheck.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QLoggingCategory>
#include <QPointer>

#include <chrono>
#include <cstdlib>
#include <thread>

#ifdef CLIPITTO_USE_DBUS
#include "DbusControlChannel.h"
#include "GnomeShellIntegration.h"
#else
#include "LocalClient.h"
#include "LocalControlChannel.h"
#endif

#ifdef Q_OS_UNIX
#include "UnixSignals.h"

#include <csignal>
#include <sys/stat.h>
#endif

// The global shortcut and a tray (menu bar) icon, and a dialog for errors: no console to
// print to there.
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include "GlobalHotkey.h"
#include "PackagedApp.h"
#include "PanicHotkey.h"
#ifdef Q_OS_WIN
#include "SignInStart.h"
#include "WindowsClipboardKey.h"
#endif

#include <QCursor>
#include <QMenu>
#include <QMessageBox>
#include <QSystemTrayIcon>
#include <QTimer>
#endif
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
#include <QMenu>
#include <QSystemTrayIcon>
#include <QTimer>

#include <memory>

#endif

namespace {

void reportStartupError(const QString& message)
{
    qCritical().noquote() << "clipitto-daemon failed to start:" << message;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // A GUI program has no console to print to.
    QMessageBox::critical(nullptr, QStringLiteral("ClipItTo"),
                          QStringLiteral("ClipItTo could not start:\n%1").arg(message));
#endif
}

} // namespace

int main(int argc, char* argv[])
{
#ifdef Q_OS_UNIX
    // Everything the daemon creates (history.db, -wal, -shm, config) is private to the user.
    // Windows: the profile folders it writes to are already private by ACL.
    umask(077);
#endif
    QApplication app(argc, argv);
    clipitto::ui::makeBackgroundApp(); // macOS: a menu-bar app, no Dock icon (no-op elsewhere)
    QApplication::setApplicationName(QStringLiteral("clipitto"));
    QApplication::setApplicationDisplayName(QStringLiteral("ClipItTo"));
    QApplication::setApplicationVersion(QStringLiteral(CLIPITTO_VERSION));
    app.setProperty(clipitto::kBuildIdProperty, QString::fromLatin1(clipitto::buildId())); // shown after the version; empty for a release
    QApplication::setDesktopFileName(QStringLiteral("io.github.nimiz.ClipItTo")); // Wayland app_id
    QApplication::setWindowIcon(clipitto::ui::appIcon());
    clipitto::ui::onThemeApplied(
        [] { QApplication::setWindowIcon(clipitto::ui::appIcon(clipitto::ui::currentThemeIsDark())); });
    QApplication::setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("ClipItTo clipboard history daemon"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption verbose(QStringLiteral("verbose"), QStringLiteral("Enable debug logging."));
    parser.addOption(verbose);
    const QCommandLineOption background(QStringLiteral("background"),
                                        QStringLiteral("Do not open the window of a ClipItTo that already runs (for starting at sign-in)."));
    parser.addOption(background);
    // Hidden: the translation quality check (scripts/translate-check.sh, docs/translation.md). Needs no running daemon.
    QCommandLineOption checkList(QStringLiteral("translate-check"), QStringLiteral("Translate a word list with the installed packs."),
                                 QStringLiteral("file"));
    QCommandLineOption checkPack(QStringLiteral("translate-pack"), QStringLiteral("Use only this pack, e.g. he-en."), QStringLiteral("id"));
    QCommandLineOption checkOut(QStringLiteral("translate-out"), QStringLiteral("Write the report to this file."), QStringLiteral("file"));
    for (QCommandLineOption* o : {&checkList, &checkPack, &checkOut}) {
        o->setFlags(QCommandLineOption::HiddenFromHelp);
        parser.addOption(*o);
    }
    parser.process(app);
    if (parser.isSet(checkList)) {
        return clipitto::translatecheck::runCommand(parser.value(checkList), parser.value(checkPack), parser.value(checkOut));
    }

    clipitto::DaemonOptions options;
    options.verbose = parser.isSet(verbose); // the daemon switches debug lines and the log file on (see applyDebugLog)
    options.configPath = clipitto::paths::configFile();
    options.databasePath = clipitto::paths::databaseFile();
    options.session = clipitto::SessionEnv::detect();
    // The keyring may show its own "unlock" window: the daemon says why just before (see announceKeyring()).
    auto keyringNotice = std::make_shared<std::function<void(const QString&)>>();
    options.keyStore = std::make_shared<clipitto::AnnouncingKeyStore>(
        clipitto::createSystemKeyStore(), QStringLiteral("history"), keyringNotice);
    options.screenLockWatcher = clipitto::createScreenLockWatcher();
    options.watchGames = true;
#ifdef Q_OS_WIN
    options.shortcutFree = clipitto::WindowsHotkey::isFree;
    options.canTakeWinV = !clipitto::packaging::isPackaged();
#endif
    options.fullScreenProbe = clipitto::fullScreenAppRunning;
#ifdef Q_OS_WIN
    options.znimServer = QStringLiteral("zNiM-status-") + qEnvironmentVariable("USERNAME");
#endif
    options.matchKeyStore = std::make_shared<clipitto::AnnouncingKeyStore>(
        clipitto::createSystemKeyStore(QStringLiteral("password-match-key")), QStringLiteral("passwords"), keyringNotice);

    options.phoneKeyStore = std::make_shared<clipitto::AnnouncingKeyStore>(
        clipitto::createSystemKeyStore(QStringLiteral("phone-keys")), QStringLiteral("phones"), keyringNotice);
    options.syncKeyStore = std::make_shared<clipitto::AnnouncingKeyStore>(
        clipitto::createSystemKeyStore(QStringLiteral("sync-key")), QStringLiteral("sync"), keyringNotice);

#ifdef CLIPITTO_USE_DBUS
    clipitto::Daemon daemon(options,
                            std::make_unique<clipitto::ipc::DbusControlChannel>(QDBusConnection::sessionBus()),
                            std::make_unique<clipitto::ipc::GnomeShellIntegration>(QDBusConnection::sessionBus()));
#else
    clipitto::Daemon daemon(options, std::make_unique<clipitto::localipc::LocalControlChannel>());
#endif

    // A keyring read on a worker thread (the self-test) may still be running at quit: a guarded pointer, not a reference.
    *keyringNotice = [guard = QPointer<clipitto::Daemon>(&daemon)](const QString& purpose) {
        if (guard) {
            guard->announceKeyring(purpose);
        }
    };

    QString error;
    switch (daemon.start(&error)) {
    case clipitto::Daemon::StartResult::Ok:
        break;
    case clipitto::Daemon::StartResult::AlreadyRunning:
#ifdef CLIPITTO_USE_DBUS
        qInfo().noquote() << "clipitto-daemon is already running:" << error;
#else
        // Launching the app again (Start menu, desktop shortcut) opens the running one's popup. Not at sign-in, where a
        // second one starts when both the installer and the Store version are installed.
        if (parser.isSet(background)) {
            return 0;
        }
#ifdef Q_OS_WIN
        if (clipitto::startedBySignInTask()) {
            return 0;
        }
#endif
        clipitto::localipc::call(clipitto::localipc::defaultServerName(), {QStringLiteral("Show"), {}});
#endif
        return 0;
    case clipitto::Daemon::StartResult::Failed:
        reportStartupError(error);
        return 1;
    }
    QObject::connect(daemon.control(), &clipitto::ControlChannel::quitRequested, &app, &QCoreApplication::quit);
    clipitto::watchPasteTarget();

    // Clean shutdown (history optimize, socket cleanup): SIGTERM/SIGINT on Linux (systemd,
    // Ctrl+C); on Windows, Qt quits on session end, and the tray menu / `clipitto --quit`.
#ifdef Q_OS_UNIX
    clipitto::UnixSignals unixSignals({SIGTERM, SIGINT, SIGHUP});
    QObject::connect(&unixSignals, &clipitto::UnixSignals::received, &daemon, [&daemon](int signo) {
        if (signo == SIGHUP) {
            daemon.reloadConfig();
        } else {
            QCoreApplication::quit();
        }
    });
#endif

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // Global shortcut, owned by the daemon itself on Windows and macOS.
    clipitto::GlobalHotkey hotkey;
#ifdef Q_OS_WIN
    // Win+V is Windows' own until Explorer starts again without it (the next sign-in): looked at again now and then, while
    // another shortcut opens the popup.
    QTimer winVRetry;
    winVRetry.setInterval(10000);
    QString lastShortcut = clipitto::Config{}.hotkey; // the last one that worked
#endif
    const auto registerHotkey = [&] {
        QString hotkeyError;
#ifdef Q_OS_WIN
        winVRetry.stop();
        daemon.setUntilWinV(QString());
        bool winVTurnedOff = false;
        const auto wanted = clipitto::parseHotkey(daemon.config().hotkey);
        const bool wantsWinV = wanted && wanted->canonical == QLatin1String("Win+V");
        if (!clipitto::packaging::isPackaged()) {
            clipitto::WindowsClipboardKey windowsKey;
            QString error;
            const bool ok = wantsWinV ? windowsKey.turnOff(&error) : windowsKey.turnBackOn(&error);
            if (!ok) {
                qWarning().noquote() << "Windows' own Win+V:" << error;
            }
            winVTurnedOff = wantsWinV && ok;
        }
#endif
        if (hotkey.setShortcut(daemon.config().hotkey, &hotkeyError)) {
            daemon.setStatusValue(QStringLiteral("hotkey"), hotkey.shortcut());
#ifdef Q_OS_WIN
            if (!wantsWinV) {
                lastShortcut = hotkey.shortcut();
            }
        } else if (winVTurnedOff && hotkey.setShortcut(lastShortcut)) {
            daemon.setStatusValue(QStringLiteral("hotkey"),
                                  QStringLiteral("%1 (Win+V after you sign out of Windows and in again)").arg(hotkey.shortcut()));
            daemon.setUntilWinV(hotkey.shortcut());
            winVRetry.start();
#endif
        } else {
            qWarning().noquote() << "hotkey:" << hotkeyError;
            daemon.setStatusValue(QStringLiteral("hotkey"), QStringLiteral("unavailable: ") + hotkeyError);
        }
    };
    registerHotkey();
#ifdef Q_OS_WIN
    QObject::connect(&winVRetry, &QTimer::timeout, &hotkey, [&registerHotkey] {
        if (clipitto::WindowsHotkey::isFree(QStringLiteral("Win+V"))) {
            registerHotkey();
        }
    });
#endif
    QObject::connect(&daemon, &clipitto::Daemon::configReloaded, &hotkey, registerHotkey);
    QObject::connect(&hotkey, &clipitto::GlobalHotkey::activated, daemon.popup(),
                     [&daemon] { daemon.popup()->togglePopup(); });

    // The panic key: registered only while panic_key is on and a shortcut is set (a conflict is reported like the main one).
    clipitto::GlobalHotkey panicHotkey(nullptr, 2);
    const auto registerPanicHotkey = [&] {
        const QString shown = clipitto::applyPanicHotkey(panicHotkey, daemon.config());
        if (shown.isEmpty()) {
            daemon.removeStatusValue(QStringLiteral("panic_hotkey"));
        } else {
            if (shown.startsWith(QLatin1String("unavailable"))) {
                qWarning().noquote() << "panic hotkey:" << shown;
            }
            daemon.setStatusValue(QStringLiteral("panic_hotkey"), shown);
        }
    };
    registerPanicHotkey();
    QObject::connect(&daemon, &clipitto::Daemon::configReloaded, &panicHotkey, registerPanicHotkey);
    // Queued: the wipe runs from the event loop, not from inside the native hotkey dispatch.
    QObject::connect(&panicHotkey, &clipitto::GlobalHotkey::activated, &daemon, [&daemon] { daemon.panic(); },
                     Qt::QueuedConnection);

    // Translate selection: registered while a shortcut is set; never the popup's or the panic key's.
    clipitto::GlobalHotkey translateHotkey(nullptr, 3);
    const auto registerTranslateHotkey = [&] {
        const clipitto::Config& c = daemon.config();
        const QString key = QStringLiteral("translate_hotkey");
        if (c.translateHotkey.isEmpty()) {
            translateHotkey.clear();
            daemon.removeStatusValue(key);
            return;
        }
        const clipitto::TranslateShortcut plan = clipitto::translateShortcutFor(c);
        QString shown;
        QString error;
        if (!plan.wanted) {
            shown = QStringLiteral("unavailable: ") + plan.problem;
        } else if (!translateHotkey.setShortcut(plan.shortcut, &error)) {
            shown = QStringLiteral("unavailable: ") + error;
        } else {
            shown = translateHotkey.shortcut();
        }
        if (shown.startsWith(QLatin1String("unavailable"))) {
            translateHotkey.clear();
            qWarning().noquote() << "translate hotkey:" << shown;
        }
        daemon.setStatusValue(key, shown);
    };
    registerTranslateHotkey();
    QObject::connect(&daemon, &clipitto::Daemon::configReloaded, &translateHotkey, registerTranslateHotkey);
    QObject::connect(&translateHotkey, &clipitto::GlobalHotkey::activated, &daemon, [&daemon] { daemon.translateSelection(); },
                     Qt::QueuedConnection);
#endif

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // Tray icon (menu bar icon on macOS): the visible sign that ClipItTo runs, and the way to
    // quit it. The icon follows the theme chosen in Settings (and the desktop, for "system").
    QSystemTrayIcon tray(clipitto::ui::appIcon(clipitto::ui::currentThemeIsDark()));
    clipitto::ui::onThemeApplied([&tray] { tray.setIcon(clipitto::ui::appIcon(clipitto::ui::currentThemeIsDark())); });
    QMenu trayMenu;
    trayMenu.addAction(QObject::tr("Open ClipItTo"), daemon.popup(), [&daemon] { daemon.popup()->showPopup(); });
    trayMenu.addAction(QObject::tr("New password…"), daemon.popup(), &clipitto::ui::PopupWindow::createPassword);
    trayMenu.addAction(QObject::tr("Reload settings"), &daemon, &clipitto::Daemon::reloadConfig);
    if (!clipitto::Daemon::updatesDisabled()) { // the Store build is updated by the Store
        trayMenu.addAction(QObject::tr("Check for updates…"), &daemon, [&daemon] { daemon.checkForUpdates(); }); // only on click
    }
    trayMenu.addSeparator();
    trayMenu.addAction(QObject::tr("Quit ClipItTo"),&app, &QCoreApplication::quit);
#ifndef Q_OS_MACOS
    tray.setContextMenu(&trayMenu);
#else
    QObject::connect(&trayMenu, &QMenu::aboutToHide, &tray, [] { clipitto::ui::returnFocusIfNoWindow(); });
#endif
    const auto updateTooltip = [&] {
        QString tip = hotkey.isRegistered() ? QStringLiteral("ClipItTo (%1)").arg(hotkey.shortcut())
                                            : QStringLiteral("ClipItTo");
        if (daemon.gamingPaused()) {
            tip += QObject::tr(" - not recording while a game runs");
        }
        tray.setToolTip(tip);
    };
    updateTooltip();
    QObject::connect(&daemon, &clipitto::Daemon::configReloaded, &tray, updateTooltip);
    QObject::connect(&daemon, &clipitto::Daemon::gamingPausedChanged, &tray, updateTooltip);
    QObject::connect(&tray, &QSystemTrayIcon::activated, daemon.popup(),
                     [&daemon, &trayMenu](QSystemTrayIcon::ActivationReason reason) {
#ifdef Q_OS_MACOS
                         // macOS 27 opens a status item's own menu from a scene action, not a mouse
                         // event; Qt's menu observer then reads -[NSEvent clickCount] and AppKit aborts
                         // (issue #181). So the item has no menu of its own: a right or Control click
                         // shows it here, and a left click opens the popup as on the other platforms.
                         // Qt reports Unknown when the click came without a mouse event (macOS 27).
                         if (reason == QSystemTrayIcon::Context || clipitto::ui::secondaryClickHeld()) {
                             // A menu of an app that is not active stays open on a click elsewhere. The paste
                             // target is noted first: after this the app in front is ClipItTo.
                             clipitto::rememberPasteTarget();
                             clipitto::ui::bringAppToFront();
                             trayMenu.popup(QCursor::pos());
                             return;
                         }
                         if (reason == QSystemTrayIcon::Unknown) {
                             reason = QSystemTrayIcon::Trigger;
                         }
#endif
                         if (reason == QSystemTrayIcon::Trigger) {
                             daemon.popup()->togglePopup();
                         }
                     });
    tray.show();
    clipitto::setNotifyTray(&tray); // edited-text notices use the tray where the desktop has one
#else
    // Linux: plain GNOME shows no tray icons, so ClipItTo needs none (the shortcut and the popup do it all). Where the desktop
    // does show them (KDE, Xfce, Ubuntu's top bar with its AppIndicator extension), an icon gives the same menu as on
    // Windows, so Check for updates is not only in Settings. Notices keep using the desktop's notification service.
    std::unique_ptr<QSystemTrayIcon> linuxTray;
    QMenu linuxTrayMenu;
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        linuxTray = std::make_unique<QSystemTrayIcon>(clipitto::ui::appIcon(clipitto::ui::currentThemeIsDark()));
        QSystemTrayIcon* const icon = linuxTray.get();
        clipitto::ui::onThemeApplied([icon] { icon->setIcon(clipitto::ui::appIcon(clipitto::ui::currentThemeIsDark())); });
        linuxTrayMenu.addAction(QObject::tr("Open ClipItTo"), daemon.popup(), [&daemon] { daemon.popup()->showPopup(); });
        linuxTrayMenu.addAction(QObject::tr("New password…"), daemon.popup(), &clipitto::ui::PopupWindow::createPassword);
        linuxTrayMenu.addAction(QObject::tr("Settings…"), &daemon, [&daemon] { daemon.openSettings(); });
        linuxTrayMenu.addAction(QObject::tr("Reload settings"), &daemon, &clipitto::Daemon::reloadConfig);
        linuxTrayMenu.addAction(QObject::tr("Check for updates…"), &daemon, [&daemon] { daemon.checkForUpdates(); }); // only on click
        linuxTrayMenu.addSeparator();
        linuxTrayMenu.addAction(QObject::tr("Quit ClipItTo"), &app, &QCoreApplication::quit);
        icon->setContextMenu(&linuxTrayMenu);
        icon->setToolTip(QStringLiteral("ClipItTo"));
        QObject::connect(icon, &QSystemTrayIcon::activated, daemon.popup(), [&daemon](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger) {
                daemon.popup()->togglePopup();
            }
        });
        icon->show();
    }
#endif

    // However long shutting down takes (a translation stuck in the engine cannot be stopped, and Qt waits for its thread),
    // the process ends five seconds after the quit request: an installer or an upgrade must not be kept waiting.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] {
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            std::_Exit(0);
        }).detach();
    });
    return app.exec();
}
