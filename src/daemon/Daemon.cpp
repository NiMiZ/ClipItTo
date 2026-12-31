#include "Daemon.h"

#include "DebugLog.h"

#include <algorithm>

#include "AiAccess.h"
#include "PasswordRules.h"
#include "CapturePipeline.h"
#include "ClipFilter.h"
#include "NativeClipboard.h"
#include "SelectionCheck.h"
#include "GameWatcher.h"
#include "GnomeShortcut.h"
#include "Hotkey.h"
#include "LoginItem.h"
#include "MacPaste.h"
#include "PanicHotkey.h"
#include "RunOn.h"
#include "Notify.h"
#include "SettingsDialog.h"
#include "SyncService.h"
#include "Theme.h"
#include "CopySound.h"
#include "ClipboardWriter.h"
#include "PopupWindow.h"
#include "WlPasteBackend.h"
#include "ImageCodec.h"
#include "Ocr.h"
#include "Translate.h"
#include "SyntheticPaste.h"
#include "WindowsHello.h"
#include "Paths.h"
#include "db/Migrator.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QRandomGenerator>
#include <QMessageBox>
#include <QSaveFile>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QMimeData>
#include <QThread>
#include <QThreadPool>
#include <QTime>
#include <QTimer>
#include <QtConcurrent>

Q_LOGGING_CATEGORY(lcDaemon, "clipitto.daemon")

namespace clipitto {

namespace {

// What {clipboard} in a snippet stands for. The markers come first: the text of a copy a password manager marked is never
// read. Not logged.
ui::PopupWindow::ClipboardText clipboardForSnippet(const ClipFilter& filter)
{
    using State = ui::PopupWindow::ClipboardText::State;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // Only where Qt shows real windows too: an offscreen run (tests) has a clipboard of its own.
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("windows") || platform == QLatin1String("cocoa")) {
        capture::NativeClipboardRead read;
        for (int tries = 0; tries < 4; ++tries) {
            if (tries > 0) {
                QThread::msleep(20); // another program is still writing it
            }
            read = capture::readNativeClipboard(/*readMarkedText=*/false);
            if (read.status != capture::NativeClipboardRead::Status::Busy) {
                break;
            }
        }
        switch (checkSelection(read)) {
        case SelectionCheck::Ok:
            return filter.isOwnPassword(read.text) ? ui::PopupWindow::ClipboardText{State::Marked}
                                                   : ui::PopupWindow::ClipboardText{State::Ok, read.text};
        case SelectionCheck::Marked:
            return {State::Marked};
        case SelectionCheck::Busy:
            return {State::Busy};
        case SelectionCheck::Empty:
            break;
        }
        return {State::Empty};
    }
#endif
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    const QStringList formats = data ? data->formats() : QStringList();
    if (ClipFilter::isSensitive(formats) || ClipFilter::isTransient(formats)) {
        return {State::Marked};
    }
    QString text = data ? data->text() : QString();
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")); // as the native readers do
    if (filter.isOwnPassword(text)) {
        return {State::Marked}; // a password pasted from ClipItTo: the GNOME extension cannot mark it
    }
    return text.trimmed().isEmpty() ? ui::PopupWindow::ClipboardText{} : ui::PopupWindow::ClipboardText{State::Ok, text};
}

QString displayName(SessionEnv::Display display)
{
    switch (display) {
    case SessionEnv::Display::Wayland:
        return QStringLiteral("wayland");
    case SessionEnv::Display::X11:
        return QStringLiteral("x11");
    case SessionEnv::Display::Windows:
        return QStringLiteral("windows");
    case SessionEnv::Display::MacOS:
        return QStringLiteral("macos");
    case SessionEnv::Display::Unknown:
        break;
    }
    return QStringLiteral("unknown");
}

db::Repository::Limits repositoryLimits(const Config& config)
{
    db::Repository::Limits limits;
    limits.favorites = config.favoritesLimit;
    return limits;
}

} // namespace

Daemon::Daemon(DaemonOptions options, std::unique_ptr<ControlChannel> control,
               std::unique_ptr<DesktopIntegration> integration, QObject* parent)
    : QObject(parent)
    , m_options(std::move(options))
    , m_control(control.release())
    , m_integration(integration.release())
{
    m_shortcutPool.setMaxThreadCount(1);
    m_clearPassword = new QTimer(this);
    m_clearPassword->setSingleShot(true);
    connect(m_clearPassword, &QTimer::timeout, this, &Daemon::clearPastedPassword);
    m_forgetMore = new QTimer(this);
    m_forgetMore->setSingleShot(true);
    connect(m_forgetMore, &QTimer::timeout, this, [this] { runAutoForget(); });
    m_forgetTimer = new QTimer(this);
    m_forgetTimer->setInterval(m_options.autoForgetIntervalMs);
    connect(m_forgetTimer, &QTimer::timeout, this, [this] { runAutoForget(); });
    // Quitting with a pasted password still waiting: it leaves the clipboard now, not after the program is gone.
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &Daemon::clearPastedPassword);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
            [this] { stopPhone(phone::PhoneServer::StopReason::Quit, true); });
    m_helloPool.setMaxThreadCount(1);
    m_translatePool.setMaxThreadCount(1);
    m_control->setParent(this);
    m_phonePool.setMaxThreadCount(1);
    m_control->setStatusProvider([this] { return status(); });
    m_control->setAssistantProvider([this](const QString& command, const QStringList& args) {
        // No history while its file is being converted (encryption turned on or off): answered as "try again".
        return ai::handle(m_converting ? nullptr : m_repo.get(), m_config.aiAccess, command, args,
                          {[this](const Entry& entry) { return copyForAssistant(entry); },
                           [this](const QString& name, const QString& where) { return showPasswordRequest(name, where); }});
    });
    m_control->setSelfTestProvider([this](ControlChannel::SelfTestReply reply) {
        selftest::Runner* runner = createSelfTest();
        connect(runner, &selftest::Runner::finished, this,
                [reply = std::move(reply)](const selftest::Report& report) { reply(report.toMap()); });
        if (!runner->isRunning()) {
            runner->start();
        }
    });
    connect(m_control, &ControlChannel::reloadRequested, this, &Daemon::reloadConfig);
    if (m_integration) {
        m_integration->setParent(this);
        // The extension can appear or vanish at any time: re-pick the capture backend.
        connect(m_integration, &DesktopIntegration::availabilityChanged, this, [this] {
            if (m_pipeline) {
                startCapture();
            }
        });
    }
}

void Daemon::clearPastedPassword()
{
    m_clearPassword->stop();
    if (!m_writer) {
        return;
    }
    // Only if the clipboard still holds our paste: never wipe what the user copied afterwards. (Nothing about
    // the text is logged: only what happened.)
    switch (m_writer->clearPassword()) {
    case ClipboardWriter::ClearResult::Cleared:
        qCDebug(lcDaemon) << "pasted password or Paste once copy taken off the clipboard";
        break;
    case ClipboardWriter::ClearResult::Changed:
        qCDebug(lcDaemon) << "pasted password or Paste once copy not cleared: the clipboard holds something else now";
        break;
    case ClipboardWriter::ClearResult::Unsupported:
        qCWarning(lcDaemon) << "pasted password or Paste once copy could not be taken off the clipboard on this system";
        break;
    case ClipboardWriter::ClearResult::NothingPending:
        break;
    }
}

void Daemon::decodePicture(IncomingPicture picture)
{
    if (m_decodingPicture) {
        m_waitingPicture = std::move(picture);
        return;
    }
    m_decodingPicture = true;
    capture::encodeImageDataAsync(picture.data, picture.mimeType, m_config.maxImageBytes, this,
                                  [this, mimeTypes = picture.mimeTypes, copiedAt = picture.copiedAt,
                                   epoch = m_panicEpoch](std::optional<ImageClip> clip) {
        m_decodingPicture = false;
        if (clip && m_pipeline && epoch == m_panicEpoch) { // not if a panic came while it was decoded
            clip->copiedAt = copiedAt;
            m_pipeline->processImage(*clip, mimeTypes);
        }
        if (m_waitingPicture) {
            decodePicture(*std::exchange(m_waitingPicture, std::nullopt));
        }
    });
}

// The panic key. Order matters: the passwords are locked first (their keys leave memory), then the clipboard is emptied
// (so nothing the capture sees afterwards is the old content), then the history is wiped. Each step is tried even when
// an earlier one failed. Only flags and a count are logged, never contents.
Daemon::PanicResult Daemon::panic()
{
    PanicResult result;
    m_waitingPicture.reset();
    stopPhone(phone::PhoneServer::StopReason::Panic, /*closeWindow=*/true); // nothing listens, and what it showed is gone
    if (m_phoneSync && m_phoneSync->isPairing()) {
        m_phoneSync->stopPairing(); // paired phones may still ask: that empties them
    }
    ++m_panicEpoch; // answers still on their way (a translation, a text read from a picture, a decoded picture) are dropped
    cancelTranslateSelection(); // a Translate selection waiting to copy copies nothing
    m_clearPassword->stop(); // a clear that was waiting has nothing left to do
    if (m_passwords) {
        m_passwords->lock();
        result.locked = m_passwords->isSetUp() && !m_passwords->isUnlocked();
    }
    if (m_writer) {
        result.clipboard = m_writer->clearAll();
    }
    if (m_pipeline) {
        m_pipeline->discardPending(m_options.panicQuietMs);
    }
    if (m_converting) {
        m_panicAfterConversion = true; // the file belongs to the conversion for now
        result.deferred = true;
    } else {
        result.wiped = wipeHistory(&result.deleted);
    }
    if (m_popup) {
        m_popup->panicReset(/*hide=*/true, /*keepBusy=*/m_converting); // hides, shows nothing: no list, no search text, no revealed password, no undo
    }
    if (m_pipeline) {
        // Again: the quiet period counts from the end. Wiping a big history can take longer than it, and a copy made before
        // the panic is delivered only after this returns.
        m_pipeline->discardPending(m_options.panicQuietMs);
    }
    qCInfo(lcDaemon) << "panic: history wiped" << result.wiped << "(" << result.deleted << "copies, deferred"
                     << result.deferred << "), passwords locked" << result.locked << ", clipboard"
                     << (result.clipboard == ClipboardWriter::ClearResult::Cleared ? "cleared" : "NOT cleared (unsupported here)");
    if (result.clipboard == ClipboardWriter::ClearResult::Unsupported) {
        qCWarning(lcDaemon) << "panic: the system clipboard could not be emptied on this system";
    }
    return result;
}

// The same database path as "Clear everything, also in groups" (Repository::clearHistory(true): every copy including
// pinned, starred, grouped and password copies, rich text with them; learned auto-grouping data; the search index merged;
// pages zeroed; the write-ahead log folded in; and every snapshot, the one thing "Clear everything" leaves), and the same ending (the popup forgets thumbnails and its undo buffer).
bool Daemon::wipeHistory(qint64* deleted)
{
    if (!m_repo) {
        return false;
    }
    try {
        const qint64 n = m_repo->clearHistory(true, /*alsoSnapshots=*/true); // snapshots hold copy text too
        if (deleted) {
            *deleted = n;
        }
        return true;
    } catch (const db::DbError& e) {
        qCWarning(lcDaemon) << "panic: wiping the history failed:" << e.what();
        return false;
    }
}

qint64 Daemon::runAutoForget()
{
    if (!m_forgetter || !m_repo || m_converting) {
        return 0;
    }
    if (m_pipeline && m_pipeline->isPaused()) {
        return 0; // the database belongs to a conversion
    }
    try {
        const qint64 removed = m_forgetter->run();
        if (m_forgetter->hasMore()) {
            // A big backlog (a new rule on a long history) goes on in small steps, so the window never freezes.
            if (!m_forgetMore->isActive()) {
                m_forgetMore->start(100);
            }
        }
        if (removed > 0) {
            qCDebug(lcDaemon) << "auto-forget removed" << removed << "copies"; // a count, never contents
            if (m_popup) {
                m_popup->historyChanged(); // silent: the list just follows
            }
        }
        return removed;
    } catch (const db::DbError& e) {
        qCWarning(lcDaemon) << "auto-forget failed:" << e.what();
        return 0;
    }
}

Daemon::~Daemon()
{
    stopPhone(phone::PhoneServer::StopReason::Quit, /*closeWindow=*/true);
    m_phonePool.waitForDone();
    if (m_options.screenLockWatcher) {
        m_options.screenLockWatcher->disconnect(this); // the test's watcher may outlive this daemon
        m_options.screenLockWatcher->stop();
    }
    clearPastedPassword(); // quit before the timer: leave nothing behind
    debuglog::stop(); // closes the log file (it stays on disk until the setting is turned off)
    hello::cancelPending(); // a Windows Hello prompt left open must not hold up quitting
    // Picture decodes still running use Qt's image plugins: let them finish while Qt is up.
    QThreadPool::globalInstance()->waitForDone();
    if (m_worker.joinable()) {
        m_worker.join(); // a conversion in flight: let it finish, the file stays consistent
    }
    if (m_pipeline && m_pipeline->isPaused()) {
        m_pipeline->setPaused(false); // store what was copied during that conversion
    }
    if (m_repo) {
        try {
            m_repo->optimize();
        } catch (const db::DbError& e) {
            qCWarning(lcDaemon) << "optimize on shutdown failed:" << e.what();
        }
    }
}

void Daemon::loadConfig()
{
    QStringList warnings;
    m_config = Config::load(m_options.configPath, &warnings);
    for (const QString& w : warnings) {
        qCWarning(lcDaemon).noquote() << m_options.configPath + QStringLiteral(": ") + w;
    }
    applyDebugLog();
}

Daemon::StartResult Daemon::start(QString* error)
{
    // Claim single-instance ownership first: a second instance must not touch the database.
    const StartResult controlResult = m_control->start(error);
    if (controlResult != StartResult::Ok) {
        return controlResult;
    }

    loadConfig();

    try {
        openHistory();
        db::migrate(*m_db);
        m_repo = std::make_unique<db::Repository>(*m_db);
        m_repo->setLimits(repositoryLimits(m_config));
        m_repo->setIgnoreCase(m_config.ignoreCase);
        m_repo->setSecretsPerNote(m_config.passwordsPerNote);
        m_repo->prune(m_config.maxHistory); // the limits may have been lowered since last run
        m_repo->pruneImages(m_config.maxImages);
        m_forgetter = std::make_unique<autoforget::Pruner>(*m_repo, m_options.autoForgetClock);
        m_forgetter->setRules(m_config.autoForget);
        runAutoForget();
        m_forgetTimer->start();
        m_sync = std::make_unique<SyncService>(*m_repo, m_options.syncKeyStore);
        m_sync->setBlockedCheck([this] { return m_converting; });
        if (m_options.syncPollMs > 0) {
            m_sync->setIntervals(m_options.syncPollMs, m_options.syncDebounceMs);
        }
        m_sync->applyConfig(m_config);
        m_phoneSync = std::make_unique<PhoneSync>(*m_repo, m_options.phoneKeyStore, m_options.phoneSync);
        m_phoneSync->setBlockedCheck([this] { return m_converting; });
        connect(m_phoneSync.get(), &PhoneSync::phonePaired, this, &Daemon::announcePairedPhone);
    } catch (const db::DbError& e) {
        m_repo.reset();
        m_db.reset();
        if (error) {
            *error = QString::fromUtf8(e.what());
        }
        return StartResult::Failed;
    }

    m_passwords = std::make_unique<PasswordKeeper>(*m_repo, m_options.matchKeyStore);
    m_passwords->reload();
    m_pipeline = std::make_unique<CapturePipeline>(*m_repo, m_config.maxHistory, m_config.maxItemBytes);
    m_pipeline->setImageLimits(m_config.maxImages, m_config.maxImageBytes);
    m_pipeline->setKeepFormatting(m_config.keepFormatting);
    m_pipeline->setAutoGrouping(m_config.autoGroup);
    if (m_options.watchGames) {
        m_games = std::make_unique<GameWatcher>(m_options.fullScreenProbe, m_options.znimServer);
        connect(m_games.get(), &GameWatcher::pausedChanged, this, &Daemon::gamingPausedChanged);
        m_pipeline->setHold([this] { return m_games->paused(); });
        m_games->setEnabled(m_config.ignoreWhileGaming);
    }
    if (!m_config.keepFormatting) {
        m_repo->clearAllRich(); // turned off while the daemon was down or converting: nothing stays behind
    }
    // Asked by the GNOME extension when a password was copied; after a no, the copy never gets here.
    m_control->setPasswordsWantedProvider([this] {
        const bool wanted = m_pipeline && m_pipeline->keepsPasswords();
        if (!wanted) {
            qCDebug(lcDaemon) << "password copied: not kept, password copies are off or no master password is set";
        }
        return wanted;
    });
    connect(m_passwords.get(), &PasswordKeeper::vaultChanged, this, &Daemon::applyPasswordSettings);
    connect(m_control, &ControlChannel::lockPasswordsRequested, m_passwords.get(), &PasswordKeeper::lock);
    if (m_options.screenLockWatcher) {
        connect(m_options.screenLockWatcher.get(), &ScreenLockWatcher::locked, this, &Daemon::onScreenLocked);
    }
    connect(m_control, &ControlChannel::panicRequested, this, [this] { panic(); });
    connect(m_control, &ControlChannel::phoneRequested, this, [this] { openPhone(); });
    connect(m_control, &ControlChannel::translateSelectionRequested, this, [this] { translateSelection(); });
    connect(m_control, &ControlChannel::translateTextRequested, this, [this](const QString& text) {
        if (m_popup && !m_popup->isBusy() && !m_popup->hasOpenDialog()) {
            m_popup->showTranslationFor(text);
        }
    });
    connect(m_control, &ControlChannel::quitRequested, this, [this] { stopPhone(phone::PhoneServer::StopReason::Quit, true); });
    connect(m_control, &ControlChannel::ingestRequested, m_pipeline.get(),
            [this](const QString& text, const QStringList& mimeTypes, const QString& html) {
                m_pipeline->process(text, mimeTypes, html);
            });
    // A picture from a capture helper (the GNOME extension), decoded off the GUI thread.
    connect(m_control, &ControlChannel::ingestImageRequested, this,
            [this](const QByteArray& data, const QString& mimeType, const QStringList& mimeTypes) {
                // Within the size limit, and marked secrets are refused before anything is decoded.
                // (Who may call is checked by the D-Bus channel.)
                if (!m_pipeline || m_pipeline->maxImages() == 0 || data.size() > m_config.maxImageBytes
                    || !capture::isSupportedImageType(mimeType) || ClipFilter::isSensitive(mimeTypes)
                    || m_pipeline->inQuietPeriod()) { // copied before a panic: decoding may outlast the quiet period
                    return;
                }
                decodePicture({data, mimeType, mimeTypes, QDateTime::currentDateTimeUtc()});
            });
    startCapture();

    m_writer = std::make_unique<ClipboardWriter>(QGuiApplication::clipboard(), m_pipeline->filter(), m_integration);
    if (m_config.restoreClipboard) {
        QTimer::singleShot(m_options.restoreClipboardDelayMs, this, &Daemon::restoreClipboard);
    }
    ui::applyTheme(m_config.theme);
    m_popup = std::make_unique<ui::PopupWindow>(*m_repo, m_config);
    connect(m_popup.get(), &ui::PopupWindow::dialogLeftBehind, this, [this] {
        if (m_options.session.display != SessionEnv::Display::Wayland) {
            return; // elsewhere a window can raise itself
        }
        const QString body = tr("Settings or a question is still open. Close it first: it may be behind other windows.");
        notify(QStringLiteral("ClipItTo"), body);
    });
    m_popup->setBringForward([this](bool dialog) {
        if (!integrationAvailable()) {
            return false;
        }
        if (dialog) {
            m_integration->activateDialog();
        } else {
            m_integration->activatePopup(m_config.popupPosition);
        }
        return true;
    });
    updateCaptureWarning();
    m_popup->setPasswords(m_passwords.get());
    setUpWindowsHello();
    setUpOcr();
    connect(m_pipeline.get(), &CapturePipeline::stored, this, [this](qint64, bool inserted) {
        playCopySoundOnce();
        if (inserted && !m_suppressIndex) {
            indexNextPicture();
        }
    });
    QTimer::singleShot(3000, this, [this] { indexNextPicture(); }); // the pictures from before
    setUpTranslation();
    connect(m_popup.get(), &ui::PopupWindow::settingsRequested, this, &Daemon::openSettings);
    connect(this, &Daemon::encryptionFinished, m_popup.get(), [this](bool ok, const QString& error) {
        if (!ok) {
            m_popup->showMessage(tr("Could not change the history encryption: %1").arg(error));
        }
    });
    connect(m_control, &ControlChannel::toggleRequested, m_popup.get(), &ui::PopupWindow::togglePopup);
    connect(m_control, &ControlChannel::showRequested, m_popup.get(), &ui::PopupWindow::showPopup);
    connect(m_control, &ControlChannel::hideRequested, m_popup.get(), &ui::PopupWindow::hidePopup);
    connect(m_popup.get(), &ui::PopupWindow::visibilityChanged, this, &Daemon::onPopupVisibilityChanged);
    // Before the list is read: what is due is gone when the popup shows.
    connect(m_popup.get(), &ui::PopupWindow::aboutToShow, this, [this] {
        m_packs.reset(); // a pack put in the folder by hand shows the next time the popup opens
        runAutoForget();
    });
    connect(m_popup.get(), &ui::PopupWindow::entryActivated, this, &Daemon::onEntryActivated);
    connect(m_popup.get(), &ui::PopupWindow::onceActivated, this, &Daemon::onOnceActivated);
    connect(m_popup.get(), &ui::PopupWindow::quickActivated, this, [this](const Entry& entry) {
        pasteEntry(entry, entry.pasteOnce, /*keepPlace=*/true); // quick paste: the numbers stay where they are
    });
    m_popup->setClipboardText([this] {
        return m_pipeline ? clipboardForSnippet(m_pipeline->filter()) : ui::PopupWindow::ClipboardText{};
    });
    connect(m_popup.get(), &ui::PopupWindow::textActivated, this, &Daemon::onTextActivated);
    connect(m_popup.get(), &ui::PopupWindow::richActivated, this, &Daemon::onRichActivated);
    connect(m_popup.get(), &ui::PopupWindow::typeOutRequested, this, &Daemon::onTypeOutRequested);
    connect(m_popup.get(), &ui::PopupWindow::keepEditedRequested, this, &Daemon::onKeepEditedRequested);
    m_popup->setCanTypeOut(m_options.syntheticType || canTypeText());
    connect(m_popup.get(), &ui::PopupWindow::textEdited, this, &Daemon::onTextEdited);
    m_popup->setMaxItemBytes(m_config.maxItemBytes);
    connect(m_popup.get(), &ui::PopupWindow::aboutToShow, this, [this] {
        rememberPasteTarget();
        if (integrationAvailable()) {
            m_integration->rememberPasteTarget();
        }
    });
    // popup_position = last: where the popup closed, kept next to the history across runs.
    const QString positionFile = QFileInfo(m_options.databasePath).dir().filePath(QStringLiteral("popup-position"));
    if (QFile file(positionFile); file.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> xy = file.readAll().simplified().split(' ');
        bool okX = false;
        bool okY = false;
        const int x = xy.value(0).toInt(&okX);
        const int y = xy.value(1).toInt(&okY);
        if (okX && okY) {
            m_popup->setLastPosition(QPoint(x, y));
        }
    }
    connect(m_popup.get(), &ui::PopupWindow::closedAt, this, [positionFile](QPoint topLeft) {
        QSaveFile file(positionFile);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QByteArray::number(topLeft.x()) + ' ' + QByteArray::number(topLeft.y()) + '\n');
            file.commit();
        }
    });
    connect(m_pipeline.get(), &CapturePipeline::stored, m_popup.get(), &ui::PopupWindow::historyChanged);
    connect(m_sync.get(), &SyncService::historyChanged, m_popup.get(), &ui::PopupWindow::historyChanged);
    connect(m_control, &ControlChannel::syncRequested, m_sync.get(), &SyncService::syncNow);
    connect(m_pipeline.get(), &CapturePipeline::autoFiled, m_popup.get(), &ui::PopupWindow::historyChanged);
    connect(m_pipeline.get(), &CapturePipeline::passwordSkipped, this, [this] {
        if (m_passwordNoticeShown) {
            return;
        }
        m_passwordNoticeShown = true;
        // A copy is usually made with the popup closed.
        showAtNextOpen(tr("A password was copied but not kept: set a master password in "
                          "Settings › Passwords to keep password copies, encrypted."));
    });
    // "Ask for a name after copying a password": open the popup with a name box on the new copy.
    connect(m_pipeline.get(), &CapturePipeline::passwordStored, this, &Daemon::askPasswordNote);
    // The same name box after a copy was turned into a password by hand (it has no source app to suggest).
    connect(m_popup.get(), &ui::PopupWindow::passwordMarked, this, [this](qint64 id) { askPasswordNote(id, QString()); });
    connect(m_popup.get(), &ui::PopupWindow::passwordNameEnded, this, [this](const QString& outcome) {
        m_lastNameBox = outcome + QStringLiteral(" at ") + QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
    });
    applyPasswordSettings();
    applyScreenLockWatch();

    if (m_removeKeyAfterStart) { // the history was decrypted and opened fine: the key is done
        QString removeError;
        if (!m_options.keyStore->remove(&removeError)) {
            qCWarning(lcDaemon).noquote() << "could not remove the old history key:" << removeError;
        }
        m_removeKeyAfterStart = false;
    }
    if (!m_startupWarning.isEmpty()) {
        qCWarning(lcDaemon).noquote() << m_startupWarning;
        showAtNextOpen(m_startupWarning);
    }
    applyDesktopShortcut();
    applyPanicShortcut();
    applyTranslateShortcut();
    // The automatic check is a setting that is off unless the user turned it on; read when the timer fires.
    QTimer::singleShot(m_options.updateAutoDelayMs, this, [this] {
        if (m_config.updateCheckAuto && !updatesDisabled()) {
            updates()->autoCheck(true);
        }
    });
    return StartResult::Ok;
}

void Daemon::startCapture()
{
    if (m_capture.backend) {
        m_capture.backend->stop();
    }
    m_capture = capture::selectBackend(m_config, m_options.session, capabilities(), QGuiApplication::clipboard(),
                                       m_options.wlPasteProgram);
    connect(m_capture.backend.get(), &capture::CaptureBackend::captured, m_pipeline.get(),
            &CapturePipeline::process);
    connect(m_capture.backend.get(), &capture::CaptureBackend::capturedImage, m_pipeline.get(),
            &CapturePipeline::processImage);
    m_capture.backend->setMaxImageBytes(m_config.maxImageBytes);
    m_capture.backend->setReadMarkedText(m_pipeline->keepsPasswords());
    m_capture.backend->setReadSource(!m_config.appRules.isEmpty());
    m_capture.backend->setReadRichText(m_config.keepFormatting);
    m_capture.backend->setWantsImages([this] { return m_pipeline && m_pipeline->wantsImages(); });
    m_capture.backend->start();

    if (m_capture.degraded) {
        qCWarning(lcDaemon).noquote() << "capture backend" << m_capture.backend->name() << "(degraded):"
                                      << m_capture.note;
    } else {
        qCInfo(lcDaemon).noquote() << "capture backend" << m_capture.backend->name() << "-" << m_capture.note;
    }
    updateCaptureWarning();
}

void Daemon::updateCaptureWarning()
{
    if (!m_popup) {
        return;
    }
    if (!m_capture.degraded || m_options.session.display != SessionEnv::Display::Wayland) {
        m_popup->setWarning(QString());
        return;
    }
    const QString effect = tr("Only the last copy is recorded, when this window opens, and you paste with Ctrl+V yourself.");
    if (!m_options.session.isGnome) {
        m_popup->setWarning(tr("This desktop does not let ClipItTo see your copies.") + QLatin1Char(' ') + effect);
        return;
    }
    const QString fix = qEnvironmentVariableIsSet("SNAP")
        ? tr("The snap cannot install it: use the .deb or the AppImage.")
        : qEnvironmentVariableIsSet("APPIMAGE")
        ? tr("Start the AppImage once with --install, then log out and back in.")
        : tr("Log out and back in. If this stays, run clipitto-setup in a terminal.");
    m_popup->setWarning(tr("ClipItTo's GNOME extension is not running.") + QLatin1Char(' ') + effect + QLatin1Char(' ') + fix);
}

capture::Capabilities Daemon::capabilities()
{
    capture::Capabilities caps;
    caps.gnomeExtension = integrationAvailable();
    // Probing spawns wl-paste and can take a few hundred ms, so only do it when it could matter.
    const bool wantsWlPaste = m_options.session.display == SessionEnv::Display::Wayland
        && m_config.backend == BackendChoice::Auto && !caps.gnomeExtension;
    if (wantsWlPaste && !m_wlDataControl) {
        m_wlDataControl = capture::WlPasteBackend::probe(m_options.wlPasteProgram);
    }
    caps.wlDataControl = m_wlDataControl.value_or(false);
    return caps;
}

void Daemon::onPopupVisibilityChanged(bool visible)
{
    if (visible && integrationAvailable()) {
        // Wayland compositors won't let us take focus ourselves; the shell can.
        m_integration->activatePopup(m_config.popupPosition);
    }
    emit m_control->visibilityChanged(visible);
}

void Daemon::onEntryActivated(const Entry& entry)
{
    pasteEntry(entry, entry.pasteOnce); // a copy marked Paste once is forgotten after this paste
}

void Daemon::onOnceActivated(const Entry& entry)
{
    pasteEntry(entry, true); // Ctrl+Shift+Enter: paste and forget, marked or not
}

void Daemon::pasteEntry(const Entry& entry, bool once, bool keepPlace)
{
    // Runs before the popup hides: without the shell integration on Wayland, setting the
    // clipboard needs our focus.
    if (once) {
        m_clearPassword->stop(); // a clear for an earlier paste must not take this one away; started after the paste
    }
    if (entry.image) {
        QByteArray png;
        try {
            png = m_repo->imageData(entry.id);
        } catch (const db::DbError& e) {
            qCWarning(lcDaemon) << "failed to read the picture:" << e.what();
        }
        if (png.isEmpty()) {
            return;
        }
        m_writer->setImage(png, entry.contentHash.mid(int(qstrlen("image:"))), once);
    } else if (entry.secret) {
        // The popup asked for the unlock already; it may have expired just now.
        std::optional<QByteArray> plain = m_passwords ? m_passwords->reveal(entry.id) : std::nullopt;
        if (!plain) {
            return;
        }
        QString text = QString::fromUtf8(*plain);
        PasswordVault::wipe(*plain);
        m_writer->setPassword(text);
        PasswordVault::wipe(text);
        if (!once && m_config.passwordClearSeconds > 0) {
            m_clearPassword->start(m_config.passwordClearSeconds * 1000);
        }
    } else if (once) {
        m_writer->setPassword(entry.content); // marked like a password: other managers skip it; cleared after the paste
    } else if (entry.snippet) {
        m_writer->setFilledSnippet(entry.content); // not the stored text: never to be taken for a new copy
    } else {
        m_writer->setText(entry.content);
    }
    if (m_config.latestAfterPaste && !entry.isSaved() && !keepPlace) {
        // As if it had been copied again: the latest in the history. A filed copy (starred,
        // pinned or in a group) stays where it is: Recent is not reshuffled by using it. (The clipboard's echo
        // of our own write is ignored by the capture filter either way.)
        try {
            m_repo->touch(entry.id);
        } catch (const db::DbError& e) {
            qCWarning(lcDaemon) << "failed to update last_used:" << e.what();
        }
    }

    if (!once) {
        pasteIfWanted();
        return;
    }
    // Paste once: the copy is forgotten only when the paste keys really went out, and the clipboard is emptied
    // (if it still holds it) a few seconds after that. Otherwise the copy stays, and so does the clipboard (the
    // user may paste by hand).
    const qint64 id = entry.id;
    const bool secret = entry.secret;
    pasteIfWanted([this, id, secret](bool sent) {
        if (!m_popup) {
            return;
        }
        if (!sent) {
            qCInfo(lcDaemon) << "paste once: the paste keys were not sent, the copy is kept";
            m_popup->flash(tr("Paste once: the copy was kept, because the paste keys could not be sent."));
            if (secret && m_config.passwordClearSeconds > 0) {
                m_clearPassword->start(m_config.passwordClearSeconds * 1000); // a password never lingers
            }
            return;
        }
        if (m_config.pasteOnceClearSeconds > 0) {
            m_clearPassword->start(m_config.pasteOnceClearSeconds * 1000);
        }
        m_popup->consumePasteOnce(id);
    });
}

void Daemon::onTextEdited(qint64 id, const QString& text)
{
    // Only the newest copy is what the clipboard holds (or would be pasted next): the system
    // clipboard follows its new text. The writer tells the capture filter, so no new entry appears.
    std::optional<qint64> newest;
    try {
        newest = m_repo->newestId();
    } catch (const db::DbError& e) {
        qCWarning(lcDaemon) << "failed to find the newest copy:" << e.what();
        return;
    }
    if (newest != id) {
        return;
    }
    m_writer->setText(text);
    const QString title = QStringLiteral("ClipItTo");
    const QString body = tr("ClipItTo: the clipboard now holds the edited text");
    const bool shown = notify(title, body);
    if (!shown && m_popup) {
        m_popup->flash(body);
    }
}

void Daemon::announceKeyring(const QString& purpose)
{
    if (QThread::currentThread() != thread()) {
        // The self-test reads the keyrings on a worker thread: the notice belongs on the GUI thread.
        QMetaObject::invokeMethod(this, [this, purpose] { announceKeyring(purpose); }, Qt::QueuedConnection);
        return;
    }
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime last = m_keyringAsked.value(purpose);
    m_keyringAsked.insert(purpose, now);
    if (last.isValid() && last.secsTo(now) < 600) {
        return;
    }
    const bool history = purpose == QLatin1String("history");
    const bool syncing = purpose == QLatin1String("sync");
    qCInfo(lcDaemon) << "asking the system keyring for the" << purpose << "key";
    const QString title = QStringLiteral("ClipItTo");
    const QString body = history
        ? tr("ClipItTo asks your keyring for the key that protects your history. If the keyring asks you to unlock "
             "it, that is why. (Turn off encryption in Settings to stop this.)")
        : syncing
        ? tr("ClipItTo asks your keyring for the key of your sync files; it is made from your sync passphrase, which is "
             "not stored. If the keyring asks you to unlock it, that is why. (Turn off sync in Settings to stop this.)")
        : purpose == QLatin1String("phones")
        ? tr("ClipItTo asks your keyring for the keys of your paired phones. If the keyring asks you to unlock it, "
             "that is why. (Remove the phones in Settings to stop this.)")
        : tr("ClipItTo asks your keyring for the key that finds a copied password again; it is not your master "
             "password. If the keyring asks you to unlock it, that is why.");
    const bool shown = notify(title, body);
    if (!shown && m_popup) {
        m_popup->flash(body);
    }
}

void Daemon::onRichActivated(const Entry& entry)
{
    // Runs before the popup hides, like onEntryActivated. A copy whose formatted version is gone (or was never
    // kept) is pasted as plain text.
    QString html;
    try {
        html = m_repo->richText(entry.id);
    } catch (const db::DbError& e) {
        qCWarning(lcDaemon) << "failed to read the formatted copy:" << e.what();
    }
    if (html.isEmpty()) {
        pasteEntry(entry, false);
        return;
    }
    m_writer->setRich(entry.content, html); // a marked copy is not consumed by a paste with changes (Paste as)
    if (m_config.latestAfterPaste && !entry.isSaved()) {
        try {
            m_repo->touch(entry.id);
        } catch (const db::DbError& e) {
            qCWarning(lcDaemon) << "failed to update last_used:" << e.what();
        }
    }
    pasteIfWanted();
}

void Daemon::onTextActivated(const QString& text)
{
    m_writer->setText(text); // a transformed copy: the stored one keeps its place and text
    pasteIfWanted();
}

void Daemon::restoreClipboard()
{
    if (!m_config.restoreClipboard || !m_repo || !m_writer) {
        return; // turned off meanwhile, or the history is not open (being converted, or its key is missing)
    }
    // Only where an empty clipboard can be told for sure from one that is busy or may not be read (Windows today):
    // what is on the clipboard is never replaced.
    if (!(m_options.clipboardEmpty ? m_options.clipboardEmpty() : clipboardKnownEmpty().value_or(false))) {
        return;
    }
    if (m_forgetter && m_forgetter->hasMore()) {
        return; // copies that are due to be forgotten are still there: none of them goes back
    }
    try {
        const std::vector<Entry> latest = m_repo->recent(1, /*unsavedOnly=*/false);
        if (latest.empty()) {
            return;
        }
        const Entry& e = latest.front();
        // The latest copy in the history or nothing: an older one in its place would not be what Ctrl+V is expected to
        // give. A password stays sealed, a text that looks like one or matches the user's password rules is not put
        // anywhere unasked, a Paste once copy was meant for one paste, and a snippet's stored text is its template.
        if (ai::offLimits(e) || e.snippet || (!e.image && passwordrules::matchesAny(m_config.passwordRules, e.content))) {
            return;
        }
        if (e.image) {
            const QByteArray png = m_repo->imageData(e.id);
            if (png.isEmpty()) {
                return;
            }
            m_writer->setImage(png, e.contentHash.mid(int(qstrlen("image:"))));
        } else {
            m_writer->setText(e.content);
        }
        qCInfo(lcDaemon) << "the clipboard was empty at start-up: the latest copy was put back on it";
    } catch (const db::DbError& err) {
        qCWarning(lcDaemon) << "putting the latest copy back failed:" << err.what();
    }
}

void Daemon::onKeepEditedRequested(const QString& text)
{
    // The same way in as a copy from the clipboard: the size limit, the pause and the password checks all apply.
    if (m_pipeline) {
        m_pipeline->setSentByUser(true); // asked for by hand: a running game does not hold it back
        m_pipeline->process(text, {QStringLiteral("text/plain")});
        m_pipeline->setSentByUser(false);
    }
}

// The popup may have stayed open while the user went to another program and back: the paste goes to the program they came
// from last. Not when another program is in front now: then what was remembered as the popup opened still counts.
static void refreshPasteTarget()
{
    if (QGuiApplication::applicationState() == Qt::ApplicationActive) {
        rememberPasteTarget();
    }
}

void Daemon::onTypeOutRequested(const QString& text)
{
    refreshPasteTarget();
    m_typeText = text;
    m_typePos = 0;
    // Give the window the user came from time to get the focus back after the popup hides, as for a paste.
    QTimer::singleShot(80, this, [this, run = ++m_typeRun, epoch = m_panicEpoch] { typeNextPiece(run, epoch, 0); });
}

void Daemon::typeNextPiece(quint64 run, quint64 epoch, int waitedMs)
{
    if (run != m_typeRun) {
        return; // a newer request took over
    }
    const auto stop = [this] {
        m_typeText.clear();
        m_typePos = 0;
    };
    if (epoch != m_panicEpoch) {
        stop(); // a panic: nothing more is typed
        return;
    }
    constexpr int kStepMs = 15;
    constexpr int kMaxWaitMs = 1500;
    // The keys of the shortcut that opened the menu may still be down, and would turn the letters into shortcuts.
    if (m_typePos == 0 && modifiersHeldForPaste()) {
        if (waitedMs < kMaxWaitMs) {
            QTimer::singleShot(kStepMs, this, [this, run, epoch, waitedMs] { typeNextPiece(run, epoch, waitedMs + kStepMs); });
        } else {
            stop(); // still held: Ctrl+Enter or Alt+Tab is not what the text says
            notify(QStringLiteral("ClipItTo"), tr("Nothing was typed: let go of Ctrl, Alt and Shift first."));
        }
        return;
    }
    constexpr qsizetype kPiece = 16; // a few keys at a time: remote desktops drop keys that come too fast
    const QString piece = m_typeText.mid(m_typePos, kPiece);
    const bool sent = m_options.syntheticType
                          ? m_options.syntheticType(piece)
                          : typeWithSyntheticKeys(piece, m_typePos == 0) == TypeResult::Sent;
    if (!sent) {
        const bool started = m_typePos > 0;
        stop();
        qCInfo(lcDaemon) << "type it out: stopped, the window is no longer in front";
        notify(QStringLiteral("ClipItTo"), started ? tr("Typing stopped: another window came to the front.")
                                                   : tr("Nothing was typed: the window you came from is not in front."));
        return;
    }
    m_typePos += piece.size();
    if (m_typePos >= m_typeText.size()) {
        stop();
        return;
    }
    QTimer::singleShot(kStepMs, this, [this, run, epoch] { typeNextPiece(run, epoch, 0); });
}

PasteTarget Daemon::currentPasteTarget() const
{
    return m_options.pasteTarget ? m_options.pasteTarget()
           : integrationAvailable() ? m_integration->pasteTarget()
                                    : rememberedPasteTarget();
}

void Daemon::pasteIfWanted(std::function<void(bool sent)> done)
{
    if (!m_config.pasteOnEnter) {
        if (done) {
            done(false);
        }
        return;
    }
    refreshPasteTarget();
    // Give the previously focused window time to get focus back after the popup hides.
    QTimer::singleShot(80, this, [this, epoch = m_panicEpoch, done = std::move(done)]() mutable {
        sendPasteKeys(std::move(done), epoch, 0);
    });
}

bool Daemon::modifiersHeldForPaste() const
{
    if (m_options.modifiersHeld) {
        return m_options.modifiersHeld();
    }
    // The GNOME extension waits by itself; a replaced paste (tests) must not depend on the real keyboard.
    return !m_options.syntheticPaste && !integrationAvailable() && modifierKeysHeld();
}

void Daemon::sendPasteKeys(std::function<void(bool sent)> done, quint64 epoch, int waitedMs)
{
    if (epoch != m_panicEpoch) {
        return; // a panic came in between: nothing is pasted any more
    }
    // After Alt+3 or Ctrl+Shift+Enter the keys may still be down, and would turn Ctrl+V into another shortcut.
    constexpr int kStepMs = 15;
    constexpr int kMaxWaitMs = 1500;
    if (waitedMs < kMaxWaitMs && modifiersHeldForPaste()) {
        QTimer::singleShot(kStepMs, this, [this, epoch, waitedMs, done = std::move(done)]() mutable {
            sendPasteKeys(std::move(done), epoch, waitedMs + kStepMs);
        });
        return;
    }
    bool sent = true;
    const PasteTarget target = currentPasteTarget();
    const pastekeys::Choice choice = pastekeys::choose(m_config.pasteKeys, m_config.pasteKeysPerApp,
                                                       m_config.pasteKeysApps, target);
    // Which kind of rule decided, never its pattern (the program's name) or what is pasted.
    qCDebug(lcDaemon).noquote() << "paste keys" << pastekeys::chordName(choice.keys)
                                << (choice.rule.isEmpty() ? QStringLiteral("(paste_keys)")
                                    : choice.builtIn      ? QStringLiteral("(a built-in rule)")
                                                          : QStringLiteral("(one of your rules)"));
    if (integrationAvailable()) {
        m_integration->paste(choice.keys); // a call over D-Bus with no answer: taken as sent
    } else if (!(m_options.syntheticPaste ? m_options.syntheticPaste(choice.keys)
                                          : pasteWithSyntheticKeys(choice.keys))) {
        qCInfo(lcDaemon) << "the paste keys were not sent: the window the user came from is gone or not in front, or this "
                            "session has no paste_on_enter (Wayland needs the GNOME Shell extension)";
        sent = false;
        if (m_options.session.display != SessionEnv::Display::Wayland) {
#ifdef Q_OS_WIN
            if (!done) { // each time: it is the exception here
                notify(QStringLiteral("ClipItTo"), tr("Copied, but not pasted: the window you came from is not in front. "
                                                      "Press Ctrl+V to paste it."));
            }
#endif
        } else if (!done && !m_saidPasteByHand) {
            m_saidPasteByHand = true; // once: the popup just closed, and nothing else shows that the copy is ready
            const QString body = tr("Copied. Press Ctrl+V to paste it.");
            notify(QStringLiteral("ClipItTo"), body);
        }
    }
    if (done) {
        done(sent);
    }
}

// Says it where the user looks, once: the next time the popup opens.
void Daemon::showAtNextOpen(const QString& text)
{
    if (!m_popup) {
        return;
    }
    auto* once = new QObject(this);
    connect(m_popup.get(), &ui::PopupWindow::visibilityChanged, once, [this, once, text](bool visible) {
        if (visible) {
            disconnect(m_popup.get(), nullptr, once, nullptr);
            once->deleteLater();
            QTimer::singleShot(0, m_popup.get(), [this, text] { m_popup->showMessage(text); });
        }
    });
}

// A desktop notification (the test's stand-in when there is one); false when none could be shown.
bool Daemon::notify(const QString& title, const QString& body)
{
    return m_options.notify ? m_options.notify(title, body) : desktopNotify(title, body);
}

// clipitto --copy: a copy an AI tool or a script asked for goes on the clipboard as it is. Never a password or a Paste
// once copy (AiAccess refuses those before this is reached; checked again here, since this is what writes).
bool Daemon::copyForAssistant(const Entry& entry)
{
    if (entry.secret || entry.pasteOnce || !m_writer || !m_repo) {
        return false;
    }
    if (entry.image) {
        QByteArray png;
        try {
            png = m_repo->imageData(entry.id);
        } catch (const db::DbError& e) {
            qCWarning(lcDaemon) << "failed to read the picture:" << e.what();
        }
        if (png.isEmpty()) {
            return false;
        }
        m_writer->setImage(png, entry.contentHash.mid(int(qstrlen("image:"))));
    } else if (entry.snippet) {
        m_writer->setFilledSnippet(entry.content); // the snippet's own text, placeholders unfilled: not a new copy
    } else {
        m_writer->setText(entry.content);
    }
    return true;
}

// clipitto --ask-password: an AI tool asks the user for a password. Only words on the screen: nothing is unlocked,
// found or put on the clipboard, and the popup is not opened (its paste would go to the window in front, which may
// be the tool's own). The user goes to the right field and pastes it themself. `name` and `where` are the tool's
// words, cleaned and cut by AiAccess; they are shown, never logged.
bool Daemon::showPasswordRequest(const QString& name, const QString& where)
{
    // One in ten seconds: a program must not be able to nag the user into pasting.
    if (m_lastPasswordRequest.isValid() && m_lastPasswordRequest.elapsed() < kPasswordRequestGapMs) {
        return false;
    }
    m_lastPasswordRequest.start();
    // ClipItTo's own words first, the tool's words last and in quotation marks: a cut-off notification loses the
    // tool's text, not the caution, and the tool cannot write a sentence that reads as ours.
    const QString body = where.isEmpty()
        ? tr("An AI tool asks for a password. Paste it yourself, only where it belongs. Its words: \"%1\"").arg(name)
        : tr("An AI tool asks for a password. Paste it yourself, only if the place is right. Its words: \"%1\", in "
             "\"%2\"").arg(name, where);
    qCInfo(lcDaemon) << "an AI tool asked for a password"; // never which, never where
    return notify(tr("ClipItTo: a password is asked for"), body); // not shown: the tool is told to ask the user itself
}

void Daemon::askPasswordNote(qint64 id, const QString& source)
{
    if (!m_config.passwordAskNote) {
        qCDebug(lcDaemon) << "name box not asked: password_ask_note is off";
    } else if (!m_popup) {
        qCDebug(lcDaemon) << "name box not asked: no popup";
    } else {
        m_popup->askPasswordNote(id, source);
    }
}

QString Daemon::debugLogPath() const
{
    return m_options.debugLogPath.isEmpty() ? paths::debugLogFile() : m_options.debugLogPath;
}

// Debug lines are on by default in Qt, so the off state is set explicitly. The file is for people who cannot read a console (the
// Windows daemon has none): written while --verbose is given or debug_log is on, and deleted when the setting is turned off.
void Daemon::applyDebugLog()
{
    const bool want = m_options.verbose || m_config.debugLog;
    if (int(want) == m_debugLogOn) {
        return;
    }
    const QString path = debugLogPath();
    const bool first = m_debugLogOn < 0;
    m_debugLogOn = int(want);
    if (want) {
        QLoggingCategory::setFilterRules(QStringLiteral("clipitto.*.debug=true"));
        paths::ensureParentDir(path);
        if (debuglog::start(path)) {
            qCInfo(lcDaemon).noquote() << "diagnostic log written to" << path;
            return;
        }
        qCWarning(lcDaemon).noquote() << "could not open the diagnostic log file" << path;
        m_debugLogOn = 0; // and the debug lines go off again below, as if it had not been asked for
    }
    QLoggingCategory::setFilterRules(QStringLiteral("clipitto.*.debug=false"));
    debuglog::stop();
    if (!first && !want) {
        debuglog::remove(path); // turned off: nothing is kept
    }
}

void Daemon::reloadConfig()
{
    if (m_settingsDialog) {
        // The open window holds the values from before the edit: applying the file now and then pressing OK there would
        // save those over it. Done when Settings closes (see openSettings).
        m_reloadAfterSettings = true;
        // Turning AI access off does not wait: it stops now, and the open window is told, so that OK does not turn it
        // back on.
        if (m_config.aiAccess && !Config::load(m_options.configPath).aiAccess) {
            m_config.aiAccess = false;
            if (auto* settings = qobject_cast<ui::SettingsDialog*>(m_settingsDialog.data())) {
                settings->aiAccessBox()->setChecked(false);
            }
        }
        return;
    }
    reload(false);
}

QString Daemon::encryptionMissing() const
{
    return !db::encryptionSupported() ? tr("this build has no encryption support")
        : !m_options.keyStore         ? tr("this build has no system keyring support")
                                      : QString();
}

bool Daemon::encryptionAvailable(QString* why) const
{
    if (const QString missing = encryptionMissing(); !missing.isEmpty()) {
        if (why) {
            *why = missing;
        }
        return false;
    }
    return m_options.keyStore->available(why);
}

QByteArray Daemon::historyKey(bool create, QString* error) const
{
    QString readError;
    if (const auto stored = m_options.keyStore->read(&readError)) {
        return *stored;
    }
    if (!readError.isEmpty() || !create) {
        if (error) {
            *error = readError.isEmpty() ? tr("no key is stored in the system keyring") : readError;
        }
        return {};
    }
    // A random 256-bit key: high entropy, so no password-strengthening is needed.
    std::array<quint32, 8> words{};
    QRandomGenerator::system()->fillRange(words.data(), qsizetype(words.size()));
    QByteArray key(reinterpret_cast<const char*>(words.data()), qsizetype(sizeof(words)));
    words.fill(0);
    QString keyError;
    // Read it back before trusting it: a keyring that only kept it for this session (or
    // dropped it) would make the history unreadable after the next login.
    if (!m_options.keyStore->write(key, &keyError)) {
        db::wipe(key);
        if (error) {
            *error = keyError;
        }
        return {};
    }
    std::optional<QByteArray> stored = m_options.keyStore->read(&keyError);
    if (!stored || *stored != key) {
        db::wipe(key);
        if (stored) {
            db::wipe(*stored);
        }
        if (error) {
            *error = keyError.isEmpty() ? tr("the system keyring did not keep the key") : keyError;
        }
        return {};
    }
    db::wipe(*stored);
    return key;
}

void Daemon::openHistory()
{
    const QString& path = m_options.databasePath;
    if (!paths::ensureParentDir(path)) {
        throw db::DbError("cannot create directory for " + path.toStdString(), 0);
    }
    const db::FileState state = db::probeFile(path);
    const bool encryptedOnDisk = state == db::FileState::Encrypted;
    const bool wanted = m_config.encryptHistory;
    m_encryptionError.clear();

    QByteArray key;
    if (encryptedOnDisk || wanted) {
        QString why;
        if (!encryptionAvailable(&why)) {
            if (encryptedOnDisk) {
                throw db::DbError(("the history is encrypted, but " + why).toStdString(), 0);
            }
            m_encryptionError = why; // asked for, can't be done here: stay plain, say why
        } else {
            QString keyError;
            key = historyKey(/*create=*/!encryptedOnDisk, &keyError);
            if (key.isEmpty() && encryptedOnDisk) {
                throw db::DbError(("the history is encrypted, but its key could not be read from the "
                                   "system keyring: " + keyError).toStdString(), 0);
            }
            m_encryptionError = keyError;
        }
    }

    m_db = std::make_unique<db::Db>(path, encryptedOnDisk ? key : QByteArray());
    db::configureConnection(*m_db);
    m_encrypted = encryptedOnDisk;
    // Bring the file in line with the setting. This runs before any window exists. A failed
    // conversion leaves the file as it was (journaled) and must not stop the daemon.
    try {
        if (wanted && !encryptedOnDisk && !key.isEmpty()) {
            m_db->rekey(key);
            m_encrypted = true;
        } else if (!wanted && encryptedOnDisk) {
            m_db->rekey({});
            m_encrypted = false;
            m_removeKeyAfterStart = true; // once the rest of the start has worked
        }
    } catch (const db::DbError& e) {
        m_encryptionError = QString::fromUtf8(e.what());
        qCWarning(lcDaemon).noquote() << "history encryption change at startup failed:" << m_encryptionError;
    }
    db::wipe(key);
    if (wanted && !m_encrypted) {
        m_startupWarning = tr("Your history is NOT encrypted, although encryption is turned on in the settings: %1")
                               .arg(m_encryptionError.isEmpty() ? tr("unknown reason") : m_encryptionError);
    }
    for (const char* suffix : {"", "-wal", "-shm"}) {
        paths::restrictToOwner(path + QLatin1String(suffix));
    }
}

void Daemon::setEncryption(bool on)
{
    if (on == m_encrypted || m_converting || !m_db) {
        return;
    }
    QByteArray key;
    if (on) {
        QString error;
        if (!encryptionAvailable(&error) || (key = historyKey(/*create=*/true, &error)).isEmpty()) {
            m_encryptionError = error;
            revertEncryptionSetting();
            emit encryptionFinished(false, error);
            return;
        }
    }
    // The conversion rewrites every page: do it off the GUI thread. Meanwhile nothing else
    // touches the database: capture waits in memory and the popup shows a notice.
    m_converting = true;
    m_encryptionError.clear();
    m_pipeline->setPaused(true);
    m_popup->setBusy(on ? tr("Encrypting the history…") : tr("Decrypting the history…"));
    db::Db* db = m_db.get();
    // The key moves into the worker (no copy stays here), which wipes it when done.
    m_worker = std::thread([this, db, key = std::move(key), on]() mutable {
        QString error;
        try {
            db->rekey(key);
        } catch (const db::DbError& e) {
            error = QString::fromUtf8(e.what());
        }
        db::wipe(key);
        QMetaObject::invokeMethod(this, [this, on, error] { finishConversion(on, error); }, Qt::QueuedConnection);
    });
}

void Daemon::revertEncryptionSetting()
{
    // Settings must show what is true on disk, not the request that failed.
    if (m_config.encryptHistory == m_encrypted) {
        return;
    }
    m_config.encryptHistory = m_encrypted;
    QString error;
    if (!m_config.save(m_options.configPath, &error)) {
        qCWarning(lcDaemon).noquote() << "could not save the reverted encryption setting:" << error;
    }
}

void Daemon::finishConversion(bool encrypted, const QString& error)
{
    if (m_worker.joinable()) {
        m_worker.join();
    }
    m_converting = false;
    if (!m_config.keepFormatting && m_repo) {
        m_repo->clearAllRich(); // turned off during the conversion
    }
    if (error.isEmpty()) {
        m_encrypted = encrypted;
        if (!encrypted) {
            QString removeError;
            if (!m_options.keyStore->remove(&removeError)) {
                qCWarning(lcDaemon).noquote() << "could not remove the old history key:" << removeError;
            }
        }
        qCInfo(lcDaemon) << "history" << (encrypted ? "encrypted" : "decrypted");
    } else {
        m_encryptionError = error;
        qCWarning(lcDaemon).noquote() << "history encryption change failed:" << error;
        revertEncryptionSetting();
    }
    if (m_panicAfterConversion) {
        // A panic came during the conversion: what was held back is dropped, and the wipe happens now.
        m_panicAfterConversion = false;
        m_pipeline->discardPending(m_options.panicQuietMs);
        qint64 deleted = 0;
        const bool wiped = wipeHistory(&deleted);
        qCInfo(lcDaemon) << "panic after the conversion: history wiped" << wiped << "(" << deleted << "copies)";
        m_popup->panicReset(/*hide=*/false);
        m_pipeline->discardPending(m_options.panicQuietMs); // again, as in panic(): it counts from the end
    }
    m_pipeline->setPaused(false); // store what was copied meanwhile
    m_popup->setBusy(QString());
    emit encryptionFinished(error.isEmpty(), error);
}

void Daemon::openSettings()
{
    if (!m_popup) {
        return;
    }
    m_packs.reset();
    // Asked again while it is open (it may sit behind other windows): the same window, never a second one.
    if (m_settingsDialog) {
        m_settingsDialog->show();
        m_settingsDialog->raise();
        m_settingsDialog->activateWindow();
        return;
    }
    if (m_converting) {
        m_popup->showMessage(tr("The history is being converted; try again in a moment."));
        return;
    }
    ui::ShortcutSupport support;
    if (m_options.session.display == SessionEnv::Display::Windows || m_options.session.display == SessionEnv::Display::MacOS) {
        support.note = tr("ClipItTo registers this shortcut itself.");
        support.canTakeWinV = m_options.canTakeWinV;
        support.untilWinV = m_untilWinV;
        if (m_options.shortcutFree) {
            support.problem = [this](const QString& shortcut) {
                // ClipItTo's own are registered already: they may be swapped between its settings.
                for (const QString& own : {m_config.hotkey, m_config.panicHotkey, m_config.translateHotkey}) {
                    const auto parsed = parseHotkey(own);
                    // (Not Win+V: Windows gets it back as soon as it no longer opens the popup.)
                    if (parsed && parsed->canonical == shortcut && shortcut != QLatin1String("Win+V")) {
                        return QString();
                    }
                }
                if (m_options.shortcutFree(shortcut)) {
                    return QString();
                }
                return shortcut == QLatin1String("Win+V")
                    ? tr("Win+V is taken by Windows, for its own clipboard history.")
                    : tr("%1 is already used by Windows or another program.").arg(shortcut);
            };
        }
    } else if (m_options.session.isGnome) {
        support.note = tr("Saved as the GNOME keyboard shortcut for ClipItTo.");
    } else {
        support.editable = false;
        support.note = tr("Bind \"clipitto --toggle\" to a shortcut in your desktop's keyboard settings.");
    }
    ui::EncryptionSupport encryption;
    // The keyring is asked once the window is made, and the window does not wait: a keyring can take 10 seconds to
    // answer (locked, or none running), and Settings seemed not to open.
    encryption.reason = encryptionMissing();
    encryption.checking = encryption.reason.isEmpty();
    encryption.active = m_encrypted;
    encryption.problem = m_encryptionError;
    ui::PasswordSupport passwords;
    passwords.keeper = m_passwords.get();
    passwords.helloAvailable = m_helloAvailable;
    passwords.helloReason = m_helloReason;
    passwords.helloName = hello::displayName();
    passwords.setHello = [this](bool on, std::function<void(QString)> done) { setWindowsHello(on, std::move(done)); };
    passwords.helloUnlock = [this](std::function<void(bool)> done) { helloUnlock(std::move(done)); };
    passwords.panicNow = [this] { panic(); };
    ui::StartupSupport startup;
    if (m_options.session.display == SessionEnv::Display::MacOS) {
        startup.available = true;
        startup.enabled = loginItem().isEnabled();
        startup.set = [this](bool on, QString* error) { return loginItem().setEnabled(on, error); };
    }
    ui::SyncSupport syncing;
    if (m_sync) {
        SyncService* service = m_sync.get();
        syncing.checking = true;
        syncing.hasPassphrase = [service] { return service->hasPassphrase(); };
        syncing.keyProblem = [service] { return service->keyProblem(); };
        syncing.setPassphrase = [service](const QString& folder, QByteArray passphrase, bool startNew,
                                          std::function<void(QString, bool)> done) {
            service->setPassphrase(folder, std::move(passphrase), startNew, std::move(done));
        };
        syncing.removePassphrase = [service] { service->removePassphrase(); };
        syncing.syncNow = [this, service] {
            // The folder typed in the dialog is only used once Settings is accepted: sync what is saved.
            service->applyConfig(m_config);
            service->syncNow();
        };
        syncing.status = [service] { return service->statusText(); };
        syncing.computerName = [] { return QSysInfo::machineHostName(); };
    }
    ui::SettingsDialog dialog(m_config, *m_repo, support, encryption, m_popup.get(), passwords, startup, translationSupport(),
                              std::move(syncing));
    dialog.setSelfTest(selfTestSupport());
    dialog.setLogViewer(debugLogPath(), selfTestSupport().copyText);
    dialog.setPhone(phoneSupport());
    dialog.setPairedPhones(pairedPhonesSupport());
    dialog.setUpdates(updateSupport());
    m_settingsDialog = &dialog;
    const QPointer<ui::SettingsDialog> open(&dialog); // an answer may come after it was closed
    if (encryption.checking) {
        m_options.keyStore->availableAsync([open, encryption](bool ok, const QString& why) mutable {
            if (open) {
                encryption.checking = false;
                encryption.available = ok;
                encryption.reason = why;
                open->setEncryptionSupport(encryption);
            }
        });
    }
    if (m_sync) {
        m_sync->availableAsync([open](bool ok, const QString& why) {
            if (open) {
                open->setSyncAvailable(ok, why);
            }
        });
    }
    const int result = m_popup->execDialog(dialog);
    m_settingsDialog = nullptr; // before anything below can ask for Settings again
    if (std::exchange(m_reloadAfterSettings, false)) {
        const bool keep = result == QDialog::Accepted
            && QMessageBox::question(m_popup.get(), tr("Settings"),
                                     tr("The settings file was reloaded while Settings was open. Save what is in Settings "
                                        "over it? No keeps the file as it is now."))
                == QMessageBox::Yes;
        if (!keep) {
            reload(false); // the file wins
            if (result != QDialog::Accepted && dialog.groupsChanged()) {
                m_popup->refresh();
            }
            return;
        }
    }
    if (result == QDialog::Accepted) {
        QString error;
        if (!applySettings(dialog.config(), &error)) {
            qCWarning(lcDaemon).noquote() << "saving settings failed:" << error;
            m_popup->showMessage(tr("Could not save the settings: %1").arg(error));
        }
    } else if (dialog.groupsChanged()) {
        m_popup->refresh();
    }
}

bool Daemon::applySettings(const Config& config, QString* error)
{
    if (!config.save(m_options.configPath, error)) {
        return false;
    }
    m_applyingSettings = true;
    reload(/*forceShortcut=*/true);
    m_applyingSettings = false;
    return true;
}

LoginItem Daemon::loginItem() const
{
    return LoginItem(m_options.loginItemPath.isEmpty() ? LoginItem::defaultPlistPath() : m_options.loginItemPath,
                     QCoreApplication::applicationFilePath());
}

QString Daemon::cliCommand(const QString& option) const
{
    // In an AppImage the binaries live in a mount that is gone after it quits: the shortcut
    // runs the AppImage itself, which hands --toggle to the CLI.
    if (const QString appImage = qEnvironmentVariable("APPIMAGE"); !appImage.isEmpty()) {
        return QLatin1Char('"') + appImage + QStringLiteral("\" ") + option;
    }
    const QString local = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("clipitto"));
    return (QFileInfo(local).isExecutable() ? local : QStringLiteral("clipitto")) + QLatin1Char(' ') + option;
}

// The panic shortcut. Windows and macOS register it in-process (main.cpp, applyPanicHotkey); GNOME keeps it as a second
// custom keyboard shortcut running `clipitto --panic`, removed again when the key is off; elsewhere the user binds the
// command. The status line "panic_hotkey" exists only while the panic key is on.
void Daemon::applyPanicShortcut()
{
    const QString key = QStringLiteral("panic_hotkey");
    if (m_options.session.display == SessionEnv::Display::Windows || m_options.session.display == SessionEnv::Display::MacOS) {
        emit panicShortcutApplied();
        return;
    }
    if (!m_options.session.isGnome) {
        if (m_config.panicKey) {
            setStatusValue(key, QStringLiteral("not set automatically: bind \"clipitto --panic\" in your desktop's keyboard settings"));
        } else {
            removeStatusValue(key);
        }
        emit panicShortcutApplied();
        return;
    }
    const PanicShortcut plan = panicShortcutFor(m_config);
    const quint64 request = ++m_panicShortcutRequest;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, plan, key, on = m_config.panicKey] {
        const QString error = watcher->result();
        watcher->deleteLater();
        if (request != m_panicShortcutRequest) {
            return; // a newer request is queued behind this one
        }
        if (!on) {
            removeStatusValue(key);
        } else if (!plan.problem.isEmpty()) {
            setStatusValue(key, QStringLiteral("unavailable: ") + plan.problem);
        } else if (!error.isEmpty()) {
            qCWarning(lcDaemon).noquote() << "could not set the GNOME panic shortcut:" << error;
            setStatusValue(key, QStringLiteral("not set: ") + error);
        } else {
            setStatusValue(key, plan.shortcut + QStringLiteral(" (GNOME)"));
        }
        emit panicShortcutApplied();
    });
    const QString program = m_options.gsettingsProgram;
    const auto hotkey = plan.wanted ? parseHotkey(plan.shortcut) : std::nullopt;
    watcher->setFuture(QtConcurrent::run(&m_shortcutPool, [accelerator = hotkey ? hotkey->gtkAccelerator : QString(),
                                                           command = cliCommand(QStringLiteral("--panic")), program] {
        QString error;
        const bool ok = accelerator.isEmpty()
            ? removeGnomeShortcut(&error, program) // off, or not usable: no binding stays behind
            : applyGnomeShortcut(accelerator, command, &error, program, QStringLiteral("clipitto-panic"),
                                 QStringLiteral("ClipItTo panic (wipes everything)"));
        return ok ? QString() : (error.isEmpty() ? QStringLiteral("gsettings failed") : error);
    }));
}

// The Translate selection shortcut. Windows and macOS register it in-process (main.cpp); GNOME keeps it as a custom
// keyboard shortcut running `clipitto --translate-selection`, removed again when none is set; elsewhere the user binds
// the command. The status line "translate_hotkey" exists only while a shortcut is set.
void Daemon::applyTranslateShortcut()
{
    const QString key = QStringLiteral("translate_hotkey");
    if (m_options.session.display == SessionEnv::Display::Windows || m_options.session.display == SessionEnv::Display::MacOS) {
        emit translateShortcutApplied();
        return;
    }
    if (!m_options.session.isGnome) {
        if (m_config.translateHotkey.isEmpty()) {
            removeStatusValue(key);
        } else {
            setStatusValue(key, QStringLiteral("not set automatically: bind \"clipitto --translate-selection\" in your "
                                               "desktop's keyboard settings"));
        }
        emit translateShortcutApplied();
        return;
    }
    const TranslateShortcut plan = translateShortcutFor(m_config);
    const quint64 request = ++m_translateShortcutRequest;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, plan, key, set = !m_config.translateHotkey.isEmpty()] {
        const QString error = watcher->result();
        watcher->deleteLater();
        if (request != m_translateShortcutRequest) {
            return; // a newer request is queued behind this one
        }
        if (!set) {
            removeStatusValue(key);
        } else if (!plan.problem.isEmpty()) {
            setStatusValue(key, QStringLiteral("unavailable: ") + plan.problem);
        } else if (!error.isEmpty()) {
            qCWarning(lcDaemon).noquote() << "could not set the GNOME translate shortcut:" << error;
            setStatusValue(key, QStringLiteral("not set: ") + error);
        } else {
            setStatusValue(key, plan.shortcut + QStringLiteral(" (GNOME)"));
        }
        emit translateShortcutApplied();
    });
    watcher->setFuture(QtConcurrent::run(&m_shortcutPool, [accelerator = plan.wanted ? plan.gtkAccelerator : QString(),
                                                           command = cliCommand(QStringLiteral("--translate-selection")),
                                                           program = m_options.gsettingsProgram] {
        QString error;
        const QString slot = QStringLiteral("clipitto-translate");
        const bool ok = accelerator.isEmpty()
            ? removeGnomeShortcut(&error, program, slot) // none set, or not usable: no binding stays behind
            : applyGnomeShortcut(accelerator, command, &error, program, slot,
                                 QStringLiteral("ClipItTo: translate selection"));
        return ok ? QString() : (error.isEmpty() ? QStringLiteral("gsettings failed") : error);
    }));
}

void Daemon::applyDesktopShortcut()
{
    // Windows and macOS register the hotkey in-process (see main.cpp, configReloaded) and
    // report it as "hotkey"; GNOME keeps it as a custom keyboard shortcut; elsewhere the user
    // binds `clipitto --toggle` themselves.
    if (m_options.session.display == SessionEnv::Display::Windows || m_options.session.display == SessionEnv::Display::MacOS) {
        return;
    }
    if (!m_options.session.isGnome) {
        setStatusValue(QStringLiteral("shortcut"),
                       QStringLiteral("not set automatically: bind \"clipitto --toggle\" in your desktop's keyboard settings"));
        return;
    }
    const auto hotkey = parseHotkey(m_config.hotkey);
    if (!hotkey) {
        qCWarning(lcDaemon).noquote() << "could not set the GNOME shortcut: unknown hotkey" << m_config.hotkey;
        setStatusValue(QStringLiteral("shortcut"), QStringLiteral("not set: unknown hotkey ") + m_config.hotkey);
        emit shortcutApplied();
        return;
    }
    // gsettings runs several times and each run may take seconds: keep it off the GUI thread.
    const quint64 request = ++m_shortcutRequest;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, shown = m_config.hotkey] {
        const QString error = watcher->result();
        watcher->deleteLater();
        if (request != m_shortcutRequest) {
            return; // a newer hotkey is queued behind this one
        }
        if (!error.isEmpty()) {
            qCWarning(lcDaemon).noquote() << "could not set the GNOME shortcut:" << error;
            setStatusValue(QStringLiteral("shortcut"), QStringLiteral("not set: ") + error);
        } else {
            setStatusValue(QStringLiteral("shortcut"), shown + QStringLiteral(" (GNOME)"));
        }
        emit shortcutApplied();
    });
    // Copies only: the job never touches the Daemon, so it is safe on the pool thread.
    watcher->setFuture(QtConcurrent::run(&m_shortcutPool, [accelerator = hotkey->gtkAccelerator,
                                                           command = cliCommand(),
                                                           program = m_options.gsettingsProgram] {
        QString error;
        if (applyGnomeShortcut(accelerator, command, &error, program)) {
            return QString();
        }
        return error.isEmpty() ? QStringLiteral("gsettings failed") : error;
    }));
}

namespace {

} // namespace

// Offline translation: the popup and Settings get the language packs and the engine through this struct.
ui::TranslationSupport Daemon::translationSupport()
{
    ui::TranslationSupport support;
    const std::shared_ptr<FakeTranslation> fake = m_options.fakeTranslation;
    support.builtIn = fake ? true : translate::builtIn();
    if (!support.builtIn) {
        return support;
    }
    const auto info = [](const translate::Pack& p) { return ui::TranslationPackInfo{p.id, p.label()}; };
    // Read from disk once per popup or Settings session: every Paste as menu asks, and each read lists a folder and
    // parses a file per pack.
    const auto installed = [this, fake] {
        if (fake) {
            return fake->packs;
        }
        if (!m_packs) {
            m_packs = translate::PackStore().installed();
        }
        return *m_packs;
    };
    support.packsFor = [info, installed](const QString& text) {
        QList<ui::TranslationPackInfo> out;
        for (const translate::Pack& pack : installed()) {
            if (text.isEmpty() || translate::fits(pack, text)) {
                out.push_back(info(pack));
            }
        }
        return out;
    };
    support.fits = [installed](const QString& packId, const QString& text) {
        for (const translate::Pack& pack : installed()) {
            if (pack.id == packId) {
                return translate::fits(pack, text);
            }
        }
        return false;
    };
    support.translate = [this, fake, installed](const QString& packId, const QString& text,
                                                std::function<void(const QString&, const QString&)> done) {
        // Answered at once, on this thread: a text this long can never finish inside the timeout, and its run
        // would keep every later translation waiting (see kMaxTranslateChars).
        if (text.size() > translate::kMaxTranslateChars) {
            done(QString(), tr("The text is too long to translate (more than %1 characters). Select a shorter part.")
                                .arg(translate::kMaxTranslateChars));
            return;
        }
        std::optional<translate::Pack> chosen;
        for (const translate::Pack& pack : installed()) {
            if (pack.id == packId) {
                chosen = pack;
            }
        }
        if (!chosen) {
            done(QString(), tr("That language pack is not installed."));
            return;
        }
        const quint64 epoch = m_panicEpoch;
        runOn<std::pair<QString, QString>>(
            &m_translatePool, this,
            [pack = *chosen, text, fake, seconds = m_config.translateTimeout] {
                QString error;
                std::optional<QString> out;
                if (fake && fake->engine) {
                    out = translate::runGuarded(
                        [fake, pack, text](QString* err, const std::atomic<bool>& cancelled) { return fake->engine(pack, text, err, cancelled); },
                        &error, std::clamp(seconds, 1, 10) * 1000);
                } else {
                    out = translate::translate(pack, text, &error, seconds);
                }
                if (!out) {
                    return std::pair<QString, QString>(QString(), error.isEmpty() ? QStringLiteral("Translation failed.") : error);
                }
                return std::pair<QString, QString>(*out, QString());
            },
            [this, done = std::move(done), epoch](std::pair<QString, QString> result) {
                if (epoch != m_panicEpoch) {
                    return; // a panic came meanwhile: the translation is dropped
                }
                done(result.first, result.second);
            });
    };
    support.install = [this](const QString& file, QString* error) {
        m_packs.reset();
        return translate::PackStore().install(file, error);
    };
    support.remove = [this](const QString& id) {
        m_packs.reset();
        return translate::PackStore().remove(id);
    };
    return support;
}

void Daemon::setUpTranslation()
{
    m_popup->setTranslation(translationSupport());
}

// One sound per turn of the event loop: a burst of copies (resuming from a pause) is one sound, not a rattle.
void Daemon::playCopySoundOnce()
{
    if (!m_config.copySound || m_selfTestCopy || m_soundPending) {
        return;
    }
    m_soundPending = true;
    QTimer::singleShot(0, this, [this] {
        m_soundPending = false;
        if (m_options.playSound) {
            m_options.playSound();
        } else {
            ui::playCopySound();
        }
    });
}

void Daemon::indexNextPicture()
{
    if (!m_config.indexPictures || !(m_options.fakeOcr || ocr::builtIn()) || m_indexing || m_indexFailed || m_converting || !m_repo) {
        return;
    }
    qint64 id = 0;
    QByteArray png;
    try {
        id = m_repo->nextPictureToIndex();
        if (id) {
            png = m_repo->imageData(id);
        }
    } catch (const db::DbError& e) {
        qCWarning(lcDaemon) << "search inside pictures:" << e.what();
        return;
    }
    if (!id) {
        return;
    }
    const auto next = [this] { QTimer::singleShot(0, this, [this] { indexNextPicture(); }); };
    if (png.isEmpty()) {
        m_repo->setPictureText(id, QString()); // nothing to read
        next();
        return;
    }
    m_indexing = true;
    const QStringList languages = ocr::parseLanguages(m_config.ocrLanguages);
    const std::shared_ptr<FakeOcr> fakeOcr = m_options.fakeOcr;
    const quint64 epoch = m_panicEpoch;
    runOn<std::pair<QString, QString>>(
        &m_helloPool, this,
        [png, languages, fakeOcr] {
            QString error;
            const std::optional<QString> text = fakeOcr ? fakeOcr->recognize(png, languages, &error)
                                                        : ocr::recognize(png, languages, &error);
            return text ? std::pair<QString, QString>(*text, QString())
                        : std::pair<QString, QString>(QString(), error.isEmpty() ? QStringLiteral("failed") : error);
        },
        [this, id, next, epoch](std::pair<QString, QString> result) {
            m_indexing = false;
            if (epoch != m_panicEpoch) {
                return; // a panic wiped the history meanwhile: nothing is recorded, nothing read next
            }
            if (!result.second.isEmpty()) {
                // Never the text itself in a log; the reason is the engine's message.
                qCInfo(lcDaemon) << "search inside pictures stopped:" << result.second;
                m_indexFailed = true;
                return;
            }
            if (!m_config.indexPictures) {
                return; // turned off while this one was read: record nothing (a "" would mean "read, nothing found")
            }
            try {
                m_repo->setPictureText(id, result.first);
            } catch (const db::DbError& e) {
                qCWarning(lcDaemon) << "search inside pictures:" << e.what();
                return;
            }
            next();
        });
}

void Daemon::setUpOcr()
{
    // Whether the build has text recognition is known at once; whether it can read right now (a language
    // installed, the data files) is found out when it is used, and said then. (Starting the engine here
    // ran Windows' WinRT at every start, and in every test.)
    QString why;
    const bool builtIn = m_options.fakeOcr || ocr::builtIn();
    if (!builtIn) {
        ocr::available(&why);
    }
    m_popup->setTextFromPicture(
        [this](qint64 id, std::function<void(const QString&, const QString&)> done) {
            QByteArray png;
            try {
                png = m_repo->imageData(id); // the database stays on this thread
            } catch (const db::DbError& e) {
                qCWarning(lcDaemon) << "failed to read the picture:" << e.what();
            }
            if (png.isEmpty()) {
                done(QString(), tr("The picture could not be read."));
                return;
            }
            const QStringList languages = ocr::parseLanguages(m_config.ocrLanguages);
            const std::shared_ptr<FakeOcr> fakeOcr = m_options.fakeOcr;
            const quint64 epoch = m_panicEpoch;
            runOn<std::pair<QString, QString>>(
                &m_helloPool, this, // the one WinRT thread (see WindowsHello_win.cpp)
                [png, languages, fakeOcr] {
                    QString error;
                    const std::optional<QString> text = fakeOcr ? fakeOcr->recognize(png, languages, &error)
                                                                : ocr::recognize(png, languages, &error);
                    if (!text) {
                        return std::pair<QString, QString>(
                            QString(), error.isEmpty() ? QStringLiteral("Text recognition failed.") : error);
                    }
                    return std::pair<QString, QString>(*text, QString());
                },
                [this, done = std::move(done), epoch](std::pair<QString, QString> result) {
                    if (epoch != m_panicEpoch) {
                        return; // a panic came meanwhile: the text read from the picture is dropped
                    }
                    done(result.first, result.second);
                });
        },
        builtIn, why);
}

void Daemon::setUpWindowsHello()
{
    runOn<std::pair<bool, QString>>(
        &m_helloPool, this,
        [] {
            QString why;
            const bool ok = hello::available(&why);
            return std::pair<bool, QString>(ok, why);
        },
        [this](std::pair<bool, QString> result) {
            m_helloAvailable = result.first;
            m_helloReason = result.second;
        });
    m_popup->setHelloUnlock([this](std::function<void(bool)> done) { helloUnlock(std::move(done)); });
}

void Daemon::helloUnlock(std::function<void(bool)> done)
{
    runOn<QByteArray>(
        &m_helloPool, this, [] { return hello::unlockKey(/*create=*/false); },
        [this, done = std::move(done)](QByteArray key) {
            const bool ok = !key.isEmpty() && m_passwords && m_passwords->unlockWithHelloKey(key);
            PasswordVault::wipe(key);
            done(ok);
        });
}

void Daemon::setWindowsHello(bool on, std::function<void(QString error)> done)
{
    if (!on) {
        if (m_passwords) {
            m_passwords->setHelloWrapped({});
        }
        runOn<bool>(&m_helloPool, this, [] { hello::removeKey(); return true; }, [done = std::move(done)](bool) {
            done(QString());
        });
        return;
    }
    runOn<std::pair<QByteArray, QString>>(
        &m_helloPool, this,
        [] {
            QString error;
            QByteArray key = hello::unlockKey(/*create=*/true, &error);
            return std::pair<QByteArray, QString>(key, error);
        },
        [this, done = std::move(done)](std::pair<QByteArray, QString> result) {
            QByteArray key = std::move(result.first);
            const QByteArray wrapped = !key.isEmpty() && m_passwords ? m_passwords->wrapForHello(key) : QByteArray();
            PasswordVault::wipe(key);
            if (wrapped.isEmpty()) {
                done(result.second.isEmpty() ? tr("unlock the passwords first") : result.second);
                return;
            }
            m_passwords->setHelloWrapped(wrapped);
            done(QString());
        });
}

void Daemon::applyScreenLockWatch()
{
    ScreenLockWatcher* watcher = m_options.screenLockWatcher.get();
    if (!watcher) {
        return;
    }
    if (m_config.lockOnScreenLock && !watcher->isWatching()) {
        QString why;
        if (watcher->start(&why)) {
            qCInfo(lcDaemon) << "watching for screen lock and sleep";
        } else {
            qCInfo(lcDaemon).noquote() << "screen lock and sleep are not watched here:" << why;
        }
    } else if (!m_config.lockOnScreenLock && watcher->isWatching()) {
        watcher->stop();
        qCInfo(lcDaemon) << "no longer watching for screen lock and sleep (setting is off)";
    }
}

// The same lock as `clipitto --lock` (PasswordKeeper::lock): wipes the key; does nothing when already locked or
// without a master password (open mode never locks). A pasted password still on the clipboard is not touched here.
void Daemon::onScreenLocked(const QString& reason)
{
    stopPhone(phone::PhoneServer::StopReason::User, /*closeWindow=*/true); // nobody is there to watch it
    if (!m_config.lockOnScreenLock || !m_passwords) {
        return;
    }
    qCInfo(lcDaemon).noquote() << "locking the passwords:" << reason;
    m_passwords->lock();
}

void Daemon::applyPasswordSettings()
{
    if (!m_pipeline || !m_passwords) {
        return;
    }
    m_passwords->setUnlockMinutes(m_config.passwordUnlockMinutes);
    m_pipeline->setDetectSecrets(m_config.detectSecrets);
    m_pipeline->setDetectPasswords(m_config.detectPasswords);
    m_pipeline->setPasswordRules(m_config.passwordRules);
    m_pipeline->setAppRules(m_config.appRules);
    m_pipeline->setOnceCodes(m_config.pasteOnceCodes);
    m_pipeline->setPasswordIgnore(m_config.passwordIgnoreBuiltin, m_config.passwordIgnore, m_config.passwordIgnoreOff);
    m_pipeline->setPasswords(&m_passwords->vault(), m_config.keepPasswords,
                             m_config.passwordsInGroup ? PasswordKeeper::passwordsGroup() : QString());
    if (m_config.passwordsInGroup && m_repo) {
        // By default the Passwords group is kept out of Recent; the rule is set once, when the group is made.
        try {
            if (!m_repo->groups().contains(PasswordKeeper::passwordsGroup())) {
                m_repo->setGroupHiddenFromRecent(PasswordKeeper::passwordsGroup(), true);
            }
        } catch (const db::DbError& e) {
            qWarning() << "creating the Passwords group failed:" << e.what();
        }
    }
    if (m_capture.backend) {
        m_capture.backend->setReadMarkedText(m_pipeline->keepsPasswords());
        m_capture.backend->setReadSource(!m_config.appRules.isEmpty());
    }
}

void Daemon::reload(bool forceShortcut)
{
    const Config previous = m_config;
    loadConfig();
    qCInfo(lcDaemon) << "configuration reloaded";
    if (!previous.aiAccess && m_config.aiAccess && !m_applyingSettings) {
        // Not from the Settings window: the file was edited, by the user or by a program. Said out loud, so that a
        // program cannot turn this on for itself unseen.
        qCWarning(lcDaemon) << "ai_access was turned on in the configuration file";
        notify(QStringLiteral("ClipItTo"), tr("AI access was turned on in the configuration file. If that was not you, turn it "
                                              "off in Settings > General."));
    }
    if (!m_pipeline) {
        return;
    }
    m_pipeline->setLimits(m_config.maxHistory, m_config.maxItemBytes);
    if (m_popup) {
        m_popup->setMaxItemBytes(m_config.maxItemBytes);
    }
    m_pipeline->setImageLimits(m_config.maxImages, m_config.maxImageBytes);
    m_pipeline->setKeepFormatting(m_config.keepFormatting);
    m_pipeline->setAutoGrouping(m_config.autoGroup);
    if (m_games) {
        m_games->setEnabled(m_config.ignoreWhileGaming);
    }
    if (m_capture.backend) {
        m_capture.backend->setMaxImageBytes(m_config.maxImageBytes);
        m_capture.backend->setReadRichText(m_config.keepFormatting);
    }
    m_repo->setLimits(repositoryLimits(m_config));
    try {
        m_repo->setIgnoreCase(m_config.ignoreCase);
    } catch (const db::DbError& e) {
        qCWarning(lcDaemon) << "changing the case rule failed:" << e.what();
    }
    m_repo->setSecretsPerNote(m_config.passwordsPerNote);
    applyPasswordSettings();
    applyScreenLockWatch();
    if (m_sync && !m_converting) {
        m_sync->applyConfig(m_config);
    }
    if (m_forgetter && m_config.autoForget != previous.autoForget) {
        m_forgetter->setRules(m_config.autoForget);
        runAutoForget(); // new rules take effect at once
    }
    if (m_config.theme != previous.theme) {
        ui::applyTheme(m_config.theme);
    }
    m_popup->applyConfig(m_config);
    if (forceShortcut || m_config.hotkey != previous.hotkey) {
        applyDesktopShortcut();
    }
    if (forceShortcut || m_config.hotkey != previous.hotkey || m_config.panicKey != previous.panicKey
        || m_config.panicHotkey != previous.panicHotkey) {
        applyPanicShortcut();
    }
    if (forceShortcut || m_config.translateHotkey != previous.translateHotkey || m_config.hotkey != previous.hotkey
        || m_config.panicKey != previous.panicKey || m_config.panicHotkey != previous.panicHotkey) {
        applyTranslateShortcut();
    }
    if (m_config.encryptHistory != previous.encryptHistory) {
        setEncryption(m_config.encryptHistory);
    }
    if (m_config.indexPictures != previous.indexPictures || m_config.ocrLanguages != previous.ocrLanguages) {
        m_indexFailed = false;
        if (!m_config.indexPictures && !m_converting) {
            m_repo->clearPictureText();
        } else {
            indexNextPicture();
        }
    }
    if (!m_config.keepFormatting && previous.keepFormatting && !m_converting) {
        m_repo->clearAllRich(); // turned off: the formatted versions kept so far are deleted
    }
    if (m_config.maxImages < previous.maxImages && !m_converting) {
        m_repo->pruneImages(m_config.maxImages); // 0: "don't record pictures" removes the unsaved ones
    }
    if (m_config.maxHistory < previous.maxHistory && !m_converting) {
        m_repo->prune(m_config.maxHistory);
    }
    if (m_config.backend != previous.backend || m_config.capturePrimary != previous.capturePrimary) {
        startCapture();
    }
    emit configReloaded();
}

QString Daemon::passwordStateText() const
{
    if (!m_passwords || !m_passwords->isSetUp()) {
        return QStringLiteral("off (no master password)");
    }
    if (!m_config.keepPasswords) {
        return QStringLiteral("not kept (turned off in the settings)");
    }
    if (m_passwords->isOpen()) {
        return QStringLiteral("open (no master password: not secure)");
    }
    if (m_passwords->isUnlocked()) {
        return QStringLiteral("unlocked (%1 min left)").arg((m_passwords->secondsLeft() + 59) / 60);
    }
    return QStringLiteral("locked");
}

bool Daemon::gamingPaused() const
{
    return m_games && m_games->paused();
}

QVariantMap Daemon::status() const
{
    QVariantMap s = m_extraStatus;
    s[QStringLiteral("version")] = QCoreApplication::applicationVersion();
    s[QStringLiteral("session")] = displayName(m_options.session.display);
    s[QStringLiteral("gnome")] = m_options.session.isGnome;
    s[QStringLiteral("config")] = m_options.configPath;
    s[QStringLiteral("database")] = m_options.databasePath;
    s[QStringLiteral("max_history")] = m_config.maxHistory;
    s[QStringLiteral("phone_receive")] = m_phone && m_phone->isListening()
        ? QStringLiteral("on (%1 s left)").arg(m_phone->remainingMs() / 1000)
        : QStringLiteral("off");
    s[QStringLiteral("visible")] = m_popup && m_popup->isVisible();
    s[QStringLiteral("desktop_integration")] = m_integration
        ? QStringLiteral("%1 (%2)").arg(m_integration->name(),
                                        m_integration->isAvailable() ? QStringLiteral("connected")
                                                                     : QStringLiteral("not running"))
        : QStringLiteral("none");
    if (m_capture.backend) {
        s[QStringLiteral("backend")] = m_capture.backend->name();
        s[QStringLiteral("backend_degraded")] = m_capture.degraded;
        s[QStringLiteral("backend_note")] = m_capture.note;
    }
    QString encryption = m_converting ? QStringLiteral("converting")
                         : m_encrypted ? QStringLiteral("on (system keyring)")
                                       : QStringLiteral("off");
    if (!m_encryptionError.isEmpty()) {
        encryption += QStringLiteral(" (problem: %1)").arg(m_encryptionError);
    }
    s[QStringLiteral("encryption")] = encryption;
    if (!m_keyringAsked.isEmpty()) {
        QStringList asked;
        for (auto it = m_keyringAsked.cbegin(); it != m_keyringAsked.cend(); ++it) {
            asked << QStringLiteral("%1 key at %2").arg(it.key(), it.value().toString(QStringLiteral("HH:mm:ss")));
        }
        asked.sort();
        s[QStringLiteral("keyring")] = QStringLiteral("last asked for: ") + asked.join(QStringLiteral(", "));
    }
    if (m_options.session.display == SessionEnv::Display::MacOS) {
        // Auto-paste (⌘V into the previous app) needs this permission; copying doesn't.
        s[QStringLiteral("accessibility")] = macAccessibilityGranted()
            ? QStringLiteral("granted")
            : QStringLiteral("not granted: auto-paste needs it (System Settings › Privacy & Security › Accessibility)");
        s[QStringLiteral("login_item")] = loginItem().isEnabled() ? QStringLiteral("on") : QStringLiteral("off");
    }
    if (m_passwords) {
        QString passwords = passwordStateText();
        if (m_passwords->isSetUp() && !m_passwords->canMatch()) {
            passwords += QStringLiteral("; whole-password search while locked is off (%1)").arg(m_passwords->matchProblem());
        }
        s[QStringLiteral("passwords")] = passwords;
        s[QStringLiteral("lock_on_screen_lock")] =
            !m_config.lockOnScreenLock ? QStringLiteral("off")
            : (m_options.screenLockWatcher && m_options.screenLockWatcher->isWatching()) ? QStringLiteral("on (watching)")
                                                                                         : QStringLiteral("on (unsupported here)");
        s[QStringLiteral("ignore_while_gaming")] = !m_config.ignoreWhileGaming ? QStringLiteral("off")
            : !fullScreenCheckSupported()                                     ? QStringLiteral("on (Windows only)")
            : gamingPaused()                                                  ? QStringLiteral("on (a game is running: not recording)")
                                                                              : QStringLiteral("on");
        const auto onOff = [](bool on) { return on ? QStringLiteral("on") : QStringLiteral("off"); };
        s[QStringLiteral("password_feature")] = QStringLiteral("ask_note %1, detect_secrets %2, detect_passwords %3, ignore built-in %6 + %7 of yours, match key %4, last name box: %5")
                                                    .arg(onOff(m_config.passwordAskNote), onOff(m_config.detectSecrets),
                                                         onOff(m_config.detectPasswords),
                                                         m_passwords->canMatch() ? QStringLiteral("available") : QStringLiteral("not available"),
                                                         m_lastNameBox.isEmpty() ? QStringLiteral("none yet") : m_lastNameBox,
                                                         onOff(m_config.passwordIgnoreBuiltin))
                                                    .arg(m_config.passwordIgnore.size());
    }
    if (m_sync) {
        s[QStringLiteral("sync")] = m_sync->statusLine();
    }
    if (m_repo && !m_converting) { // during a conversion the database belongs to the worker
        try {
            s[QStringLiteral("items")] = m_repo->count();
            s[QStringLiteral("unsaved_items")] = m_repo->countUnsaved();
            s[QStringLiteral("images")] = m_repo->countImages();
        } catch (const db::DbError& e) {
            s[QStringLiteral("error")] = QString::fromUtf8(e.what());
        }
    }
    return s;
}

} // namespace clipitto
