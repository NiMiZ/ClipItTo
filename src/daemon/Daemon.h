#pragma once

#include "AutoForget.h"
#include "BackendSelector.h"
#include "Config.h"
#include "ControlChannel.h"
#include "DesktopIntegration.h"
#include "Entry.h"
#include "ClipboardWriter.h"
#include "KeyStore.h"
#include "PasswordKeeper.h"
#include "PhoneNet.h"
#include "PairedPhones.h"
#include "PhoneSync.h"
#include "PhoneServer.h"
#include "PhoneWindow.h"
#include "UpdateController.h"
#include "ScreenLockWatcher.h"
#include "SelfTestChecks.h"
#include "SelfTestWindow.h"
#include "SessionEnv.h"
#include "Translate.h"
#include "Translation.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QVariantMap>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <thread>

namespace clipitto {

class CapturePipeline;
class GameWatcher;
class SyncService;
class LoginItem;
class ClipboardWriter;

namespace ui {
class PopupWindow;
}

namespace db {
class Db;
class Repository;
} // namespace db

// Tests: stand-ins for the language packs and the translation engine, so that the real worker plumbing (the pool, the
// guard, the answer back on the GUI thread) can run in a build without the engine.
struct FakeTranslation {
    QList<translate::Pack> packs;
    std::function<std::optional<QString>(const translate::Pack&, const QString& text, QString* error,
                                         const std::atomic<bool>& cancelled)>
        engine;
};

// Tests: a stand-in for the text recognition (Ocr.h), so that reading pictures can be tested in a build without an engine.
struct FakeOcr {
    std::function<std::optional<QString>(const QByteArray& png, const QStringList& languages, QString* error)> recognize;
    // true: pretend this build has no text recognition, with `reason` as the explanation (what the popup would say).
    bool unavailable = false;
    QString reason;
};

struct DaemonOptions {
    std::shared_ptr<FakeOcr> fakeOcr; // null: the platform's text recognition
    std::shared_ptr<FakeTranslation> fakeTranslation; // null: the real packs and engine
    QString configPath;
    QString databasePath;
    SessionEnv session;
    QString wlPasteProgram = QStringLiteral("wl-paste");
    QString gsettingsProgram = QStringLiteral("gsettings"); // GNOME shortcut updates
    std::function<bool(const QString&)> shortcutFree; // whether another program owns it (Windows); null: can't be told
    bool canTakeWinV = false; // Windows' own Win+V can be turned off (not in the Store build: its registry writes are private)
    QString loginItemPath; // macOS launch agent; empty: ~/Library/LaunchAgents (tests set one)
    std::shared_ptr<KeyStore> keyStore; // holds the history key; null: encryption unavailable
    std::shared_ptr<KeyStore> matchKeyStore; // password copies' match key; null: no keyring
    std::shared_ptr<KeyStore> phoneKeyStore; // the paired phones' keys (entry "phone-keys"); null: no keyring
    PhoneSync::Options phoneSync; // tests: the loopback, any port, made-up interfaces
    std::shared_ptr<KeyStore> syncKeyStore; // the key made from the sync passphrase (entry "sync-key"); null: no keyring
    // Pastes with synthetic keys where there is no desktop integration (tests replace it, so
    // they never type real keys); returns false where that isn't possible.
    std::function<bool(PasteKeys)> syntheticPaste;
    // Replaces typing a piece of a text into the focused window ("Type it out"; tests never type real keys). Returns
    // false to say the window the typing started in is no longer in front. Null: the platform's own (Windows only).
    std::function<bool(const QString& piece)> syntheticType;
    // Whether Ctrl, Alt, Shift or Win is still held when the paste keys are due (tests). Null: the platform's answer, and
    // "no" where syntheticPaste is replaced.
    std::function<bool()> modifiersHeld;
    // Replaces the platform's answer to "which program gets the paste" (tests; see PasteKeys.h).
    std::function<PasteTarget()> pasteTarget;
    // Side notification (title, body); false = none could be shown, and the popup says it instead.
    // Null: the desktop's (D-Bus notifications on Linux, the tray's message elsewhere). Tests replace it.
    std::function<bool(const QString&, const QString&)> notify;
    // The sound for "Play a sound when something is copied". Null: the knock sound (ui/CopySound.h). Tests replace it.
    std::function<void()> playSound;
    bool verbose = false; // --verbose: debug lines and the log file for the whole run, whatever the debug_log setting says
    QString debugLogPath; // the diagnostic log file; empty: paths::debugLogFile() (tests set one)
    // Screen lock / sleep events for lock_on_screen_lock (ScreenLockWatcher.h). Null: none here, reported as
    // unsupported (main.cpp passes the platform's; tests pass a FakeScreenLockWatcher).
    std::shared_ptr<ScreenLockWatcher> screenLockWatcher;
    // "Ignore while gaming" (GameWatcher.h). Off unless main.cpp turns it on: tests must not depend on what runs on
    // the computer. They pass their own probe and server name.
    bool watchGames = false;
    std::function<bool()> fullScreenProbe;
    QString znimServer; // zNiM's status channel; empty: not asked
    int syncPollMs = 0; // how often the sync folder is checked; 0 = the default (a minute). Tests shorten it
    int syncDebounceMs = 3000; // after a change in the folder
    // "Receive from phone": tests shorten the timers and replace the network interfaces (null: this computer's).
    std::optional<phone::PhoneServer::Config> phoneConfig;
    std::function<QList<phone::InterfaceInfo>()> phoneInterfaces;
    // "Check for updates" (src/update): tests replace the network (null: the real one, created at the first check), the file
    // that remembers the last automatic check and the "Later" version (empty: next to the database), and the start-up delay.
    std::shared_ptr<update::Fetcher> updateFetcher;
    QString updateStatePath;
    int updateAutoDelayMs = 20000; // the automatic check (only when update_check_auto is on) waits this long after start
    // "After a restart, put the latest copy back": how long after start-up the clipboard is looked at, and whether it
    // is surely empty then (null: the platform's answer, which is "can't tell" outside Windows; tests answer).
    int restoreClipboardDelayMs = 1500;
    std::function<bool()> clipboardEmpty;
    int panicQuietMs = 500; // after a panic, copies arriving this long are ignored (one on its way must not put back what was wiped)
    int autoForgetIntervalMs = 60000; // how often the auto_forget rules run (tests shorten it)
    std::function<QDateTime()> autoForgetClock; // what "now" is for the rules; null: the system clock (tests)
};

// Owns everything that lives for the whole session: config, database, capture, the popup,
// the platform control channel (D-Bus on Linux) and the optional desktop integration
// (the GNOME Shell extension on Linux).
class Daemon : public QObject {
    Q_OBJECT

public:
    using StartResult = ControlChannel::StartResult;

    // The system keyring is about to be asked for the key `purpose` ("history" or "passwords"): says so in a
    // side notification (at most every ten minutes per purpose), because the keyring may show its own
    // "unlock" window and nobody would know what wanted it. Also what `--status` reports as "keyring".
    void announceKeyring(const QString& purpose);

    Daemon(DaemonOptions options, std::unique_ptr<ControlChannel> control,
           std::unique_ptr<DesktopIntegration> integration = nullptr, QObject* parent = nullptr);
    ~Daemon() override;

    StartResult start(QString* error = nullptr);
    void reloadConfig();
    // Opens the settings dialog over the popup (the popup's ⚙ button).
    void openSettings();
    // Saves the settings to the config file and applies them. On GNOME the shortcut is
    // (re)applied even when unchanged, so the first save creates it.
    bool applySettings(const Config& config, QString* error = nullptr);
    QVariantMap status() const;
    // Whether copies are not being recorded now because a game is running (the tray says so).
    bool gamingPaused() const;
    // Adds platform details (e.g. the Windows hotkey) to status().
    void setStatusValue(const QString& key, const QVariant& value) { m_extraStatus.insert(key, value); }
    void removeStatusValue(const QString& key) { m_extraStatus.remove(key); }
    // Win+V waits for the next sign-in to Windows; this shortcut opens the popup until then (empty: not waiting).
    void setUntilWinV(const QString& shortcut) { m_untilWinV = shortcut; }

    // The panic key (roadmap 20): one action, no question. Locks the password copies, empties the system clipboard
    // (unconditionally), and wipes the history exactly as "Clear everything, also in groups" does (pinned, starred and
    // grouped copies and the password copies go too; the groups, the settings and the vault stay). Nothing here logs
    // what was in the history. Triggered by `clipitto --panic` and the panic shortcut.
    struct PanicResult {
        bool locked = false; // the password copies are locked (false: no vault, or the open mode that cannot lock)
        ClipboardWriter::ClearResult clipboard = ClipboardWriter::ClearResult::Unsupported;
        bool wiped = false; // the history was deleted
        bool deferred = false; // the history file is being converted: it is wiped as soon as that is over
        qint64 deleted = 0;
    };
    PanicResult panic();

    bool isConverting() const { return m_converting; } // history being encrypted/decrypted
    bool isHistoryEncrypted() const { return m_encrypted; }
    // Whether encryption can be turned on here (build support + reachable keyring).
    bool encryptionAvailable(QString* why = nullptr) const;
    QString encryptionMissing() const; // what this build lacks for it, without asking the keyring; empty: nothing

    const Config& config() const { return m_config; }
    db::Repository* repository() const { return m_repo.get(); }
    ControlChannel* control() const { return m_control; }
    ui::PopupWindow* popup() const { return m_popup.get(); } // null until start() succeeded
    PasswordKeeper* passwords() const { return m_passwords.get(); } // null until start() succeeded
    SyncService* sync() const { return m_sync.get(); } // sync through a shared folder; null until start() succeeded
    // Runs the auto_forget rules now (as the timer, the start and the popup opening do); returns how many copies went.
    // Does nothing without rules, while the history is converted or on a database error.
    qint64 runAutoForget();

    // "Check this installation" (roadmap 31): a runner for all the checks, not started yet (connect to its signals, then
    // start()). Returns the one already running, if there is one, so two callers share a run. `box` is the Settings window's
    // paste test box; without it the paste check is skipped. The runner is the daemon's child and deletes itself when done.
    selftest::Runner* createSelfTest(const selftest::PasteBox* box = nullptr);
    selftest::Env selfTestEnv(const selftest::PasteBox* box);
    // What Settings > Check this installation needs (the runner, and copying the report as an own write).
    ui::SelfTestSupport selfTestSupport();

    // "Receive from phone" (roadmap 28): opens the window and starts the local web server (or raises the window that is open).
    // `parent` owns the window (Settings passes itself, because its modal dialog blocks input to other windows); null: free.
    void openPhone(QWidget* parent = nullptr);
    // Stops the server and closes the window's address; `close` also closes the window (panic, quit).
    void stopPhone(phone::PhoneServer::StopReason reason, bool closeWindow = false);
    phone::PhoneServer* phoneServer() const { return m_phone.get(); }
    ui::PhoneWindow* phoneWindow() const { return m_phoneWindow; }
    ui::PhoneSupport phoneSupport();
    PhoneSync* phoneSync() const { return m_phoneSync.get(); }
    ui::PairedPhonesSupport pairedPhonesSupport();
    void announcePairedPhone(const QString& name); // so that nobody pairs a phone unseen
    // "Check for updates": asks cohenzco.com, in the background, and shows the answer. Only called by a click (Settings, tray
    // menu) and, when update_check_auto is on, once a day at start-up. See src/update/UpdateCheck.h.
    void checkForUpdates(QWidget* parent = nullptr);
    ui::UpdateController* updates(); // made at first use
    static bool updatesDisabled(); // running as the Microsoft Store (MSIX) build: no update check at all
    ui::UpdateSupport updateSupport();
    // Translate selection: copies the text selected in the program in front (Windows, macOS: presses Ctrl+C / ⌘C once the
    // shortcut's keys are let go; Linux: reads the PRIMARY selection, else the latest copy) and shows it translated, with
    // Paste offered. Nothing is pasted unless chosen there. See DaemonTranslateSelection.cpp.
    void translateSelection();

signals:
    void configReloaded();
    void gamingPausedChanged(bool paused);
    void encryptionFinished(bool ok, const QString& error); // after a runtime switch
    void shortcutApplied(); // after each GNOME shortcut update, whether or not it worked
    void panicShortcutApplied(); // after each GNOME update of the panic shortcut
    void translateShortcutApplied(); // after each GNOME update of the Translate selection shortcut

private:
    void startCapture();
    void onPhoneReceived(int id, phone::PhoneServer::Kind kind, const QByteArray& body);
    void onPhonePicture(int id, const QByteArray& body);
    void onPhoneText(int id, const QByteArray& body);
    void phoneItemFailed(int id, const QString& message);
    void phoneItemDone(int id, int chars, const QString& note);
    QString ocrUnavailableReason() const; // empty when text can be read (or tried)
    void pasteFromPhone(const QString& text);
    void probeCapture(std::function<void(selftest::CaptureOutcome)> done);
    void probePaste(const selftest::PasteBox& box, std::function<void(selftest::PasteOutcome)> done);
    PasteTarget currentPasteTarget() const; // what the next paste goes to, as far as the platform can tell
    QString passwordStateText() const; // the "passwords" line of --status, without the match-key note
    void loadConfig();
    QString debugLogPath() const;
    bool notify(const QString& title, const QString& body);
    void showAtNextOpen(const QString& text);
    bool copyForAssistant(const Entry& entry);
    bool showPasswordRequest(const QString& name, const QString& where);
    static constexpr int kPasswordRequestGapMs = 10000;
    QElapsedTimer m_lastPasswordRequest; // the last --ask-password that was shown
    bool m_applyingSettings = false; // the reload under way comes from the Settings window (the user's own change)
    void askPasswordNote(qint64 id, const QString& source); // the name box on a new password copy, when it is wanted
    void applyDebugLog(); // debug lines and the log file follow --verbose and the debug_log setting
    void reload(bool forceShortcut);
    void openHistory();
    QByteArray historyKey(bool create, QString* error) const;
    void setEncryption(bool on);
    void finishConversion(bool encrypted, const QString& error);
    void revertEncryptionSetting(); // after a failed runtime switch: config follows the file
    void applyDesktopShortcut();
    void applyPanicShortcut(); // GNOME: the second custom shortcut, or its removal; elsewhere only the status
    void applyTranslateShortcut(); // GNOME: a third custom shortcut (translate selection), or its removal
    bool wipeHistory(qint64* deleted); // Clear everything's database path, plus what lives beside it
    // Password copies follow the settings and the vault: kept or not, which group, unlock time.
    void applyPasswordSettings();
    // lock_on_screen_lock: starts or stops the watcher with the setting; a lock event locks the vault.
    void applyScreenLockWatch();
    void onScreenLocked(const QString& reason);
    void setUpWindowsHello(); // availability, and the popup's Hello unlock
    void setUpTranslation(); // the popup's Translate menus
    ui::TranslationSupport translationSupport();
    void indexNextPicture(); // search inside pictures: reads the next picture that was not read yet, one at a time
    void setUpOcr(); // whether text can be read from pictures here, and the popup's menu entry
    void onTextActivated(const QString& text);
    void onTypeOutRequested(const QString& text); // "Type it out": the text is typed, the clipboard is not touched
    void typeNextPiece(quint64 run, quint64 epoch, int waitedMs);
    void onKeepEditedRequested(const QString& text);
    void restoreClipboard(); // restore_clipboard: the latest copy back on an empty clipboard, once after start-up // "Edit, then paste" with "keep as a new copy"
    void onRichActivated(const Entry& entry);
    void onTextEdited(qint64 id, const QString& text);
    // Types the paste keys after the popup has hidden. `done(sent)` says whether they went out (false: paste_on_enter
    // is off, or this session cannot type them).
    void pasteIfWanted(std::function<void(bool sent)> done = {});
    // Once Ctrl, Alt, Shift and Win are up; not at all if a panic came since `epoch`.
    void sendPasteKeys(std::function<void(bool sent)> done, quint64 epoch, int waitedMs);
    bool modifiersHeldForPaste() const;
    void updateCaptureWarning(); // the popup says so when this session lets ClipItTo see only some copies
    bool m_saidPasteByHand = false;
    // `keepPlace` (quick paste): the copy does not become the latest, whatever latest_after_paste says.
    void pasteEntry(const Entry& entry, bool once, bool keepPlace = false);
    void onOnceActivated(const Entry& entry);
    void helloUnlock(std::function<void(bool)> done);
    void setWindowsHello(bool on, std::function<void(QString error)> done);
    QString cliCommand(const QString& option = QStringLiteral("--toggle")) const;
    LoginItem loginItem() const; // macOS: start at login
    void onEntryActivated(const Entry& entry);
    void onPopupVisibilityChanged(bool visible);
    bool integrationAvailable() const { return m_integration && m_integration->isAvailable(); }
    capture::Capabilities capabilities();

    DaemonOptions m_options;
    Config m_config;
    std::unique_ptr<db::Db> m_db;
    std::unique_ptr<db::Repository> m_repo;
    std::unique_ptr<PasswordKeeper> m_passwords;
    std::unique_ptr<GameWatcher> m_games; // before the pipeline, which asks it
    std::unique_ptr<CapturePipeline> m_pipeline;
    capture::Selection m_capture;
    std::unique_ptr<ClipboardWriter> m_writer;
    std::unique_ptr<ui::PopupWindow> m_popup; // declared last: destroyed first, it uses m_repo
    ControlChannel* m_control; // child of this
    DesktopIntegration* m_integration = nullptr; // child of this; may be null
    std::optional<bool> m_wlDataControl; // probed lazily, once
    QVariantMap m_extraStatus;
    QString m_untilWinV;
    bool m_encrypted = false;
    int m_debugLogOn = -1; // -1: not applied yet
    struct IncomingPicture {
        QByteArray data;
        QString mimeType;
        QStringList mimeTypes;
        QDateTime copiedAt;
    };
    // One decode at a time, so a flood of IngestImage calls can't pile up in memory; a newer picture replaces one
    // still waiting.
    void decodePicture(IncomingPicture picture);
    bool m_decodingPicture = false;
    std::optional<IncomingPicture> m_waitingPicture;
    bool m_converting = false;
    QHash<QString, QDateTime> m_keyringAsked; // purpose -> when the keyring was last asked for it
    bool m_indexing = false; // a picture is being read for the search
    bool m_indexFailed = false; // reading failed (no language data, ...): not tried again until the settings change
    QString m_encryptionError;
    QString m_startupWarning; // shown once, the first time the popup opens
    bool m_removeKeyAfterStart = false;
    QPointer<selftest::Runner> m_selfTest; // the run in progress
    QString m_lastNameBox; // outcome and time of the last password name box, for --status
    bool m_passwordNoticeShown = false; // "set a master password", once per session
    QTimer* m_clearPassword = nullptr; // takes a pasted password off the clipboard again
    void clearPastedPassword(); // now, if it is still pending and still on the clipboard
    QTimer* m_forgetMore = nullptr; // the next step of a backlog, one at a time
    QTimer* m_forgetTimer = nullptr; // runs the auto_forget rules once a minute
    std::unique_ptr<autoforget::Pruner> m_forgetter;
    std::unique_ptr<SyncService> m_sync; // after m_repo: it is destroyed first
    std::unique_ptr<PhoneSync> m_phoneSync; // the same
    std::thread m_worker; // runs a conversion; the database belongs to it meanwhile
    QThreadPool m_shortcutPool; // one thread: GNOME shortcut updates run in order, off the GUI thread
    QThreadPool m_translatePool; // one thread: translating takes a second or two
    QThreadPool m_helloPool; // one thread: Windows Hello and text-recognition calls (blocking, WinRT; never on the GUI thread)
    bool m_helloAvailable = false;
    QString m_helloReason;
    std::unique_ptr<phone::PhoneServer> m_phone; // exists from the first "Receive from phone"; listens only while started
    QPointer<ui::PhoneWindow> m_phoneWindow;
    QPointer<QDialog> m_settingsDialog; // the one Settings window while it is open
    bool m_translatingSelection = false; // a Translate selection is waiting for its copy
    QPointer<QTimer> m_selectionPoll; // that wait; a panic stops it
    void cancelTranslateSelection();
    bool m_reloadAfterSettings = false; // a reload was asked for while Settings was open
    std::unique_ptr<ui::UpdateController> m_updates;
    QThreadPool m_phonePool; // one thread: pictures from the phone are decoded one after another
    quint64 m_phoneSession = 0; // counts stops: results of an earlier session are dropped
    bool m_selfTestCopy = false; // the self-test's marker copy is being captured: no sound for it
    bool m_soundPending = false; // a copy sound is already queued for this turn of the event loop
    void playCopySoundOnce();
    bool m_suppressIndex = false; // a picture from the phone is being stored: its text is set by the phone code, not read again
    std::optional<QList<translate::Pack>> m_packs; // the installed language packs as last read; empty: read them again
    QString m_typeText; // what "Type it out" is still typing; emptied when done, stopped or on a panic
    qsizetype m_typePos = 0;
    quint64 m_typeRun = 0; // counts "Type it out" requests: a new one ends the one before
    quint64 m_panicEpoch = 0; // counts panics: an answer that was started before one is dropped
    bool m_panicAfterConversion = false; // a panic came while the file was being converted
    quint64 m_panicShortcutRequest = 0;
    quint64 m_translateShortcutRequest = 0;
    quint64 m_shortcutRequest = 0; // results of older requests don't overwrite the status
};

} // namespace clipitto
