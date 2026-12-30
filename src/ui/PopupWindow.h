#pragma once

#include "Config.h"
#include "Entry.h"
#include "TextTransform.h"
#include "Translation.h"
#include "HistoryModel.h"
#include "PasteAs.h"
#include "Prompts.h"
#include "db/Repository.h"

#include <QSet>
#include <QUrl>
#include <QElapsedTimer>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QDialog;
class QKeyEvent;
class QLabel;
class QMenu;
class QTimer;
class QWindow;
class QToolButton;

namespace clipitto {
class PasswordKeeper;
struct Config;
namespace db {
class Repository;
}
} // namespace clipitto

namespace clipitto::ui {

class FileThumbnails;
class HistoryView;
class SearchBar;
class SearchController;

// The popup: search bar and settings button on top; below, the collapsed group tree
// (Favorites first), pinned and recent copies. Built once and shown/hidden on demand. It
// edits stars, pins, groups and notes itself; copying the chosen entry back to the clipboard is
// the owner's job (connect entryActivated), and happens before the popup hides.
class PopupWindow : public QWidget {
    Q_OBJECT

public:
    // Asks the user for a value. `choices` is empty for free text. nullopt = cancelled.
    using Prompt = std::function<std::optional<QString>(QWidget* parent, const QString& current,
                                                        const QStringList& choices)>;
    using Notify = std::function<void(QWidget* parent, const QString& message)>;

    PopupWindow(db::Repository& repo, const Config& config, QWidget* parent = nullptr);
    ~PopupWindow() override;

    void applyConfig(const Config& config);
    // Where it last closed, e.g. remembered from an earlier run (popup_position = last).
    void setLastPosition(QPoint topLeft) { m_lastPosition = topLeft; }
    std::optional<QPoint> lastPosition() const { return m_lastPosition; }

    void showPopup(const QString& activationToken = {});
    void hidePopup();
    void togglePopup(const QString& activationToken = {});

    // A clip was stored while we may be visible: refresh the default view.
    void historyChanged();
    // Re-reads everything (e.g. after groups changed in the settings), keeping the selection.
    void refresh();
    // After the history was wiped without asking (the panic key): hides the popup (with `hide`), closes any box that is
    // open over it, forgets the search text, revealed passwords, thumbnails and the Paste once undo buffer, shows the
    // (now empty) list, and makes every translation or text reading that was started before it be ignored when it
    // answers, with no message.
    // `keepBusy`: the history is being converted (setBusy), which must stay on screen until that is over.
    void panicReset(bool hide = true, bool keepBusy = false);

    // Runs a dialog on top of the popup without the popup hiding on focus loss.
    int execDialog(QDialog& dialog);

    // Non-empty: the history is unavailable for a moment (e.g. being encrypted); the popup
    // shows the message and makes no database calls. Empty: back to normal.
    void setBusy(const QString& message);
    // A warning over the popup (kept open meanwhile). Uses the notify hook (tests replace it).
    void showMessage(const QString& message);
    bool isBusy() const { return !m_busyMessage.isEmpty() || !m_workingMessage.isEmpty(); }
    // A dialog or menu of the popup's is open (e.g. a translation shown, waiting for Paste or Close).
    bool hasOpenDialog() const { return m_modalDepth > 0; }

    void setGroupPrompt(Prompt prompt) { m_groupPrompt = std::move(prompt); }
    void setEditPrompt(EditPrompt prompt) { m_editPrompt = std::move(prompt); }
    // The largest text a copy may be edited to (max_item_bytes).
    void setMaxItemBytes(qint64 bytes) { m_maxItemBytes = bytes; }
    // A short line in place of the footer hints for a few seconds (no modal box).
    void flash(const QString& message);
    // Asks the desktop to bring the open popup, or the dialog over it, to the front; false when it offers no way to.
    void setBringForward(std::function<bool(bool dialog)> bringForward) { m_bringForward = std::move(bringForward); }
    // A line above the list that stays while something keeps ClipItTo from working as it should; empty: none.
    void setWarning(const QString& message);
    QString warning() const;
    void setTextPrompt(TextPrompt prompt) { m_textPrompt = std::move(prompt); }
    void setConfirmPrompt(ConfirmPrompt prompt) { m_confirm = std::move(prompt); }
    // Paste once (roadmap 17). The owner calls this after the paste keys were sent for copy `id`: it is forgotten
    // (secure delete) with a 10-second Undo; a pinned or starred copy is kept and only loses its mark; a password
    // copy is deleted only after asking (setDeletePasswordPrompt), every time. Nothing is logged but counts.
    void consumePasteOnce(qint64 id);
    void setDeletePasswordPrompt(ConfirmPrompt prompt) { m_deletePassword = std::move(prompt); }
    void setReplacePasswordPrompt(ConfirmPrompt prompt) { m_replacePassword = std::move(prompt); }
    // How long after the paste the question about a password copy comes (the pasted-into window has the keys first).
    void setOnceAskDelayMs(int ms) { m_onceAskDelayMs = ms; }
    // Puts the copy that Paste once just forgot back (until kUndoMs have passed); false when there is none.
    bool undoPasteOnce();
    bool undoPending() const { return m_undo.has_value(); }
    QToolButton* undoButton() const { return m_undoButton; }
    QLabel* searchNote() const { return m_searchNote; }
    static constexpr int kUndoMs = 10000;
    static constexpr int kReplaceUndoMs = 60000; // a replaced password: the popup has usually closed by then
    void setUndoMs(int ms); // tests shorten it
    void setQrView(QrView view) { m_qrView = std::move(view); }
    void setPasteEditPrompt(PasteEditPrompt prompt) { m_pasteEditPrompt = std::move(prompt); }
    void setPreviewView(PreviewView view) { m_previewView = std::move(view); }
    void setCompareView(CompareView view) { m_compareView = std::move(view); }
    // Opens a link, a mail address or a folder for "what fits the copy"; tests never start a browser. The default is
    // QDesktopServices::openUrl.
    void setOpenUrl(std::function<bool(const QUrl&)> open) { m_openUrl = std::move(open); }
    // Whether the daemon can type a text out key by key here (the "Type it out" item is hidden otherwise).
    void setCanTypeOut(bool can) { m_canTypeOut = can; }
    // Snippets: what {clipboard} stands for (the owner reads the system clipboard; a copy a password manager marked is
    // never read) and the box that asks for the {ask:Name} values.
    struct ClipboardText {
        enum class State { Ok, Marked, Empty, Busy };
        State state = State::Empty;
        QString text = {};
    };
    void setClipboardText(std::function<ClipboardText()> read) { m_clipboardText = std::move(read); }
    void setSnippetPrompt(SnippetPrompt prompt) { m_snippetPrompt = std::move(prompt); }
    // The right-click menu's Snippet: marks a text copy, or takes the mark off. One that is not kept anywhere yet goes
    // into the Snippets group, so that it is not pruned with the history.
    void toggleSnippet(qint64 id);
    static QString snippetsGroup() { return QStringLiteral("Snippets"); }
    void setNotify(Notify notify) { m_notify = std::move(notify); }
    // Shows a text that is not a problem (a translation, a hint): a quiet window without a warning icon or a
    // system beep. With `offerPaste` it has a Paste button; returns true when the user chose it.
    using TextViewer = std::function<bool(QWidget* parent, const QString& text, bool offerPaste)>;
    void setTextViewer(TextViewer viewer) { m_viewText = std::move(viewer); }
    void setPasswordPrompt(PasswordPrompt prompt) { m_passwordPrompt = std::move(prompt); }
    void setNamePrompt(NamePrompt prompt) { m_namePrompt = std::move(prompt); }
    void setNewPasswordPrompt(NewPasswordPrompt prompt) { m_newPasswordPrompt = std::move(prompt); }

    // "New password" (Ctrl+N, the menus): makes a random one and keeps it as a password copy; pastes it when asked to.
    void createPassword();

    // "Ask for a name after copying a password": opens the popup with the new copy selected
    // and a name box on it (`suggestion`, the app it came from, as placeholder). A typed name
    // becomes its note; with nothing typed (OK, Enter or Cancel) the suggestion is the note. The popup closes again
    // afterwards if it wasn't open, so the focus goes back to where the user was.
    void askPasswordNote(qint64 id, const QString& suggestion);

    // Password copies (null: none): shown hidden; showing, pasting and "not a password" ask
    // for the master password first, unless unlocked. The owner pastes them (entryActivated
    // comes after the unlock).
    void setPasswords(PasswordKeeper* keeper);
    // Windows Hello: tries it and reports whether it unlocked; the master password is asked
    // for when it didn't. Unset: master password only.
    using HelloUnlock = std::function<void(std::function<void(bool unlocked)> done)>;
    void setHelloUnlock(HelloUnlock hello) { m_helloUnlock = std::move(hello); }

    // Offline translation (see Translation.h): "Translate ▸" in the Paste as… menus.
    void setTranslation(TranslationSupport translation) { m_translation = std::move(translation); }

    // "Paste text from picture": reads the text in a stored picture (off the GUI thread, offline) and
    // calls `done(text, error)`; `available`/`reason` say whether this computer can (the menu entry is
    // shown disabled, with the reason, when not).
    using TextFromPicture = std::function<void(qint64 id, std::function<void(const QString& text, const QString& error)> done)>;
    void setTextFromPicture(TextFromPicture read, bool available, const QString& reason)
    {
        m_textFromPicture = std::move(read);
        m_textFromPictureAvailable = available;
        m_textFromPictureReason = reason;
    }
    // Runs `then` once passwords are unlocked (asking for that); not at all if cancelled.
    void withPasswordsUnlocked(std::function<void()> then);
    // Shows a password copy's text in its row for kRevealMs (asks to unlock first).
    void revealPassword(qint64 id);
    static constexpr int kRevealMs = 10000;

    // `clicked`: the copy's row that the menu is for; a copy can be listed in Recent and in its group. Not given: its first row.
    QMenu* createContextMenu(const Entry& entry, QWidget* parent, const QModelIndex& clicked = {});
    // The transforms for a text copy (Shift+Enter, and a submenu of the right-click menu).
    QMenu* createPasteAsMenu(const Entry& entry, QWidget* parent);
    QAction* addPasteOnceItem(QMenu* menu, const QString& label, const Entry& entry); // the "Paste once" toggle, an item of the Paste as list
    void showQrCode(qint64 id);
    // What fits a text copy (SmartActions.h), as items of `menu`: open the link, write to the address, open the folder,
    // the colour written the other way, the result of the sum.
    void addSmartActions(QMenu* menu, const QString& text);
    void editAndPaste(qint64 id); // "Edit, then paste…"
    void previewIndex(const QModelIndex& index); // the big preview (Space); nothing for a password or a group row
    void rememberForCompare(qint64 id);
    void compareWithRemembered(qint64 id);
    qint64 rememberedForCompare() const { return m_compareId; }

    // "Show similar copies" (roadmap 22, PopupSimilar.cpp): the list shows only the copies whose text is the same as
    // copy `id`'s once normalised, or very close to it (see Similar.h). The scan runs in slices of a few ms on the GUI
    // thread's event loop, newest copies first, and stops after similar::kBudgetMs of scanning (a note says so). A
    // password or a picture is never compared (nothing happens for one). Esc, typing in the search box or closing the
    // popup leaves the view.
    void showSimilar(qint64 id);
    void leaveSimilar() { endSimilar(true); }
    bool similarActive() const { return m_similar != nullptr; }
    bool similarScanning() const; // the scan has not finished yet
    // "Keep this one, delete the others": asks ("Delete N similar copies and keep this one?"), then deletes the other
    // copies of the view, except pinned, starred, grouped and noted ones (counted in the message). One Undo (Ctrl+Shift+Z).
    void keepOnlyThis(qint64 keepId);
    QToolButton* keepOneButton() const { return m_keepOneButton; }
    // Tests: the scanning time allowed (default similar::kBudgetMs).
    void setSimilarBudgetMs(int ms) { m_similarBudgetMs = ms; }
    static void fixMnemonics(QMenu* menu);
    void addKeyboardLayoutEntries(QMenu* menu, const QString& text);
    void addNumberBits(QMenu* target, const QString& text);
    void pasteAs(const QModelIndex& index);
    void addOthersMenu(QMenu* menu, const QList<pasteas::Item>& items, const QStringList& shown,
                       const std::function<void(QMenu*, const QString&)>& addItem);
    // Reads the text in picture `id` and pastes it, changed by `kind` when given.
    void pasteTextFromPicture(qint64 id, std::optional<texttransform::Kind> kind = std::nullopt);
    QMenu* createPictureMenu(const Entry& picture, QWidget* parent);
    // "Translate ▸" with the installed packs (those that fit `text` when given); disabled with a hint when there is none.
    void addTranslateMenu(QMenu* menu, const QString& title, const QString& text, std::function<void(const QString& packId)> chosen, bool withPreview = false);
    void previewTranslation();
    // Translate selection (the daemon): the text translated and shown in a window, with Paste offered; works with the
    // popup closed. showTranslationNote shows a short message in the same kind of window.
    void showTranslationFor(QString text);
    void showTranslationNote(const QString& text) { showQuiet(text); }
    void showTranslationOf(QString text); // a copy: the entry it came from can go when the list refreshes
    bool showQuiet(const QString& text, bool offerPaste = false); // see setTextViewer
    // How long a translation may take before the popup stops waiting for it (tests shorten it).
    void setTranslateTimeoutMs(int ms) { m_translateTimeoutMs = ms; }
    void translateAndPaste(const QString& packId, const QString& text);
    void translateWithTimeout(const QString& packId, const QString& text, std::function<void(const QString&, const QString&)> done);
    void translatePictureAndPaste(qint64 id, const QString& packId);
    QMenu* createGroupMenu(const QString& path, QWidget* parent); // "" = the Groups row
    QMenu* createFavoritesMenu(QWidget* parent);
    void addOutOfRecentAction(QMenu* menu, const QString& path); // path "" = Favorites
    void setGroupOutOfRecent(const QString& path, bool out); // "" = Favorites

    SearchBar* searchBar() const { return m_search; }
    HistoryView* view() const { return m_view; }
    HistoryModel* model() const { return m_model; }
    SearchController* controller() const { return m_controller; }
    QToolButton* settingsButton() const { return m_settingsButton; }
    QToolButton* clearButton() const { return m_clearButton; }

    // Deletes the history after asking: unsaved copies, or with `everything` also starred,
    // pinned and grouped ones (groups stay). The Clear button and its menu call these.
    void clearHistory(bool everything);
    // Snapshots (roadmap 29, docs/snapshots-design.md). The menus call these. Each asks for a name where one is needed and
    // says what it did, including how many copies were skipped (passwords, pictures...).
    void saveCopyAsSnapshot(qint64 id);
    void addCopyToSnapshot(qint64 id, qint64 snapshotId);
    void saveGroupAsSnapshot(const QString& path);
    void openSnapshots(); // the Snapshots window (modal, like Settings' boxes)
    QWidget* dragHandle() const { return m_dragHandle; }

    // Hands a drag of the popup to the compositor (Wayland, where only it may move windows).
    // The popup stays open while the compositor holds the focus during the move. Returns
    // false where the platform can't do it. The move counts as over when the popup gets the
    // focus back, when the pointer comes back to it, or after kSystemMoveTimeoutMs; if it is
    // inactive by then (and hide_on_focus_loss is set), it closes.
    bool startSystemMove();
    // Tests: replaces QWindow::startSystemMove() (which the offscreen platform refuses).
    using SystemMoveStarter = std::function<bool(QWindow*)>;
    void setSystemMoveStarter(SystemMoveStarter starter) { m_systemMoveStarter = std::move(starter); }

    static constexpr int kSystemMoveTimeoutMs = 30000;
    static constexpr int kSystemMoveSettleMs = 300; // after the pointer is back, for the focus
    static constexpr int kFocusBackMs = 500; // after the name box closes, for the focus to return to the popup

signals:
    void entryActivated(const clipitto::Entry& entry);
    // "Paste as…": this text (the copy, transformed) goes to the clipboard and into the window; the
    // stored copy is not touched.
    void textActivated(const QString& text);
    // "Edit, then paste" with "keep as a new copy": this text is to be added to the history like a copy.
    void keepEditedRequested(const QString& text);
    // "Type it out": this text is to be typed key by key into the window the user came from. Never a password.
    void typeOutRequested(const QString& text);
    // "With formatting": paste the copy with its HTML version too (the owner reads it: Repository::richText).
    void richActivated(const clipitto::Entry& entry);
    // Ctrl+E saved a new text for this copy (its place and time are unchanged).
    void textEdited(qint64 id, const QString& text);
    // Ctrl+Shift+Enter (or the menu's paste once): paste this copy and forget it, marked or not. The owner pastes it,
    // then calls consumePasteOnce when the paste keys went out.
    void onceActivated(const clipitto::Entry& entry);
    // Quick paste (Ctrl+1…9): paste this copy like entryActivated, but it keeps its place in the history.
    void quickActivated(const clipitto::Entry& entry);
    void aboutToShow(); // before the popup takes focus (the previous window still has it)
    void closedAt(QPoint topLeft); // where it was when it hid (for popup_position = last)
    void visibilityChanged(bool visible);
    // The popup was asked for while it waits for another ClipItTo window, which may not have come to the front.
    void dialogLeftBehind();
    // A text copy became a password copy by hand ("Mark as password", or moved into the Passwords group): the owner
    // may ask for a name for it (askPasswordNote), as it does for a password captured with a marker.
    void passwordMarked(qint64 id);
    void passwordNameEnded(const QString& outcome); // "named", "left empty", "cancelled" or "timed out"
    void settingsRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool event(QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    // What to select again after the model is rebuilt.
    struct Selection {
        HistoryModel::Kind kind = HistoryModel::Kind::Entry;
        qint64 id = 0;
        QString path; // group path (groups; copies inside the group tree)
    };

    const Entry* entryFor(const QModelIndex& index) const;
    Selection selectionOf(const QModelIndex& index) const;
    void activate(const QModelIndex& index);
    void activateOnce(const QModelIndex& index); // Ctrl+Shift+Enter
    enum class Activation { Normal, Once, Quick };
    void activateWith(const QModelIndex& index, Activation how);
    bool quickPasteKey(const QKeyEvent& event); // true: it was quick paste's, and is dealt with
    bool fillSnippet(Entry& entry); // false: nothing to paste (cancelled, or a message was shown)
    void updateFooterHint();
    void togglePasteOnce(qint64 id);

    void forgetPasteOnce(qint64 id);
    void showUndoNotice();
    void offerToReplacePassword(qint64 id, const QString& name); // another password copy has this name already
    void endUndo();
    struct SimilarScan;
    void endSimilar(bool refreshList);
    void similarStep();
    void showSimilarRows();
    void dropSimilarRow(qint64 id); // the copy was deleted: the view is not read again from the history
    void openGroups();
    void toggleFavorite(qint64 id);
    void togglePin(qint64 id);
    void assignGroup(qint64 id, const QString& group, Selection follow);
    void moveItem(const QModelIndex& index, int delta); // a group, or a pinned copy
    void moveGroup(const QString& path, int delta);
    void editGroup(qint64 id);
    void editNote(qint64 id);
    enum class DeleteKind { Delete, LeaveRecent };
    DeleteKind deleteKind(const Entry& copy, const QModelIndex& row) const;
    void remove(const QModelIndex& index, bool focusList = true);
    void removeRow(const QModelIndex& index, DeleteKind kind, bool focusList = true);
    void deleteCopy(const Entry& copy, DeleteKind kind);
    void newGroup(const QString& parentPath);
    void renameGroup(const QString& path);
    void renameIndex(const QModelIndex& index); // F2
    void deleteGroup(const QString& path);
    void showContextMenu(const QModelIndex& index, const QPoint& globalPos);
    void markAsPassword(qint64 id);
    void unmarkPassword(qint64 id);
    // focusList: the user just acted on the list (edit, menu, dialog), so it gets focus back;
    // background refreshes leave focus where it is.
    void refreshSelecting(std::optional<Selection> selection, bool focusList = true);
    void settleSearch(); // runs a search that is still waiting for the typing to stop
    void onResultsUpdated();
    void placeOnScreen();
    void endSystemMove();
    QPixmap hoverPicture(qint64 id, qreal ratio); // the hover preview of a picture copy, sharp for the screen
    void forgetHoverPicture(); // the history changed or the popup closed: nothing of a picture stays

    // First of all: event() reads these while the child widgets below are still being constructed (their ChildAdded
    // events reach this object before the later members exist), so they must be initialised before any of them.
    bool m_systemMove = false; // the compositor is moving us: don't hide on focus loss
    bool m_pointerLeftDuringMove = false;
    db::Repository& m_repo;
    HistoryModel* m_model;
    QPixmap m_hoverPixmap; // the last hover preview only, so that hovering it again does not decode it again
    qint64 m_hoverId = 0;
    qreal m_hoverRatio = 0;
    SearchController* m_controller;
    SearchBar* m_search;
    QToolButton* m_settingsButton;
    QToolButton* m_clearButton;
    QWidget* m_dragHandle; // the app name: drag it to move the popup
    HistoryView* m_view;
    FileThumbnails* m_fileThumbnails = nullptr; // thumbnails of picture files in file lists (child)
    QLabel* m_footer;
    QLabel* m_searchNote; // regex search: "not a valid pattern: ..." / "stopped after 0.3 s: ..."; hidden otherwise
    QToolButton* m_undoButton; // "Undo" after a Paste once removal, for kUndoMs
    QTimer* m_undoTimer;
    int m_undoMs = kUndoMs;
    std::optional<db::Repository::Removed> m_undo;
    std::vector<db::Repository::Removed> m_undoMore; // the other copies of one "keep this one, delete the others"
    QString m_undoNotice; // the footer line while an Undo is on offer, when it is not the Paste once one
    std::unique_ptr<SimilarScan> m_similar;
    QTimer* m_similarTimer;
    QToolButton* m_keepOneButton;
    int m_similarBudgetMs = 200;
    int m_onceAskDelayMs = 250;
    bool m_askingDelete = false;
    Prompt m_groupPrompt;
    EditPrompt m_editPrompt;
    qint64 m_maxItemBytes = 1024 * 1024;
    QLabel* m_warning = nullptr;
    QString m_footerHint;
    TextPrompt m_textPrompt;
    ConfirmPrompt m_confirm;
    ConfirmPrompt m_replacePassword; // a new password copy got the name of another one
    ConfirmPrompt m_deletePassword; // "Delete this password copy?" after a Paste once of a password copy
    QrView m_qrView;
    PasteEditPrompt m_pasteEditPrompt;
    PreviewView m_previewView;
    CompareView m_compareView;
    std::function<bool(const QUrl&)> m_openUrl;
    bool m_canTypeOut = false;
    qint64 m_compareId = 0; // the copy "Compare: remember this copy" was chosen on; 0 = none
    std::function<ClipboardText()> m_clipboardText;
    SnippetPrompt m_snippetPrompt;
    Notify m_notify;
    TextViewer m_viewText;
    quint64 m_resetEpoch = 0; // counts panicReset() calls: answers of work started before one are dropped
    quint64 m_closings = 0; // counts the times the popup closed: slow work to be pasted is dropped if it did meanwhile
    int m_translateTimeoutMs = 30000;
    PasswordPrompt m_passwordPrompt;
    NamePrompt m_namePrompt;
    NewPasswordPrompt m_newPasswordPrompt;
    passwordmaker::Options m_newPasswordOptions; // as last chosen, until ClipItTo closes
    bool m_namingPassword = false; // a name box is open or about to open: one at a time
    PasswordKeeper* m_passwords = nullptr;
    TranslationSupport m_translation;
    QString m_pasteAsText; // paste_as_text / paste_as_picture: which Paste as… items, in what order
    QString m_pasteAsPicture;
    bool m_pasteAsOthers = true; // paste_as_others: an "Others" submenu with the unticked items
    QStringList m_keyboardLayouts; // layouts besides English that Paste as… converts to and from
    HelloUnlock m_helloUnlock;
    TextFromPicture m_textFromPicture;
    bool m_textFromPictureAvailable = false;
    QString m_textFromPictureReason;
    QTimer* m_revealTimer = nullptr; // hides revealed passwords again
    bool m_unlocking = false; // an unlock is running: don't start another
    bool m_hideOnFocusLoss = true;
    bool m_singleClick = true;
    PopupPosition m_position = PopupPosition::Cursor;
    StartFocus m_startFocus = StartFocus::Pinned;
    bool m_quickPaste = true;
    QuickPasteKey m_quickPasteKey = QuickPasteKey::Ctrl;
    int m_quickPasteCount = 9;
    QuickPasteFrom m_quickPasteFrom = QuickPasteFrom::Latest;
    bool m_openQuickGroups = false; // the popup just opened: open the groups whose copies have a number
    std::optional<QPoint> m_lastPosition; // where it last closed
    // The same notice for the popup's own work (reading or translating a text). Kept apart from setBusy(): its late end
    // must not open the list again while the history is being converted.
    void setWorking(const QString& message);
    // The end of slow work whose result is pasted, begun when m_closings was `closings`. False: the popup was closed since,
    // so nothing may be pasted or said any more (the user is typing somewhere else).
    bool endWorking(quint64 closings);
    void applyBusy();
    QString m_busyMessage;
    QString m_workingMessage;
    static constexpr int kLeftBehindMs = 500;
    static constexpr int kReopenMs = 150;
    std::function<bool(bool dialog)> m_bringForward;
    QElapsedTimer m_unfocused; // since the open popup lost the focus; invalid while it has it, or never had it
    int m_modalDepth = 0; // dialogs/menus open: don't hide on focus loss
    QTimer* m_reopen = nullptr; // a popup left behind another window is closed and opened anew
    QString m_reopenToken;
    QTimer* m_moveEnd = nullptr; // ends the move (backstop, or shortly after the pointer is back)
    SystemMoveStarter m_systemMoveStarter;
    std::optional<Selection> m_restore; // reselected after the next refresh
    QSet<QString> m_expanded; // expanded groups ("" = the Groups row); reset when shown
};

} // namespace clipitto::ui
