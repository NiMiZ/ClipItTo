#include "PopupWindow.h"
#include "PopupSimilar.h"

#include "AppIcon.h"
#include "Config.h"
#include "GroupPath.h"
#include "FileThumbnails.h"
#include "HistoryDelegate.h"
#include "HistoryView.h"
#include "ImageClip.h"
#include "MacApp.h"
#include "PasswordKeeper.h"
#include "NumberText.h"
#include "PasteAs.h"
#include "PlatformKeys.h"
#include "SearchBar.h"
#include "SnapshotsWindow.h"
#include "SearchController.h"
#include "SearchHelp.h"
#include "SmartActions.h"
#include "Snippet.h"
#include "TextTransform.h"
#include "Theme.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLoggingCategory>
#include <QMenu>
#include <QMouseEvent>
#include <QImage>
#include <QPixmapCache>
#include <QPointer>
#include <QPushButton>
#include <QMessageBox>
#include <QScreen>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <memory>

#include <algorithm>
#include <utility>

Q_LOGGING_CATEGORY(lcPopup, "clipitto.popup")

namespace clipitto::ui {

namespace {

using Kind = HistoryModel::Kind;

// Keeps the popup open while a dialog or menu has focus.
// A quiet window for a text that is not a problem: no warning icon, no beep (QMessageBox::warning has both). The
// text can be selected and copied; with `offerPaste` a Paste button is there too.
bool defaultTextViewer(QWidget* parent, const QString& text, bool offerPaste)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("ClipItTo"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* label = new QLabel(text, &dialog);
    label->setTextFormat(Qt::PlainText); // it can be made from a copy (a translation): never rendered as HTML
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    label->setMinimumWidth(320);
    label->setMaximumWidth(560);
    layout->addWidget(label);
    auto* buttons = new QDialogButtonBox(&dialog);
    QPushButton* paste = offerPaste ? buttons->addButton(QObject::tr("Paste"), QDialogButtonBox::AcceptRole) : nullptr;
    QPushButton* close = buttons->addButton(QObject::tr("Close"), QDialogButtonBox::RejectRole);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    (paste ? paste : close)->setDefault(true);
    return dialog.exec() == QDialog::Accepted;
}

class ModalGuard {
public:
    explicit ModalGuard(int& depth) : m_depth(depth) { ++m_depth; }
    ~ModalGuard() { --m_depth; }
    ModalGuard(const ModalGuard&) = delete;
    ModalGuard& operator=(const ModalGuard&) = delete;

private:
    int& m_depth;
};

// The app name at the start of the search row. Dragging it with the left button moves the
// popup (a frameless window has no title bar to drag).
class DragHandle : public QLabel {
public:
    explicit DragHandle(QWidget* parent) : QLabel(parent)
    {
        setCursor(Qt::OpenHandCursor);
        setToolTip(PopupWindow::tr("Drag to move the window"));
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) {
            QLabel::mousePressEvent(event);
            return;
        }
        m_grab = event->globalPosition().toPoint() - window()->pos();
        m_dragging = true;
        setCursor(Qt::ClosedHandCursor);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!m_dragging) {
            return;
        }
        if (QGuiApplication::platformName() == QLatin1String("wayland")) {
            // Only the compositor may move a Wayland window; it takes over the drag.
            m_dragging = false;
            setCursor(Qt::OpenHandCursor);
            if (auto* popup = qobject_cast<PopupWindow*>(window())) {
                popup->startSystemMove();
            } else if (QWindow* handle = window()->windowHandle()) {
                handle->startSystemMove();
            }
            return;
        }
        // Moved by us, not the window manager, so the popup keeps keyboard focus.
        window()->move(event->globalPosition().toPoint() - m_grab);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        m_dragging = false;
        setCursor(Qt::OpenHandCursor);
        QLabel::mouseReleaseEvent(event);
    }

private:
    QPoint m_grab; // pointer position relative to the window's top-left corner
    bool m_dragging = false;
};

// `topLeft` moved so that a window of `size` stays inside `area`; a window larger than the
// area keeps its top-left corner on it (qBound would be given min > max).
QPoint keepOnScreen(QPoint topLeft, const QSize& size, const QRect& area)
{
    topLeft.setX(std::max(area.left(), std::min(topLeft.x(), area.right() + 1 - size.width())));
    topLeft.setY(std::max(area.top(), std::min(topLeft.y(), area.bottom() + 1 - size.height())));
    return topLeft;
}

// "" stands for the Groups row in the expanded set.
QString expandKey(const HistoryModel& model, const QModelIndex& index)
{
    return model.kindAt(index) == Kind::GroupsRoot ? QString() : model.pathAt(index);
}

// Why a star, pin or group change was refused; empty when it was done. `group` is where
// the star would have gone.
QString refusal(db::Repository::Change change, const db::Repository::Limits& limits, const QString& group)
{
    switch (change) {
    case db::Repository::Change::Done:
        break;
    case db::Repository::Change::FavoritesFull:
        return PopupWindow::tr("Favorites already has %1 starred copies. Unstar one first, or allow more "
                               "in Settings (up to 20).")
            .arg(limits.favorites);
    case db::Repository::Change::GroupStarsFull:
        return PopupWindow::tr("%1 already has %2 starred copies. Unstar one there first.")
            .arg(groups::display(group))
            .arg(limits.starsPerGroup);
    case db::Repository::Change::PinsFull:
        return PopupWindow::tr("You can pin up to %1 copies. Unpin one first.").arg(limits.pins);
    }
    return {};
}

} // namespace

PopupWindow::PopupWindow(db::Repository& repo, const Config& config, QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
    , m_repo(repo)
    , m_model(new HistoryModel(this))
    , m_controller(new SearchController(repo, *m_model, this))
    , m_search(new SearchBar(this))
    , m_settingsButton(new QToolButton(this))
    , m_clearButton(new QToolButton(this))
    , m_dragHandle(new DragHandle(this))
    , m_view(new HistoryView(this))
    , m_footer(new QLabel(this))
    , m_searchNote(new QLabel(this))
    , m_undoButton(new QToolButton(this))
    , m_undoTimer(new QTimer(this))
    , m_similarTimer(new QTimer(this))
    , m_keepOneButton(new QToolButton(this))
    , m_groupPrompt(askGroup)
    , m_editPrompt(defaultEditPrompt())
    , m_textPrompt(defaultTextPrompt())
    , m_confirm(defaultConfirmPrompt())
    , m_replacePassword(defaultReplacePasswordPrompt())
    , m_deletePassword(defaultDeletePasswordPrompt())
    , m_qrView(defaultQrView())
    , m_pasteEditPrompt(defaultPasteEditPrompt())
    , m_previewView(defaultPreviewView())
    , m_compareView(defaultCompareView())
    , m_openUrl([](const QUrl& url) { return QDesktopServices::openUrl(url); })
    , m_snippetPrompt(defaultSnippetPrompt())
    , m_notify([](QWidget* parent, const QString& message) {
        QMessageBox::warning(parent, QStringLiteral("ClipItTo"), message);
    })
    , m_viewText(defaultTextViewer)
    , m_passwordPrompt(defaultPasswordPrompt())
    , m_namePrompt(defaultNamePrompt())
    , m_newPasswordPrompt(defaultNewPasswordPrompt())
{
    setWindowTitle(QStringLiteral("ClipItTo"));
    // macOS would hide a tool window whenever the app loses focus, "close when focus is lost" off too.
    setAttribute(Qt::WA_MacAlwaysShowToolWindow);
    resize(560, 480);

    m_reopen = new QTimer(this);
    m_reopen->setSingleShot(true);
    connect(m_reopen, &QTimer::timeout, this, [this] { showPopup(std::exchange(m_reopenToken, QString())); });
    m_moveEnd = new QTimer(this);
    m_moveEnd->setSingleShot(true);
    connect(m_moveEnd, &QTimer::timeout, this, &PopupWindow::endSystemMove);

    m_view->setHistoryModel(m_model);
    auto* delegate = new HistoryDelegate(m_view);
    // Thumbnails of picture files in a file list: made in the background when a row is painted, kept in memory only.
    m_fileThumbnails = new FileThumbnails(this);
    delegate->setThumbnails(m_fileThumbnails);
    m_view->setFileThumbnails(m_fileThumbnails);
    m_view->setPreviewSource([this](qint64 id, qreal ratio) { return hoverPicture(id, ratio); });
    connect(m_model, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this] { forgetHoverPicture(); });
    connect(m_model, &QAbstractItemModel::modelAboutToBeReset, this, [this] { forgetHoverPicture(); });
    connect(m_fileThumbnails, &FileThumbnails::ready, m_view->viewport(), qOverload<>(&QWidget::update));
    m_view->setItemDelegate(delegate);

    const QIcon gear = QIcon::fromTheme(QStringLiteral("preferences-system"),
                                        QIcon::fromTheme(QStringLiteral("emblem-system")));
    if (gear.isNull()) {
        m_settingsButton->setText(QStringLiteral("⚙")); // ⚙
    } else {
        m_settingsButton->setIcon(gear);
    }
    m_settingsButton->setAutoRaise(true);
    m_settingsButton->setFocusPolicy(Qt::NoFocus); // keyboard: Ctrl+,
    m_settingsButton->setToolTip(platformKeys(tr("Settings (Ctrl+,)")));
    connect(m_settingsButton, &QToolButton::clicked, this, &PopupWindow::settingsRequested);
    auto* settingsShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma), this);
    connect(settingsShortcut, &QShortcut::activated, this, &PopupWindow::settingsRequested);
    // Ctrl+T: show the selected text translated, without pasting it.
    auto* translateShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_T), this);
    connect(translateShortcut, &QShortcut::activated, this, &PopupWindow::previewTranslation);

    auto* newPasswordShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_N), this);
    connect(newPasswordShortcut, &QShortcut::activated, this, &PopupWindow::createPassword);

    // Clear: the button empties Recent (copies in no group are deleted, filed ones only leave
    // Recent); its menu also offers deleting everything. Both ask first.
    const QIcon clearIcon = QIcon::fromTheme(QStringLiteral("edit-clear-history"),
                                             QIcon::fromTheme(QStringLiteral("edit-clear-all"),
                                                              QIcon::fromTheme(QStringLiteral("edit-clear"))));
    if (clearIcon.isNull()) {
        m_clearButton->setText(tr("Clear"));
    } else {
        m_clearButton->setIcon(clearIcon);
    }
    m_clearButton->setAutoRaise(true);
    m_clearButton->setFocusPolicy(Qt::NoFocus);
    m_clearButton->setToolTip(tr("Clear Recent (starred, pinned and grouped copies stay in their groups)"));
    m_clearButton->setPopupMode(QToolButton::MenuButtonPopup);
    auto* clearMenu = new QMenu(m_clearButton);
    clearMenu->addAction(tr("Clear Recent (copies in groups stay in them)"), this, [this] { clearHistory(false); });
    clearMenu->addAction(tr("Clear everything, also in groups…"), this, [this] { clearHistory(true); });
    clearMenu->addSeparator();
    clearMenu->addAction(tr("Snapshots…"), this, [this] { openSnapshots(); });
    connect(clearMenu, &QMenu::aboutToShow, this, [this] { ++m_modalDepth; });
    connect(clearMenu, &QMenu::aboutToHide, this, [this] { --m_modalDepth; });
    m_clearButton->setMenu(clearMenu);
    connect(m_clearButton, &QToolButton::clicked, this, [this] { clearHistory(false); });

    m_footer->setToolTip(platformKeys(tr("Alt+↑/↓ moves a group, or a pinned copy, up or down. Esc closes.")));
    m_footer->setFont(scaledFont(m_footer->font(), 0.85));
    m_footer->setEnabled(false); // dim
    m_footer->setWordWrap(true); // a second line rather than a wider popup (fonts vary)
    // Paste once: after a copy was forgotten, Undo for kUndoMs (button, or Ctrl+Shift+Z; plain Ctrl+Z belongs to the
    // search box).
    m_undoButton->setObjectName(QStringLiteral("undoOnceButton"));
    m_undoButton->setText(tr("Undo"));
    m_undoButton->setAutoRaise(true);
    m_undoButton->setFocusPolicy(Qt::NoFocus);
    m_undoButton->setVisible(false);
    m_undoButton->setToolTip(platformKeys(tr("Put the copy back (Ctrl+Shift+Z)")));
    connect(m_undoButton, &QToolButton::clicked, this, [this] { undoPasteOnce(); });
    auto* undoShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), this);
    connect(undoShortcut, &QShortcut::activated, this, [this] { undoPasteOnce(); });
    m_undoTimer->setSingleShot(true);
    connect(m_undoTimer, &QTimer::timeout, this, &PopupWindow::endUndo);

    auto* frame = new QFrame(this);
    frame->setFrameShape(QFrame::StyledPanel);
    auto* handle = static_cast<QLabel*>(m_dragHandle);
    const int iconSize = handle->fontMetrics().height();
    handle->setText(QStringLiteral("ClipItTo"));
    handle->setFont(scaledFont(handle->font(), 0.9));
    auto* icon = new DragHandle(this);
    icon->setPixmap(appIcon(currentThemeIsDark()).pixmap(iconSize, iconSize));
    onThemeApplied([icon = QPointer<QLabel>(icon), iconSize] {
        if (icon) {
            icon->setPixmap(appIcon(currentThemeIsDark()).pixmap(iconSize, iconSize));
        }
    });
    auto* top = new QHBoxLayout;
    top->setSpacing(4);
    top->addWidget(icon);
    top->addWidget(m_dragHandle);
    top->addSpacing(4);
    top->addWidget(m_search, 1);
    top->addWidget(m_clearButton);
    top->addWidget(m_settingsButton);
    auto* inner = new QVBoxLayout(frame);
    inner->setContentsMargins(8, 8, 8, 6);
    inner->setSpacing(6);
    inner->addLayout(top);
    m_searchNote->setFont(scaledFont(m_searchNote->font(), 0.85));
    m_searchNote->setWordWrap(true);
    m_searchNote->setEnabled(false); // dim, like the footer
    m_searchNote->hide();
    inner->addWidget(m_searchNote);
    m_warning = new QLabel(this);
    m_warning->setObjectName(QStringLiteral("captureWarning"));
    m_warning->setTextFormat(Qt::PlainText);
    m_warning->setFont(scaledFont(m_warning->font(), 0.9));
    m_warning->setWordWrap(true);
    m_warning->setTextInteractionFlags(Qt::TextSelectableByMouse); // it can name a command to copy
    m_warning->hide();
    inner->addWidget(m_warning);
    inner->addWidget(m_view, 1);
    auto* footerRow = new QHBoxLayout;
    footerRow->setContentsMargins(0, 0, 0, 0);
    footerRow->addWidget(m_footer, 1);
    footerRow->addWidget(m_keepOneButton);
    footerRow->addWidget(m_undoButton);
    m_keepOneButton->setObjectName(QStringLiteral("keepOneButton"));
    m_keepOneButton->setText(tr("Keep this one, delete the others"));
    m_keepOneButton->setAutoRaise(true);
    m_keepOneButton->setFocusPolicy(Qt::NoFocus);
    m_keepOneButton->setVisible(false);
    connect(m_keepOneButton, &QToolButton::clicked, this, [this] {
        const Entry* current = entryFor(m_view->currentIndex());
        if (current && m_similar) {
            keepOnlyThis(current->id);
        }
    });
    m_similarTimer->setSingleShot(true);
    m_similarTimer->setInterval(0);
    connect(m_similarTimer, &QTimer::timeout, this, &PopupWindow::similarStep);
    inner->addLayout(footerRow);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(frame);

    m_search->installEventFilter(this);
    m_view->installEventFilter(this);

    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (m_similar) {
            endSimilar(false); // typing leaves the "similar copies" view; the query below fills the list
        }
        if (!m_search->isPasswordMode()) { // a password search shows only "p[] ****" there
            m_controller->setQuery(text);
        }
    });
    connect(m_search, &SearchBar::passwordQueryChanged, m_controller, &SearchController::setPasswordQuery);
    m_revealTimer = new QTimer(this);
    m_revealTimer->setSingleShot(true);
    m_revealTimer->setInterval(kRevealMs);
    connect(m_revealTimer, &QTimer::timeout, m_model, &HistoryModel::clearRevealed);
    connect(m_controller, &SearchController::updated, this, &PopupWindow::onResultsUpdated);

    connect(m_search, &SearchBar::focusListRequested, this, [this] {
        m_view->setFocus();
        m_view->selectFirstRow(); // the row right under the search box (Groups, if any)
    });
    // Up/Down in the search box move the cursor from where it is: when the popup opens it is
    // on the latest copy, so Down goes to the next copy and Up to the Groups row above it.
    connect(m_search, &SearchBar::stepRequested, this, [this](int step) {
        const QModelIndex current = m_view->currentIndex();
        QModelIndex target = current.isValid() ? m_view->nextSelectable(current, step > 0)
                                               : (step > 0 ? m_view->firstSelectable() : QModelIndex());
        if (!target.isValid()) {
            if (step < 0 || !current.isValid()) {
                return; // nothing above: stay in the search box
            }
            target = current; // already the last row
        }
        m_view->setFocus();
        m_view->selectIndex(target);
    });
    connect(m_search, &SearchBar::openGroupsRequested, this, &PopupWindow::openGroups);
    connect(m_search, &SearchBar::deleteCurrentRequested, this, [this] {
        if (m_controller->isPending()) {
            // The list still shows the previous search: bring it up to date, and let the user
            // see what is selected before a Delete removes anything.
            m_controller->refresh();
            return;
        }
        if (entryFor(m_view->currentIndex())) {
            remove(m_view->currentIndex(), /*focusList=*/false); // typing stays in the search box
        }
    });
    connect(m_search, &SearchBar::renameRequested, this, [this] {
        settleSearch();
        renameIndex(m_view->currentIndex());
    });
    connect(m_search, &SearchBar::editNoteRequested, this, [this] {
        settleSearch();
        if (const Entry* e = entryFor(m_view->currentIndex())) {
            editNote(e->id);
        }
    });
    // Ctrl+G, Ctrl+S and Ctrl+P work from the search box as they do in the list.
    connect(m_search, &SearchBar::editGroupRequested, this, [this] {
        settleSearch();
        const QModelIndex index = m_view->currentIndex();
        if (const Entry* e = entryFor(index)) {
            editGroup(e->id);
        } else if (m_model->kindAt(index) == Kind::Group) {
            renameGroup(m_model->pathAt(index));
        }
    });
    connect(m_search, &SearchBar::toggleFavoriteRequested, this, [this] {
        settleSearch();
        if (const Entry* e = entryFor(m_view->currentIndex())) {
            toggleFavorite(e->id);
        }
    });
    connect(m_search, &SearchBar::togglePinRequested, this, [this] {
        settleSearch();
        if (const Entry* e = entryFor(m_view->currentIndex())) {
            togglePin(e->id);
        }
    });
    connect(m_search, &SearchBar::activateRequested, this, [this] {
        settleSearch(); // Enter right after typing: use the up-to-date results
        if (m_controller->passwordSearchNeedsUnlock() && !m_model->firstEntry().isValid()) {
            // A locked password search found nothing: unlock, and it searches inside them.
            withPasswordsUnlocked([this] { m_controller->refresh(); });
            return;
        }
        // From the search box, Enter always copies: the selected copy, else the first one.
        const QModelIndex current = m_view->currentIndex();
        activate(entryFor(current) ? current : m_model->firstEntry(m_startFocus));
    });
    connect(m_view, &HistoryView::focusSearchRequested, this, [this] {
        m_search->setFocus();
        m_search->end(false);
    });
    m_view->setSpacePreviews([this] { return m_search->text().isEmpty(); });
    connect(m_view, &HistoryView::previewRequested, this, &PopupWindow::previewIndex);
    connect(m_view, &HistoryView::typedText, this, [this](QKeyEvent* event) {
        m_search->setFocus();
        QKeyEvent copy(event->type(), event->key(), event->modifiers(), event->text());
        QCoreApplication::sendEvent(m_search, &copy);
    });
    connect(m_view, &HistoryView::activateRequested, this, &PopupWindow::activate);
    connect(m_view, &HistoryView::pasteOnceRequested, this, &PopupWindow::activateOnce);
    connect(m_search, &SearchBar::pasteOnceRequested, this, [this] {
        settleSearch();
        const QModelIndex current = m_view->currentIndex();
        activateOnce(entryFor(current) ? current : m_model->firstEntry(m_startFocus));
    });
    connect(m_view, &HistoryView::pasteAsRequested, this, &PopupWindow::pasteAs);
    connect(m_search, &SearchBar::pasteAsRequested, this, [this] {
        settleSearch();
        const QModelIndex current = m_view->currentIndex();
        pasteAs(entryFor(current) ? current : m_model->firstEntry(m_startFocus));
    });
    connect(m_view, &QAbstractItemView::clicked, this, [this](const QModelIndex& index) {
        if (m_model->isExpandable(index)) {
            m_view->toggleExpanded(index);
        } else if (m_singleClick) {
            activate(index);
        }
    });
    connect(m_view, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& index) {
        if (!m_singleClick && entryFor(index)) {
            activate(index);
        }
    });
    connect(m_view, &QTreeView::expanded, this,
            [this](const QModelIndex& index) { m_expanded.insert(expandKey(*m_model, index)); });
    connect(m_view, &QTreeView::collapsed, this,
            [this](const QModelIndex& index) { m_expanded.remove(expandKey(*m_model, index)); });
    connect(m_view, &HistoryView::toggleFavoriteRequested, this, [this](const QModelIndex& index) {
        if (const Entry* e = entryFor(index)) {
            toggleFavorite(e->id);
        }
    });
    connect(m_view, &HistoryView::togglePinRequested, this, [this](const QModelIndex& index) {
        if (const Entry* e = entryFor(index)) {
            togglePin(e->id);
        }
    });
    connect(m_view, &HistoryView::moveRequested, this, &PopupWindow::moveItem);
    connect(m_view, &HistoryView::editGroupRequested, this, [this](const QModelIndex& index) {
        if (const Entry* e = entryFor(index)) {
            editGroup(e->id);
        } else if (m_model->kindAt(index) == Kind::Group) {
            renameGroup(m_model->pathAt(index));
        }
    });
    connect(m_view, &HistoryView::editNoteRequested, this, [this](const QModelIndex& index) {
        if (const Entry* e = entryFor(index)) {
            editNote(e->id);
        }
    });
    connect(m_view, &HistoryView::renameRequested, this, &PopupWindow::renameIndex);
    connect(m_view, &HistoryView::deleteRequested, this, [this](const QModelIndex& index) {
        if (entryFor(index)) {
            remove(index);
        } else if (m_model->kindAt(index) == Kind::Group) {
            deleteGroup(m_model->pathAt(index));
        }
    });
    connect(m_view, &HistoryView::contextMenuRequested, this, &PopupWindow::showContextMenu);

    applyConfig(config);
}

PopupWindow::~PopupWindow() = default;

void PopupWindow::applyConfig(const Config& config)
{
    m_keyboardLayouts = texttransform::enabledLayouts(config.keyboardLayouts, QLocale::system().bcp47Name());
    m_pasteAsText = config.pasteAsText;
    m_pasteAsPicture = config.pasteAsPicture;
    m_pasteAsOthers = config.pasteAsOthers;
    m_controller->applyConfig(config);
    m_hideOnFocusLoss = config.hideOnFocusLoss;
    m_singleClick = config.clickToCopy == ClickMode::Single;
    m_position = config.popupPosition;
    m_startFocus = config.startFocus;
    m_quickPaste = config.quickPaste;
    m_quickPasteKey = config.quickPasteKey;
    m_quickPasteCount = config.quickPasteCount;
    m_controller->setCloseMatchesNewestOnly(config.closeMatchesNewestOnly);
    m_quickPasteFrom = config.quickPasteFrom;
    updateFooterHint();
    m_search->setPasswordKeyword(config.passwordSearchKeyword);
    if (isVisible()) {
        refresh(); // preview lines or counts may have changed
    }
}

namespace {

QString quickPasteModifier(QuickPasteKey key)
{
    switch (key) {
    case QuickPasteKey::Ctrl:
        break;
    case QuickPasteKey::Alt:
        return QStringLiteral("Alt+");
    case QuickPasteKey::CtrlAlt:
        return QStringLiteral("Ctrl+Alt+");
    }
    return QStringLiteral("Ctrl+");
}

// The digit (1..9) of a key press; 0 for any other key. The digit row is told by the key itself where the layout puts
// something else on it (French AZERTY types digits with Shift).
int digitOf(const QKeyEvent& event)
{
    if (event.key() >= Qt::Key_1 && event.key() <= Qt::Key_9) {
        return event.key() - Qt::Key_0;
    }
#if defined(Q_OS_WIN)
    const quint32 vk = event.nativeVirtualKey();
    return vk >= '1' && vk <= '9' ? int(vk - '0') : 0;
#elif defined(Q_OS_MACOS)
    switch (event.nativeVirtualKey()) { // kVK_ANSI_1 … kVK_ANSI_9
    case 18: return 1;
    case 19: return 2;
    case 20: return 3;
    case 21: return 4;
    case 23: return 5;
    case 22: return 6;
    case 26: return 7;
    case 28: return 8;
    case 25: return 9;
    default: return 0;
    }
#else
    const quint32 code = event.nativeScanCode(); // X11 key codes, on Wayland too
    return code >= 10 && code <= 18 ? int(code - 9) : 0;
#endif
}

} // namespace

void PopupWindow::updateFooterHint()
{
    const bool shown = m_footer->text() == m_footerHint;
    m_footerHint = tr("Enter copy · → open · Ctrl+S ★ · Ctrl+P pin · Ctrl+G group · Ctrl+E edit · Alt+↑↓ move · Del remove");
    if (m_quickPaste) {
        const QString digits = m_quickPasteCount > 1 ? QStringLiteral("1…%1").arg(m_quickPasteCount) : QStringLiteral("1");
        m_footerHint += tr(" · %1 paste").arg(quickPasteModifier(m_quickPasteKey) + digits);
    }
    m_footerHint = platformKeys(m_footerHint);
    if (shown) {
        m_footer->setText(m_footerHint);
    }
}

bool PopupWindow::quickPasteKey(const QKeyEvent& event)
{
    if (!m_quickPaste || isBusy()) {
        return false;
    }
    Qt::KeyboardModifiers wanted = Qt::ControlModifier;
    if (m_quickPasteKey == QuickPasteKey::Alt) {
        wanted = Qt::AltModifier;
    } else if (m_quickPasteKey == QuickPasteKey::CtrlAlt) {
        wanted = Qt::ControlModifier | Qt::AltModifier;
    }
    if ((event.modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) != wanted) {
        return false;
    }
    if ((event.modifiers() & Qt::KeypadModifier) && (wanted & Qt::AltModifier)) {
        return false; // Alt with the number pad types a character by its code on Windows
    }
    const int digit = digitOf(event);
    if (digit == 0 || digit > m_quickPasteCount) {
        return false;
    }
    if (event.isAutoRepeat()) {
        return true;
    }
    settleSearch(); // right after typing: the numbers of the up-to-date results
    const QModelIndex index = m_model->quickEntry(digit);
    if (index.isValid()) {
        activateWith(index, Activation::Quick);
    }
    return true;
}

void PopupWindow::showPopup(const QString& activationToken)
{
    if (!isVisible()) {
        emit aboutToShow();
        m_restore.reset();
        m_expanded.clear(); // the group tree starts collapsed
        m_controller->resetScroll();
        m_openQuickGroups = true;
        if (isBusy()) {
            // keep the busy message; no queries
        } else if (m_search->text().isEmpty()) {
            m_controller->refresh();
        } else {
            m_search->clear(); // refreshes through textChanged
        }
        placeOnScreen();
        showUndoNotice(); // a Paste once removal within the last 10 seconds can still be undone
    }
    if (!activationToken.isEmpty() && QGuiApplication::platformName() == QLatin1String("wayland")) {
        // Lets Qt's Wayland plugin activate us with the compositor-issued xdg-activation token.
        qputenv("XDG_ACTIVATION_TOKEN", activationToken.toUtf8());
    }
    showOverFullScreen(this); // macOS: in the user's Space, also over a full-screen app
    show();
    // The view had no size while hidden, so scrolling then did not stick; once laid out it
    // had scrolled to the selected Recent copy and hid the Groups row above it.
    m_view->keepTopVisible();
    QTimer::singleShot(0, m_view, [view = m_view] { view->keepTopVisible(); });
    raise();
    activateWindow();
    bringAppToFront(); // macOS: a menu-bar app must activate itself to take keyboard focus
    makeKeyWindow(this);
    m_search->setFocus();
}

void PopupWindow::hidePopup()
{
    m_reopen->stop(); // hidden meanwhile (--hide, panic): it stays hidden
    hide();
}

void PopupWindow::togglePopup(const QString& activationToken)
{
    // Open but left for another window (it stays open under Settings or a dialog): it may be hidden behind that window, and
    // closing it there looked as if the shortcut did nothing. A focus lost just now is the click on the tray icon itself.
    const bool leftBehind = isVisible() && !isActiveWindow() && m_unfocused.isValid()
        && m_unfocused.hasExpired(kLeftBehindMs);
    if (!isVisible()) {
        showPopup(activationToken);
    } else if (!leftBehind) {
        hidePopup();
    } else if (QWidget* dialog = QApplication::activeModalWidget()) {
        // The popup waits for this window (Settings, a question).
        const bool brought = m_bringForward && m_bringForward(/*dialog=*/true);
        if (!activationToken.isEmpty() && QGuiApplication::platformName() == QLatin1String("wayland")) {
            qputenv("XDG_ACTIVATION_TOKEN", activationToken.toUtf8());
        }
        dialog->raise();
        dialog->activateWindow();
        if (!brought && activationToken.isEmpty()) {
            emit dialogLeftBehind();
        }
    } else if (m_bringForward && m_bringForward(/*dialog=*/false)) {
        m_search->setFocus();
    } else {
        // Opened anew: on Wayland a window cannot raise itself. The old one must be gone first, or the desktop takes the
        // new one for it and leaves it behind.
        hidePopup();
        m_reopenToken = activationToken;
        m_reopen->start(kReopenMs);
    }
}

void PopupWindow::setBusy(const QString& message)
{
    m_busyMessage = message;
    applyBusy();
}

void PopupWindow::setWorking(const QString& message)
{
    m_workingMessage = message;
    applyBusy();
}

bool PopupWindow::endWorking(quint64 closings)
{
    setWorking(QString());
    return closings == m_closings;
}

void PopupWindow::applyBusy()
{
    endSimilar(false);
    m_controller->setSuspended(isBusy()); // also drops a search still waiting for its delay
    m_search->setEnabled(!isBusy());
    m_view->setEnabled(!isBusy());
    if (isBusy()) {
        m_model->setContent({});
        m_view->setEmptyText(m_busyMessage.isEmpty() ? m_workingMessage : m_busyMessage);
    } else {
        m_controller->refresh();
        if (isVisible()) {
            m_search->setFocus();
        }
    }
}

void PopupWindow::showMessage(const QString& message)
{
    ModalGuard guard(m_modalDepth);
    m_notify(this, message);
}

void PopupWindow::historyChanged()
{
    QPixmapCache::clear(); // auto-forget or a sync may have removed pictures: their thumbnails go with them
    forgetHoverPicture();
    if (isBusy()) {
        return;
    }
    if (isVisible() && m_search->text().trimmed().isEmpty()) {
        refresh();
    }
}

// A key pressed right after typing acts on the up-to-date results, not on the list of the search before.
void PopupWindow::settleSearch()
{
    if (m_controller->isPending()) {
        m_controller->refresh();
    }
}

void PopupWindow::refresh()
{
    if (isBusy()) {
        return;
    }
    refreshSelecting(selectionOf(m_view->currentIndex()), /*focusList=*/false);
}

void PopupWindow::panicReset(bool hide, bool keepBusy)
{
    ++m_resetEpoch;
    // Boxes open over the popup (a confirmation, a translation window, the name box, Settings) are closed first, so
    // nothing of the old history stays on screen.
    const QList<QDialog*> dialogs = findChildren<QDialog*>();
    for (QDialog* dialog : dialogs) {
        if (dialog->isVisible()) {
            dialog->reject();
        }
    }
    endUndo();
    endSimilar(false);
    m_revealTimer->stop();
    m_model->clearRevealed();
    if (m_search->isPasswordMode()) {
        m_search->leavePasswordMode();
    }
    m_search->clear();
    QPixmapCache::clear(); // no thumbnails of wiped pictures stay in memory
    if (hide) {
        hidePopup();
    }
    m_workingMessage.clear(); // a "Translating…" that will never be answered
    if (keepBusy && isBusy()) {
        m_model->setContent({}); // the old rows leave memory now; the list is read when the conversion is over
        return; // the file belongs to the conversion; the list is read when it is over
    }
    m_busyMessage.clear();
    m_controller->setSuspended(false);
    m_search->setEnabled(true);
    m_view->setEnabled(true);
    refreshSelecting(std::nullopt, /*focusList=*/false);
}

int PopupWindow::execDialog(QDialog& dialog)
{
    int result = 0;
    {
        ModalGuard guard(m_modalDepth);
        result = dialog.exec();
    }
    activateWindow();
    m_search->setFocus();
    return result;
}

void PopupWindow::placeOnScreen()
{
    // Place it at its final size: the layout may still enlarge it to its minimum.
    if (layout()) {
        layout()->activate();
    }
    // Wayland clients cannot position top-level windows; the compositor places us.
    if (QGuiApplication::platformName() == QLatin1String("wayland")) {
        return;
    }
    const QPoint cursor = QCursor::pos();
    QScreen* screen = QGuiApplication::screenAt(cursor);
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        return;
    }
    // Center and the corners use the screen the pointer is on. A corner keeps 5% of the
    // screen's width (and height) away from the sides it is near, not glued to the edge.
    const QRect area = screen->availableGeometry();
    const int marginX = area.width() * 5 / 100;
    const int marginY = area.height() * 5 / 100;
    switch (m_position) {
    case PopupPosition::Last:
        if (m_lastPosition) {
            // As long as that place is still on a screen; else near the pointer.
            const QRect wanted(*m_lastPosition, size());
            if (QScreen* there = QGuiApplication::screenAt(wanted.center())) {
                move(keepOnScreen(wanted.topLeft(), size(), there->availableGeometry()));
                return;
            }
        }
        break;
    case PopupPosition::Center:
        // Centered horizontally, in the upper third: where the eye looks first.
        move(keepOnScreen(QPoint(area.left() + (area.width() - width()) / 2, area.top() + (area.height() - height()) / 3),
                          size(), area));
        return;
    case PopupPosition::TopLeft:
        move(keepOnScreen(area.topLeft() + QPoint(marginX, marginY), size(), area));
        return;
    case PopupPosition::TopRight:
        move(keepOnScreen(QPoint(area.right() + 1 - marginX - width(), area.top() + marginY), size(), area));
        return;
    case PopupPosition::BottomLeft:
        move(keepOnScreen(QPoint(area.left() + marginX, area.bottom() + 1 - marginY - height()), size(), area));
        return;
    case PopupPosition::BottomRight:
        move(keepOnScreen(QPoint(area.right() + 1 - marginX - width(), area.bottom() + 1 - marginY - height()),
                          size(), area));
        return;
    case PopupPosition::Cursor:
        break;
    }
    move(keepOnScreen(cursor - QPoint(width() / 2, 24), size(), area));
}

const Entry* PopupWindow::entryFor(const QModelIndex& index) const
{
    return m_model->entryAt(index);
}

PopupWindow::Selection PopupWindow::selectionOf(const QModelIndex& index) const
{
    Selection s;
    s.kind = m_model->kindAt(index);
    s.path = m_model->pathAt(index);
    if (const Entry* e = entryFor(index)) {
        s.id = e->id;
    }
    return s;
}

void PopupWindow::activate(const QModelIndex& index)
{
    activateWith(index, Activation::Normal);
}

void PopupWindow::activateOnce(const QModelIndex& index)
{
    activateWith(index, Activation::Once);
}

// Once: Ctrl+Shift+Enter, which pastes and forgets a copy whether it is marked or not. (Enter or quick paste on a marked
// copy is their own signal: the owner sees the mark on the entry.)
void PopupWindow::activateWith(const QModelIndex& index, Activation how)
{
    const QModelIndex target = index.isValid() ? index : m_model->firstEntry();
    if (m_model->isExpandable(target)) {
        if (how == Activation::Normal) {
            m_view->toggleExpanded(target);
        }
        return;
    }
    const Entry* e = entryFor(target);
    if (!e) {
        return; // a header or an empty group
    }
    Entry chosen = *e; // receivers may refresh the model
    if (chosen.snippet && !fillSnippet(chosen)) {
        return;
    }
    const auto paste = [this, chosen, how] {
        switch (how) {
        case Activation::Normal:
            emit entryActivated(chosen);
            break;
        case Activation::Once:
            emit onceActivated(chosen);
            break;
        case Activation::Quick:
            emit quickActivated(chosen);
            break;
        }
        hidePopup();
    };
    if (chosen.secret) {
        withPasswordsUnlocked(paste);
        return;
    }
    paste();
}

// The filled text replaces the entry's own in this copy of it only: it is pasted, and never stored or logged.
bool PopupWindow::fillSnippet(Entry& entry)
{
    if (entry.secret || entry.image) {
        return true;
    }
    const snippet::Needs needs = snippet::needs(entry.content);
    snippet::Values values;
    if (needs.clipboard) {
        const ClipboardText clipboard = m_clipboardText ? m_clipboardText() : ClipboardText();
        switch (clipboard.state) {
        case ClipboardText::State::Ok:
            values.clipboard = clipboard.text;
            break;
        case ClipboardText::State::Marked:
            showMessage(tr("The clipboard holds a password: it is not put into a snippet. Nothing was pasted."));
            return false;
        case ClipboardText::State::Empty:
            showMessage(tr("This snippet uses {clipboard}, and there is no text on the clipboard. Nothing was pasted."));
            return false;
        case ClipboardText::State::Busy:
            showMessage(tr("Another program is using the clipboard. Try again in a moment."));
            return false;
        }
    }
    if (!needs.questions.isEmpty()) {
        std::optional<QStringList> answers;
        {
            ModalGuard guard(m_modalDepth);
            answers = m_snippetPrompt(this, needs.questions);
        }
        if (!answers) {
            return false;
        }
        for (qsizetype i = 0; i < needs.questions.size(); ++i) {
            values.answers.insert(needs.questions.at(i), answers->value(i));
        }
    }
    values.now = QDateTime::currentDateTime();
    const std::optional<QString> filled = snippet::fill(entry.content, values);
    if (!filled) {
        showMessage(tr("This snippet gets too long when it is filled in. Nothing was pasted."));
        return false;
    }
    if (filled->isEmpty()) {
        flash(tr("Nothing was filled in, so nothing was pasted."));
        return false;
    }
    entry.content = *filled;
    return true;
}

void PopupWindow::toggleSnippet(qint64 id)
{
    try {
        const auto e = m_repo.get(id);
        if (!e || e->secret || e->image) {
            return;
        }
        if (!e->snippet && !e->isSaved()) {
            m_repo.setGroup(id, snippetsGroup());
        }
        m_repo.setSnippet(id, !e->snippet);
        if (!e->snippet && !snippet::hasPlaceholders(e->content)) {
            flash(platformKeys(tr("Marked. Now write {date}, {time}, {clipboard} or {ask:Name} in its text (Ctrl+E).")));
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "snippet mark failed:" << err.what();
    }
    refreshSelecting(Selection{Kind::Entry, id, {}});
}

void PopupWindow::togglePasteOnce(qint64 id)
{
    try {
        if (const auto e = m_repo.get(id)) {
            m_repo.setPasteOnce(id, !e->pasteOnce);
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "paste once mark failed:" << err.what();
    }
    refreshSelecting(Selection{Kind::Entry, id, {}});
}

void PopupWindow::consumePasteOnce(qint64 id)
{
    std::optional<Entry> e;
    try {
        e = m_repo.get(id);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "paste once: reading the copy failed:" << err.what();
        return;
    }
    if (!e) {
        return;
    }
    if (e->pinned() || e->favorite) {
        // Never deleted: the mark is only taken off, and the popup says so quietly.
        try {
            m_repo.setPasteOnce(id, false);
        } catch (const db::DbError& err) {
            qCWarning(lcPopup) << "paste once: removing the mark failed:" << err.what();
        }
        flash(e->pinned() ? tr("Pasted. Pinned copies are not deleted: the Paste once mark was removed.")
                          : tr("Pasted. Starred copies are not deleted: the Paste once mark was removed."));
        refreshSelecting(std::nullopt, /*focusList=*/false);
        return;
    }
    if (e->secret) {
        // Pasted first; then the question, every time. The window that got the paste keeps the keyboard a moment.
        QTimer::singleShot(m_onceAskDelayMs, this, [this, id, self = QPointer<PopupWindow>(this)] {
            if (!self) {
                return;
            }
            std::optional<Entry> now;
            try {
                now = m_repo.get(id);
            } catch (const db::DbError&) {
                return;
            }
            if (!now || !now->secret) {
                return;
            }
            if (m_askingDelete) {
                return; // one question at a time
            }
            m_askingDelete = true;
            bool yes = false;
            {
                ModalGuard guard(m_modalDepth);
                yes = m_deletePassword(this, now->note.isEmpty()
                                                 ? tr("Delete this password copy?")
                                                 : tr("Delete this password copy?\n%1").arg(now->note));
            }
            m_askingDelete = false;
            if (yes) {
                forgetPasteOnce(id);
            } else {
                try {
                    m_repo.setPasteOnce(id, false); // kept: it is not one-time any more
                } catch (const db::DbError&) {
                }
                refreshSelecting(std::nullopt, /*focusList=*/false);
            }
        });
        return;
    }
    forgetPasteOnce(id);
}

void PopupWindow::forgetPasteOnce(qint64 id)
{
    try {
        std::optional<db::Repository::Removed> removed = m_repo.snapshot(id);
        if (!removed) {
            return;
        }
        if (removed->entry.image) {
            QPixmapCache::remove(HistoryModel::thumbnailKey(removed->entry.contentHash));
        }
        if (!m_repo.forgetNow(id)) {
            return;
        }
        if (m_undo && !m_undoNotice.isEmpty()) {
            // The Undo on offer is for a replaced password, which exists nowhere else: it stays, and brings this copy back
            // too. Its time is not extended: a pasted code should not stay in memory longer than it has to.
            m_undoMore.push_back(std::move(*removed));
            m_undoNotice = tr("Pasted and forgotten. Undo brings back this copy and the replaced password: Ctrl+Shift+Z");
        } else {
            endUndo();
            m_undo = std::move(removed);
            m_undoTimer->start(m_undoMs);
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "paste once: forgetting the copy failed:" << err.what();
        return;
    }
    qCDebug(lcPopup) << "paste once: a copy was forgotten";
    showUndoNotice();
    refreshSelecting(std::nullopt, /*focusList=*/false);
}

void PopupWindow::setUndoMs(int ms)
{
    m_undoMs = ms;
}

void PopupWindow::showUndoNotice()
{
    m_undoButton->setVisible(m_undo.has_value());
    if (m_undo) {
        m_footer->setText(m_undoNotice.isEmpty() ? platformKeys(tr("Pasted and forgotten. Undo: Ctrl+Shift+Z"))
                                                 : platformKeys(m_undoNotice));
    }
}

// Gone for good, or back in the history: its bytes are overwritten before they are freed.
static void wipe(db::Repository::Removed& gone)
{
    gone.entry.content.fill(QLatin1Char('\0'));
    gone.png.fill('\0');
    gone.thumbnail.fill('\0');
    gone.html.fill(QLatin1Char('\0'));
}

void PopupWindow::endUndo()
{
    m_undoTimer->stop();
    std::for_each(m_undoMore.begin(), m_undoMore.end(), wipe);
    m_undoMore.clear();
    m_undoNotice.clear();
    if (m_undo) {
        wipe(*m_undo);
    }
    m_undo.reset();
    m_undoButton->setVisible(false);
    m_footer->setText(m_footerHint);
}

bool PopupWindow::undoPasteOnce()
{
    if (!m_undo) {
        return false;
    }
    m_undoTimer->stop(); // what is waiting here exists nowhere else: it is let go only once it is back in the history
    endSimilar(false); // the list is read again below
    const auto putBack = [this](const db::Repository::Removed& removed) { // the id it has now; 0: failed, nothing written
        qint64 id = 0;
        try {
            m_repo.inOneWrite([&] { id = m_repo.restore(removed); }); // without the once mark
        } catch (const db::DbError& err) {
            qCWarning(lcPopup) << "undo: restoring one copy failed:" << err.what();
            return qint64(0);
        }
        return id;
    };
    const qint64 id = putBack(*m_undo);
    std::erase_if(m_undoMore, [&](db::Repository::Removed& other) { // each on its own: one failure does not hold up the rest
        if (putBack(other) == 0) {
            return false;
        }
        wipe(other);
        return true;
    });
    if (id == 0 || !m_undoMore.empty()) {
        if (id != 0) {
            wipe(*m_undo);
            m_undo = std::move(m_undoMore.back());
            m_undoMore.pop_back();
        }
        refreshSelecting(std::nullopt, /*focusList=*/false);
        showMessage(tr("Not everything could be put back: the history could not be written. Undo stays on offer for a while: "
                       "try again in a moment."));
        if (m_undo) { // not if a panic came meanwhile
            m_undoTimer->start(kReplaceUndoMs);
            showUndoNotice();
        }
        return false;
    }
    endUndo();
    flash(tr("Put back."));
    refreshSelecting(Selection{Kind::Entry, id, {}}, /*focusList=*/false);
    return true;
}

void PopupWindow::setPasswords(PasswordKeeper* keeper)
{
    m_passwords = keeper;
    m_controller->setPasswords(keeper);
    if (keeper) {
        connect(keeper, &PasswordKeeper::lockChanged, this, [this](bool unlocked) {
            if (!unlocked) {
                m_model->clearRevealed();
            }
            if (m_controller->isPasswordSearch()) {
                m_controller->refresh(); // unlocked: search inside them now
            }
        });
    }
}

void PopupWindow::withPasswordsUnlocked(std::function<void()> then)
{
    if (!m_passwords || !m_passwords->isSetUp()) {
        showMessage(tr("Set a master password in Settings › Passwords first."));
        return;
    }
    if (m_passwords->isUnlocked()) {
        then();
        return;
    }
    if (m_unlocking) {
        return;
    }
    auto askPassword = [this, then] {
        std::optional<QString> password;
        {
            ModalGuard guard(m_modalDepth);
            password = m_passwordPrompt(this, tr("Master password:"));
        }
        if (!password) {
            return;
        }
        QByteArray bytes = PasswordVault::passwordBytes(*password);
        m_unlocking = true;
        ++m_modalDepth; // the popup stays while the key is derived
        m_passwords->unlock(std::move(bytes), [this, self = QPointer<PopupWindow>(this), then](bool ok) {
            if (!self) {
                return; // closed down meanwhile
            }
            m_unlocking = false;
            --m_modalDepth;
            if (ok) {
                then();
            } else {
                showMessage(tr("Wrong master password."));
            }
        });
    };
    if (m_helloUnlock && m_passwords->helloEnabled()) {
        m_unlocking = true;
        ++m_modalDepth; // the Windows Hello prompt takes the focus
        m_helloUnlock([this, self = QPointer<PopupWindow>(this), then, askPassword](bool unlocked) {
            if (!self) {
                return;
            }
            m_unlocking = false;
            --m_modalDepth;
            if (unlocked) {
                then();
            } else {
                askPassword(); // cancelled or unavailable: the master password still works
            }
        });
        return;
    }
    askPassword();
}

void PopupWindow::revealPassword(qint64 id)
{
    withPasswordsUnlocked([this, id] {
        std::optional<QByteArray> plain = m_passwords ? m_passwords->reveal(id) : std::nullopt;
        if (!plain) {
            return;
        }
        QString text = QString::fromUtf8(*plain);
        PasswordVault::wipe(*plain);
        m_model->setRevealed(id, text);
        PasswordVault::wipe(text);
        m_revealTimer->start();
    });
}

void PopupWindow::askPasswordNote(qint64 id, const QString& suggestion)
{
    if (m_namingPassword || isBusy()) {
        // another box is open (the copy keeps its default note), or the history is busy
        qCDebug(lcPopup) << "name box skipped:" << (m_namingPassword ? "another name box is open" : "history is busy");
        return;
    }
    m_namingPassword = true;
    // From the event loop, not from inside the capture signal that announced the copy.
    QTimer::singleShot(0, this, [this, id, suggestion] {
        const bool wasVisible = isVisible();
        showPopup();
        refreshSelecting(Selection{Kind::Entry, id, {}});
        qCDebug(lcPopup) << "name box shown, popup was" << (wasVisible ? "visible" : "hidden") << "active:" << isActiveWindow();
        std::optional<QString> name;
        {
            ModalGuard guard(m_modalDepth);
            name = m_namePrompt(this, suggestion);
        }
        const char* outcome = name && !name->trimmed().isEmpty() ? "named"
            : lastNamePromptTimedOut()                          ? "timed out"
            : name                                              ? "left empty"
                                                                : "cancelled";
        qCDebug(lcPopup) << "name box ended:" << outcome;
        emit passwordNameEnded(QString::fromLatin1(outcome));
        // OK, Enter or Cancel with nothing typed: the suggestion (the app it came from) is the
        // note. A typed name replaces it.
        const QString chosen = name && !name->trimmed().isEmpty() ? *name : suggestion;
        if (!chosen.trimmed().isEmpty()) {
            try {
                m_repo.setNote(id, chosen);
            } catch (const db::DbError& err) {
                qCWarning(lcPopup) << "naming a password copy failed:" << err.what();
            }
        }
        if (name && !name->trimmed().isEmpty()) { // a name the user typed; many passwords share a suggested one
            offerToReplacePassword(id, name->trimmed());
        }
        m_namingPassword = false; // only now: no second box over the question
        refreshSelecting(Selection{Kind::Entry, id, {}});
        if (!wasVisible) {
            hidePopup();
        } else {
            // While the box was open a focus loss did not close the popup; if the focus never comes back (the user
            // stayed in another, maybe full-screen, app) no later event will. The focus returns from the closed box
            // a moment later, so look again then.
            QTimer::singleShot(kFocusBackMs, this, [this] {
                if (isVisible() && !isActiveWindow() && m_hideOnFocusLoss && m_modalDepth == 0 && !m_namingPassword) {
                    hidePopup();
                }
            });
        }
    });
}

void PopupWindow::createPassword()
{
    if (m_namingPassword || isBusy()) {
        return;
    }
    if (!isVisible()) {
        showPopup(); // from the tray menu
    }
    if (!m_passwords || !m_passwords->isSetUp()) {
        showMessage(tr("Set a master password in Settings › Passwords first."));
        return;
    }
    m_namingPassword = true; // a password copied meanwhile must not put its name box over this one
    const quint64 epoch = m_resetEpoch; // the panic key closes the boxes below: nothing may follow them then
    qint64 id = 0;
    QString name;
    bool paste = false;
    {
        ModalGuard guard(m_modalDepth);
        m_newPasswordPrompt(this, m_newPasswordOptions, [&](const NewPassword& made) {
            if (isBusy()) {
                return tr("The history is busy. Try again in a moment.");
            }
            id = m_passwords->keepNew(made.text.toUtf8(), made.name).value_or(0);
            name = made.name;
            paste = made.paste;
            return id == 0 ? tr("The password could not be kept. Do not use it yet; try again.") : QString();
        });
    }
    if (id != 0 && epoch == m_resetEpoch) {
        m_search->clear(); // or the list may not show it
        refreshSelecting(Selection{Kind::Entry, id, {}});
        offerToReplacePassword(id, name);
        refreshSelecting(Selection{Kind::Entry, id, {}});
    }
    m_namingPassword = false;
    if (id != 0 && paste && epoch == m_resetEpoch) {
        withPasswordsUnlocked([this, id, epoch] { // by its id: the list may not show it (Passwords kept out of Recent)
            if (epoch != m_resetEpoch || isBusy()) {
                return;
            }
            std::optional<Entry> made;
            try {
                made = m_repo.get(id);
            } catch (const db::DbError& err) {
                qCWarning(lcPopup) << "reading the password that was made failed:" << err.what();
            }
            if (made) {
                emit entryActivated(*made);
                hidePopup();
            }
        });
    }
}

void PopupWindow::offerToReplacePassword(qint64 id, const QString& name)
{
    try {
        const std::vector<qint64> same = m_repo.passwordsNamed(name, id);
        if (same.size() != 1) {
            return; // none, or the user already keeps several under this name
        }
        const std::optional<Entry> old = m_repo.get(same.front());
        const QString where = old && !old->group.isEmpty() ? tr(" (in %1)").arg(old->group) : QString();
        bool replace = false;
        {
            ModalGuard guard(m_modalDepth);
            replace = m_replacePassword(this, tr("You already have a password named \"%1\"").arg(name) + where
                                                  + tr(". Replace it with the new one, or keep both?"));
        }
        const std::optional<Entry> fresh = replace ? m_repo.get(id) : std::nullopt;
        // Read again: either may have gone (or become plain text) while the question was open.
        std::optional<db::Repository::Removed> previous = replace ? m_repo.snapshot(same.front()) : std::nullopt;
        if (!fresh || !fresh->secret || !previous || !previous->entry.secret) {
            return;
        }
        endUndo();
        m_repo.takePlaceOf(id, same.front()); // first: if the next step fails, both are still there
        if (m_repo.forgetNow(same.front())) {
            m_undo = std::move(previous);
            m_undoNotice = tr("Old password replaced. Undo: Ctrl+Shift+Z");
            m_undoTimer->start(kReplaceUndoMs);
            showUndoNotice();
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "replacing a password copy failed:" << err.what();
    }
}

void PopupWindow::markAsPassword(qint64 id)
{
    if (!m_passwords || !m_passwords->isSetUp()) {
        showMessage(tr("Set a master password in Settings › Passwords first."));
        return;
    }
    const std::optional<qint64> holder = m_passwords->markAsPassword(id);
    refreshSelecting(Selection{Kind::Entry, holder.value_or(id), {}});
    if (holder && *holder == id) { // not when the same password was already kept
        emit passwordMarked(id);
    } else {
        qCDebug(lcPopup) << "name box not asked:"
                        << (holder ? "the same password was already kept" : "marking as password returned nothing");
    }
}

void PopupWindow::unmarkPassword(qint64 id)
{
    withPasswordsUnlocked([this, id] {
        const std::optional<qint64> holder = m_passwords->unmark(id);
        refreshSelecting(Selection{Kind::Entry, holder.value_or(id), {}});
    });
}

void PopupWindow::openGroups()
{
    const QModelIndex root = m_model->groupsRoot();
    if (!root.isValid()) {
        return;
    }
    m_view->setFocus();
    m_view->selectIndex(root);
    m_view->expand(root);
}

void PopupWindow::toggleFavorite(qint64 id)
{
    Selection follow = selectionOf(m_view->currentIndex());
    QString problem;
    try {
        if (const auto e = m_repo.get(id)) {
            problem = refusal(m_repo.setFavorite(id, !e->favorite), m_repo.limits(), e->group);
            if (problem.isEmpty() && e->group.isEmpty() && follow.path == HistoryModel::favoritesPath()) {
                follow.path.clear(); // unstarred: it left Favorites, follow it to its list row
            }
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "toggle favorite failed:" << err.what();
    }
    if (!problem.isEmpty()) {
        showMessage(problem);
    }
    refreshSelecting(follow);
}

void PopupWindow::togglePin(qint64 id)
{
    QString problem;
    try {
        if (const auto e = m_repo.get(id)) {
            problem = refusal(m_repo.setPinned(id, !e->pinned()), m_repo.limits(), QString());
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "toggle pin failed:" << err.what();
    }
    if (!problem.isEmpty()) {
        showMessage(problem);
    }
    refreshSelecting(selectionOf(m_view->currentIndex()));
}

// Is `path` the Passwords group, or one of its sub-groups?
static bool isPasswordsGroup(const QString& path)
{
    const QString normal = groups::normalize(path);
    const QString passwords = PasswordKeeper::passwordsGroup();
    return normal.compare(passwords, Qt::CaseInsensitive) == 0
        || normal.startsWith(passwords + QLatin1Char('/'), Qt::CaseInsensitive);
}

void PopupWindow::assignGroup(qint64 id, const QString& group, Selection follow)
{
    // A text copy put in the Passwords group becomes a password copy at the same time (what "Mark as password" does):
    // no need to do both. "Mark as password" stays for copies that should not move.
    bool alsoMark = false;
    qint64 markedNow = 0; // became a new password copy in this step
    if (isPasswordsGroup(group)) {
        try {
            const auto entry = m_repo.get(id);
            alsoMark = entry && !entry->secret && !entry->image;
            if (!alsoMark) {
                qCDebug(lcPopup) << "name box not asked: the copy is already a password copy, a picture or gone";
            }
        } catch (const db::DbError& err) {
            qCWarning(lcPopup) << "reading the copy failed:" << err.what();
        }
        if (alsoMark && (!m_passwords || !m_passwords->isSetUp())) {
            // A plain text in a group called Passwords would look protected and not be: don't move it.
            showMessage(tr("The Passwords group holds password copies, kept encrypted: set a master password in "
                           "Settings › Passwords first."));
            refreshSelecting(follow);
            return;
        }
    }
    QString problem;
    try {
        const auto change = m_repo.setGroup(id, group);
        problem = refusal(change, m_repo.limits(), groups::normalize(group));
        if (problem.isEmpty() && alsoMark) {
            // The same password may already be kept: that copy stays, and it goes to the group too.
            const qint64 holder = m_passwords->markAsPassword(id).value_or(id);
            if (holder != id) {
                m_repo.setGroup(holder, group);
                qCDebug(lcPopup) << "name box not asked: the same password was already kept";
            } else if (const auto marked = m_repo.get(id); marked && marked->secret) {
                markedNow = id;
            } else {
                qCDebug(lcPopup) << "name box not asked: marking as password returned nothing (vault or database)";
            }
            if (follow.kind == Kind::Entry && follow.id == id) {
                follow.id = holder;
            }
        }
        if (problem.isEmpty() && follow.kind == Kind::Entry && (follow.id == id || alsoMark)) {
            // The copy left its place in the group tree: find it again wherever it is now.
            follow.path.clear();
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "assign group failed:" << err.what();
    }
    if (!problem.isEmpty()) {
        showMessage(problem);
    }
    refreshSelecting(follow);
    if (markedNow != 0) {
        emit passwordMarked(markedNow);
    }
}

void PopupWindow::moveGroup(const QString& path, int delta)
{
    try {
        m_repo.moveGroup(path, delta);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "move group failed:" << err.what();
    }
    refreshSelecting(Selection{Kind::Group, 0, path});
}

void PopupWindow::moveItem(const QModelIndex& index, int delta)
{
    const Selection selection = selectionOf(index);
    if (m_model->kindAt(index) == Kind::Group) {
        moveGroup(selection.path, delta);
        return;
    }
    try {
        const Entry* e = entryFor(index);
        if (e && e->pinned() && !index.parent().isValid() && m_controller->query().trimmed().isEmpty()) {
            m_repo.movePinned(e->id, delta); // a row of the Pinned list
        } else {
            return; // Favorites stays first; other copies are ordered by time
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "move failed:" << err.what();
    }
    refreshSelecting(selection);
}

void PopupWindow::editGroup(qint64 id)
{
    Selection follow = selectionOf(m_view->currentIndex());
    try {
        const auto e = m_repo.get(id);
        if (!e) {
            return;
        }
        std::optional<QString> group;
        {
            ModalGuard guard(m_modalDepth);
            group = m_groupPrompt(this, e->group, m_repo.groups());
        }
        if (group) {
            assignGroup(id, *group, follow);
            return;
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "assign group failed:" << err.what();
    }
    refreshSelecting(follow);
}

void PopupWindow::editNote(qint64 id)
{
    try {
        const auto e = m_repo.get(id);
        if (!e) {
            return;
        }
        std::optional<QString> text;
        if (!e->image && !e->secret) {
            text = e->content;
        }
        std::optional<QString> newText;
        const EditApply apply = [&](const CopyEdit& edit) -> QString {
            try {
                if (edit.text && *edit.text != e->content) {
                    switch (m_repo.setContent(id, *edit.text, m_maxItemBytes)) {
                    case db::Repository::ContentChange::Done:
                        newText = *edit.text;
                        break;
                    case db::Repository::ContentChange::Empty:
                        return tr("The text can't be empty.");
                    case db::Repository::ContentChange::TooLarge:
                        return tr("The text is larger than the limit of %1 bytes.").arg(m_maxItemBytes);
                    case db::Repository::ContentChange::Duplicate:
                        return tr("Another copy already has this text.");
                    case db::Repository::ContentChange::NotText:
                    case db::Repository::ContentChange::Missing:
                        return tr("This copy's text can't be edited.");
                    }
                }
                m_repo.setNote(id, edit.note);
            } catch (const db::DbError& err) {
                qCWarning(lcPopup) << "edit copy failed:" << err.what();
                return tr("Could not save: the history is unavailable.");
            }
            return {};
        };
        {
            ModalGuard guard(m_modalDepth);
            m_editPrompt(this, e->note, text, apply);
        }
        if (newText) {
            emit textEdited(id, *newText);
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "edit note failed:" << err.what();
    }
    refreshSelecting(selectionOf(m_view->currentIndex()));
}

QPixmap PopupWindow::hoverPicture(qint64 id, qreal ratio)
{
    if (id <= 0) {
        return {};
    }
    // The stored thumbnail is 320 pixels; on a high-DPI screen the preview is made from the picture itself, scaled to
    // 320 logical pixels. A picture that is already smaller shows as it is. Only the last one is kept, and dropped when
    // the list changes or the popup closes: a deleted picture must not stay in memory.
    if (id == m_hoverId && ratio == m_hoverRatio && !m_hoverPixmap.isNull()) {
        return m_hoverPixmap;
    }
    QPixmap pixmap;
    try {
        const QImage image = QImage::fromData(m_repo.imageData(id), "PNG");
        if (image.isNull()) {
            return {};
        }
        const int box = qRound(kThumbnailSize * ratio);
        if (image.width() > box || image.height() > box) {
            pixmap = QPixmap::fromImage(image.scaled(box, box, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            pixmap.setDevicePixelRatio(ratio);
        } else {
            pixmap = QPixmap::fromImage(image);
        }
    } catch (const db::DbError& e) {
        qCWarning(lcPopup) << "failed to read the picture for the preview:" << e.what();
        return {};
    }
    m_hoverPixmap = pixmap;
    m_hoverId = id;
    m_hoverRatio = ratio;
    return pixmap;
}

void PopupWindow::forgetHoverPicture()
{
    m_hoverPixmap = QPixmap();
    m_hoverId = 0;
}

QString PopupWindow::warning() const
{
    return m_warning->isHidden() ? QString() : m_warning->text();
}

void PopupWindow::setWarning(const QString& message)
{
    m_warning->setText(message.isEmpty() ? QString() : QStringLiteral("⚠ ") + message);
    m_warning->setVisible(!message.isEmpty());
}

void PopupWindow::flash(const QString& message)
{
    m_footer->setText(message);
    QTimer::singleShot(5000, this, [this, message] {
        if (m_footer->text() == message) {
            m_footer->setText(m_footerHint);
        }
    });
}

void PopupWindow::clearHistory(bool everything)
{
    if (isBusy()) {
        return;
    }
    endUndo(); // nothing forgotten may come back after a clear
    qint64 count = 0;
    try {
        count = everything ? m_repo.count() : m_repo.countRecent();
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "counting copies failed:" << err.what();
        return;
    }
    if (count == 0) {
        showMessage(everything ? tr("The history is already empty.") : tr("Recent is already empty."));
        return;
    }
    bool confirmed = false;
    {
        ModalGuard guard(m_modalDepth);
        const QString copies = count == 1 ? tr("1 copy") : tr("%1 copies").arg(count);
        qint64 snapshots = 0;
        try {
            snapshots = m_repo.countSnapshots();
        } catch (const db::DbError& err) {
            qCWarning(lcPopup) << "counting snapshots failed:" << err.what();
        }
        confirmed = m_confirm(this, everything
                                        ? tr("Delete all %1, including starred, pinned and grouped ones?\n"
                                             "Your groups stay, empty. This can't be undone.")
                                              .arg(copies)
                                            + (snapshots > 0 ? tr("\nYour snapshots stay too (\"Wipe everything now\" in Settings removes them).")
                                                             : QString())
                                        : tr("Clear Recent (%1)?\n"
                                             "Starred, pinned and grouped copies stay in their groups; "
                                             "the others are deleted.")
                                              .arg(copies));
    }
    if (!confirmed) {
        refreshSelecting(selectionOf(m_view->currentIndex()), /*focusList=*/false);
        return;
    }
    try {
        if (everything) {
            m_repo.clearHistory(true);
        } else {
            m_repo.clearRecent();
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "clearing the history failed:" << err.what();
    }
    QPixmapCache::clear(); // no thumbnails of cleared pictures stay in memory
    refreshSelecting(std::nullopt, /*focusList=*/false);
    m_search->setFocus();
}

// --- Snapshots (roadmap 29)

namespace {
// A refusal or anything skipped needs reading: a box. A plain success is a line in the footer.
bool snapshotNeedsBox(const db::Repository::SnapshotResult& r)
{
    return r.status != db::Repository::SnapshotStatus::Done || r.skippedTotal() > 0;
}
} // namespace

void PopupWindow::saveCopyAsSnapshot(qint64 id)
{
    std::optional<QString> name;
    {
        ModalGuard guard(m_modalDepth);
        name = m_textPrompt(this, tr("Save as snapshot"), tr("Name of the new snapshot:"), QString());
    }
    if (!name) {
        return;
    }
    db::Repository::SnapshotResult result;
    try {
        result = m_repo.createSnapshot(*name, {id});
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "saving a snapshot failed:" << err.what();
        return;
    }
    const QString text = snapshotSummary(result, name->simplified());
    snapshotNeedsBox(result) ? showMessage(text) : flash(text);
}

void PopupWindow::addCopyToSnapshot(qint64 id, qint64 snapshotId)
{
    db::Repository::SnapshotResult result;
    QString name;
    try {
        for (const auto& s : m_repo.snapshots()) {
            if (s.id == snapshotId) {
                name = s.name;
            }
        }
        result = m_repo.addToSnapshot(snapshotId, {id});
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "adding to a snapshot failed:" << err.what();
        return;
    }
    const QString text = snapshotSummary(result, name);
    snapshotNeedsBox(result) ? showMessage(text) : flash(text);
}

void PopupWindow::saveGroupAsSnapshot(const QString& path)
{
    std::optional<QString> name;
    {
        ModalGuard guard(m_modalDepth);
        name = m_textPrompt(this, tr("Save group as snapshot"), tr("Name of the new snapshot:"), groups::leaf(path));
    }
    if (!name) {
        return;
    }
    db::Repository::SnapshotResult result;
    try {
        result = m_repo.createSnapshotFromGroup(*name, path);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "saving a snapshot failed:" << err.what();
        return;
    }
    qCDebug(lcPopup) << "snapshot saved from a group:" << result.saved << "copies," << result.skippedTotal() << "skipped"; // counts only
    const QString text = snapshotSummary(result, name->simplified());
    snapshotNeedsBox(result) ? showMessage(text) : flash(text);
}

void PopupWindow::openSnapshots()
{
    if (isBusy()) {
        return;
    }
    SnapshotsWindow window(m_repo, m_textPrompt, m_confirm, this);
    connect(&window, &SnapshotsWindow::historyChanged, this, [this] { refreshSelecting(std::nullopt, /*focusList=*/false); });
    execDialog(window);
}

// Delete on a starred or grouped copy in the Recent list only takes it off Recent: it stays in its group. Anywhere
// else (a group, Pinned, search results, similar copies, or an unfiled copy) it deletes.
PopupWindow::DeleteKind PopupWindow::deleteKind(const Entry& copy, const QModelIndex& row) const
{
    const bool filed = copy.favorite || !copy.group.isEmpty();
    return m_model->isRecent(row) && !copy.pinned() && filed ? DeleteKind::LeaveRecent : DeleteKind::Delete;
}

void PopupWindow::remove(const QModelIndex& index, bool focusList)
{
    if (const Entry* e = entryFor(index)) {
        removeRow(index, deleteKind(*e, index), focusList);
    }
}

void PopupWindow::removeRow(const QModelIndex& index, DeleteKind kind, bool focusList)
{
    const Entry* e = entryFor(index);
    if (!e) {
        return;
    }
    endUndo();
    const qint64 id = e->id;
    // Keep the cursor in place: select the copy that slides into this row.
    std::optional<Selection> next;
    for (QModelIndex i = m_view->indexBelow(index); i.isValid(); i = m_view->indexBelow(i)) {
        if (entryFor(i) && entryFor(i)->id != id) {
            next = selectionOf(i);
            break;
        }
    }
    if (!next) {
        for (QModelIndex i = m_view->indexAbove(index); i.isValid(); i = m_view->indexAbove(i)) {
            if (i.flags() & Qt::ItemIsSelectable) {
                next = selectionOf(i);
                break;
            }
        }
    }
    deleteCopy(*e, kind);
    refreshSelecting(next, focusList);
}

void PopupWindow::deleteCopy(const Entry& copy, DeleteKind kind)
{
    const qint64 id = copy.id;
    if (copy.image) {
        QPixmapCache::remove(HistoryModel::thumbnailKey(copy.contentHash));
    }
    try {
        if (kind == DeleteKind::LeaveRecent) {
            m_repo.takeOffRecent(id); // does nothing when the copy is no longer filed: it is kept, not deleted
        } else {
            m_repo.remove(id);
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "delete failed:" << err.what();
        return;
    }
    dropSimilarRow(id); // last: it rebuilds the rows, and `copy` may be one of them
}

void PopupWindow::newGroup(const QString& parentPath)
{
    std::optional<QString> name;
    {
        ModalGuard guard(m_modalDepth);
        name = m_textPrompt(this, parentPath.isEmpty() ? tr("New group") : tr("New sub-group"),
                            parentPath.isEmpty()
                                ? tr("Name:")
                                : tr("Name of the new group inside %1:").arg(groups::display(parentPath)),
                            QString());
    }
    if (!name || groups::normalize(*name).isEmpty()) {
        refreshSelecting(selectionOf(m_view->currentIndex()));
        return;
    }
    QString created;
    try {
        created = m_repo.createGroup(parentPath.isEmpty() ? *name : parentPath + groups::kSeparator + *name);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "create group failed:" << err.what();
    }
    // Show where it landed.
    m_expanded.insert(QString());
    for (QString p = groups::parent(created); !p.isEmpty(); p = groups::parent(p)) {
        m_expanded.insert(p);
    }
    refreshSelecting(Selection{Kind::Group, 0, created});
}

void PopupWindow::renameIndex(const QModelIndex& index)
{
    if (const Entry* e = entryFor(index)) {
        editNote(e->id);
    } else if (m_model->kindAt(index) == Kind::Group) {
        renameGroup(m_model->pathAt(index)); // not Favorites or the Groups header: other kinds
    }
}

void PopupWindow::renameGroup(const QString& path)
{
    std::optional<QString> target;
    {
        ModalGuard guard(m_modalDepth);
        target = m_textPrompt(this, tr("Rename group"),
                              tr("New name, or a full path to move it (e.g. Work/Servers):"), path);
    }
    if (!target) {
        refreshSelecting(selectionOf(m_view->currentIndex()));
        return;
    }
    QString error;
    bool ok = false;
    try {
        ok = m_repo.renameGroup(path, *target, &error);
    } catch (const db::DbError& err) {
        error = QString::fromUtf8(err.what());
    }
    if (!ok) {
        ModalGuard guard(m_modalDepth);
        m_notify(this, tr("Could not rename the group: %1").arg(error));
        refreshSelecting(selectionOf(m_view->currentIndex()));
        return;
    }
    const QString renamed = groups::normalize(*target);
    // Keep the moved subtree's expansion, under its new name.
    QSet<QString> expanded;
    for (const QString& key : std::as_const(m_expanded)) {
        expanded.insert(!key.isEmpty() && groups::isWithin(key, path) ? renamed + key.mid(path.size()) : key);
    }
    for (QString p = groups::parent(renamed); !p.isEmpty(); p = groups::parent(p)) {
        expanded.insert(p);
    }
    m_expanded = expanded;
    refreshSelecting(Selection{Kind::Group, 0, renamed});
}

void PopupWindow::deleteGroup(const QString& path)
{
    bool confirmed = false;
    {
        ModalGuard guard(m_modalDepth);
        confirmed = m_confirm(this, groups::parent(path).isEmpty()
                ? tr("Delete the group %1 and its sub-groups?\nTheir copies go back to the top of Recent.").arg(groups::display(path))
                : tr("Delete the group %1 and its sub-groups?\nTheir copies move to %2.")
                      .arg(groups::display(path), groups::display(groups::parent(path))));
    }
    if (confirmed) {
        try {
            m_repo.deleteGroup(path);
        } catch (const db::DbError& err) {
            qCWarning(lcPopup) << "delete group failed:" << err.what();
        }
    }
    const QString parent = groups::parent(path);
    refreshSelecting(confirmed ? Selection{parent.isEmpty() ? Kind::GroupsRoot : Kind::Group, 0, parent}
                               : selectionOf(m_view->currentIndex()));
}

void PopupWindow::refreshSelecting(std::optional<Selection> selection, bool focusList)
{
    if (isBusy()) {
        return;
    }
    m_restore = std::move(selection);
    m_controller->refresh();
    if (focusList) {
        activateWindow(); // dialogs may have taken focus
        m_view->setFocus();
    }
}

void PopupWindow::onResultsUpdated()
{
    // Regex search: the calm hint under the search box (invalid pattern, or the scan was stopped).
    const QString regexNote = m_controller->regexNote();
    m_searchNote->setText(regexNote);
    m_searchNote->setVisible(!regexNote.isEmpty());
    if (m_controller->isHelp()) {
        m_view->setEmptyText(searchhelp::text(m_search->passwordKeyword()), /*list=*/true);
    } else if (m_controller->isPasswordSearch()) {
        const bool canMatch = m_passwords && m_passwords->canMatch();
        m_view->setEmptyText(!m_controller->passwordSearchNeedsUnlock() ? tr("No password copies match.")
                                 : canMatch ? tr("Locked: only a whole password matches. Press Enter to unlock "
                                                 "and search inside your passwords.")
                                            : tr("Locked. Press Enter to unlock and search your passwords."));
    } else {
        m_view->setEmptyText(m_controller->query().trimmed().isEmpty()
                                 ? tr("Nothing copied yet. Copied text will show up here.")
                                 : m_controller->regexState() == SearchController::RegexState::Invalid ? regexNote
                                 : m_controller->searchesAll() ? tr("No matches")
                                                               : tr("No matches in the copies listed. Older ones are not searched "
                                                                    "(Settings › Search)."));
    }

    if (m_quickPaste) {
        const bool searching = m_controller->isPasswordSearch() || !m_controller->query().trimmed().isEmpty();
        m_model->setQuickNumbers(m_quickPasteCount, searching ? std::nullopt : std::optional(m_quickPasteFrom));
        if (m_openQuickGroups && !searching && m_quickPasteFrom == QuickPasteFrom::Starred) {
            for (int n = 1; n <= m_quickPasteCount; ++n) { // a number nobody sees is no use
                for (QModelIndex up = m_model->quickEntry(n).parent(); up.isValid(); up = up.parent()) {
                    m_expanded.insert(expandKey(*m_model, up));
                }
            }
        }
    }
    m_openQuickGroups = false;

    // Re-open what was open (the model rebuild collapsed everything).
    const QSet<QString> expanded = m_expanded;
    for (const QString& key : expanded) {
        const QModelIndex group = m_model->findGroup(key);
        if (group.isValid()) {
            m_view->expand(group);
        }
    }
    m_expanded = expanded; // drop nothing that is merely missing right now

    QModelIndex target;
    if (m_restore) {
        switch (m_restore->kind) {
        case Kind::Entry:
            target = m_model->findEntry(m_restore->id, m_restore->path);
            if (!target.isValid()) {
                target = m_model->findEntry(m_restore->id);
            }
            if (!target.isValid()) { // not in the list: in a group that is closed?
                try {
                    if (const auto e = m_repo.get(m_restore->id); e && !e->group.isEmpty()) {
                        target = m_model->findEntry(e->id, e->group);
                    }
                } catch (const db::DbError& err) {
                    qCWarning(lcPopup) << "reading the selected copy failed:" << err.what();
                }
            }
            break;
        case Kind::Group:
        case Kind::GroupsRoot:
        case Kind::Favorites:
            target = m_model->findGroup(m_restore->path);
            break;
        case Kind::Header:
            break;
        }
    }
    m_restore.reset();
    if (target.isValid()) {
        m_view->selectIndex(target);
    } else {
        m_view->selectFirstEntry(m_startFocus); // on opening and after each search
    }
}

// Read again when chosen, not when the menu was built: the copy may have become a password meanwhile, and a
// password's text must never reach the screen.
void PopupWindow::showQrCode(qint64 id)
{
    std::optional<Entry> entry;
    try {
        entry = m_repo.get(id);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "reading a copy for its QR code failed:" << err.what();
        return;
    }
    if (!entry || entry->secret || entry->image || entry->content.isEmpty()) {
        return;
    }
    m_qrView(this, entry->content);
}

QMenu* PopupWindow::createContextMenu(const Entry& entry, QWidget* parent, const QModelIndex& clicked)
{
    const qint64 id = entry.id;
    auto* menu = new QMenu(parent);
    menu->addAction(entry.favorite ? tr("Remove star") : tr("★ Star"), this, [this, id] { toggleFavorite(id); });
    menu->addAction(entry.pinned() ? tr("Unpin") : tr("Pin to the top"), this, [this, id] { togglePin(id); });

    QMenu* groupMenu = menu->addMenu(tr("Group"));
    QStringList existing;
    try {
        existing = m_repo.groups();
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "listing groups failed:" << err.what();
    }
    for (const QString& group : existing) {
        QAction* action = groupMenu->addAction(groups::display(group), this, [this, id, group] {
            assignGroup(id, group, Selection{Kind::Entry, id, {}});
        });
        action->setCheckable(true);
        action->setChecked(group == entry.group);
    }
    if (!existing.isEmpty()) {
        groupMenu->addSeparator();
    }
    groupMenu->addAction(tr("New group…"), this, [this, id] { editGroup(id); });
    if (!entry.group.isEmpty()) {
        groupMenu->addAction(tr("Remove from group"), this, [this, id] {
            assignGroup(id, QString(), Selection{Kind::Entry, id, {}});
        });
    }

    menu->addAction(entry.note.isEmpty() ? tr("Add note…\tF2") : tr("Edit note…\tF2"), this, [this, id] { editNote(id); });
    if (!entry.secret && !entry.image) { // a password copy or a picture is never offered to a snapshot
        QMenu* snapshotMenu = menu->addMenu(tr("Save as snapshot"));
        snapshotMenu->addAction(tr("New snapshot with this copy…"), this, [this, id] { saveCopyAsSnapshot(id); });
        try {
            const auto existingSnapshots = m_repo.snapshots();
            if (!existingSnapshots.empty()) {
                snapshotMenu->addSeparator();
            }
            for (const auto& snapshot : existingSnapshots) {
                QString label = tr("Add to \"%1\"").arg(snapshot.name);
                label.replace(QLatin1Char('&'), QStringLiteral("&&"));
                const qint64 snapshotId = snapshot.id;
                snapshotMenu->addAction(label, this, [this, id, snapshotId] { addCopyToSnapshot(id, snapshotId); });
            }
        } catch (const db::DbError& err) {
            qCWarning(lcPopup) << "listing snapshots failed:" << err.what();
        }
    }
    if (entry.secret) { // text and pictures have it in their Paste as menu (Settings › Paste as); a password has no such menu
        QAction* once = menu->addAction(platformKeys(tr("Paste once\tCtrl+Shift+Enter")), this,
                                        [this, id] { togglePasteOnce(id); });
        once->setCheckable(true);
        once->setChecked(entry.pasteOnce);
        once->setToolTip(tr("Forgotten from the history right after it is pasted from ClipItTo. "
                            "Pinned and starred copies are kept; their mark is removed."));
    }
    if (entry.secret) {
        menu->addSeparator();
        menu->addAction(tr("Show password"), this, [this, id] { revealPassword(id); });
        menu->addAction(tr("Not a password (keep as text)"), this, [this, id] { unmarkPassword(id); });
        menu->addAction(platformKeys(tr("New password…\tCtrl+N")), this, &PopupWindow::createPassword);
        if (m_passwords && m_passwords->isUnlocked()) {
            menu->addAction(tr("Lock passwords"), m_passwords, &PasswordKeeper::lock);
        }
    } else if (entry.image) {
        menu->addMenu(createPasteAsMenu(entry, menu)); // Paste text from picture comes first in it
    } else {
        menu->addMenu(createPasteAsMenu(entry, menu));
        QAction* snippet = menu->addAction(tr("Snippet (fill in {date}, {ask:Name}… when pasted)"), this,
                                           [this, id] { toggleSnippet(id); });
        snippet->setCheckable(true);
        snippet->setChecked(entry.snippet);
        menu->addAction(tr("Show as QR code…"), this, [this, id] { showQrCode(id); });
        if (m_compareId != 0 && m_compareId != id) {
            menu->addAction(tr("Compare with the remembered copy…"), this, [this, id] { compareWithRemembered(id); });
        }
        QAction* remember = menu->addAction(tr("Compare: remember this copy"), this, [this, id] { rememberForCompare(id); });
        remember->setCheckable(true);
        remember->setChecked(m_compareId == id);
        menu->addAction(tr("Show similar copies"), this, [this, id] { showSimilar(id); });
        if (m_similar) {
            menu->addAction(tr("Keep this one, delete the others"), this, [this, id] { keepOnlyThis(id); });
        }
        QAction* mark = menu->addAction(tr("Mark as password"), this, [this, id] { markAsPassword(id); });
        if (!m_passwords || !m_passwords->isSetUp()) {
            mark->setEnabled(false);
            mark->setToolTip(tr("Set a master password in Settings › Passwords first."));
            menu->setToolTipsVisible(true);
        }
    }
    if (!entry.secret) {
        menu->addAction(tr("Preview\tSpace"), this, [this, id] { previewIndex(m_model->findEntry(id)); });
    }
    menu->addSeparator();
    // The copy can be filed, unfiled or pinned (auto-grouping, a sync) and the list read again while the menu is open:
    // Delete does what it meant for the row that was clicked, and the copy is found by its id.
    const QModelIndex shown = clicked.isValid() ? clicked : m_model->findEntry(id);
    menu->addAction(tr("Delete"), this, [this, id, path = m_model->pathAt(shown),
                                         kind = deleteKind(entry, shown)] {
        if (const QModelIndex index = m_model->findEntry(id, path); index.isValid()) {
            removeRow(index, kind);
            return;
        }
        std::optional<Entry> copy;
        try {
            copy = m_repo.get(id);
        } catch (const db::DbError& err) {
            qCWarning(lcPopup) << "reading a copy to delete failed:" << err.what();
        }
        if (copy) {
            endUndo();
            deleteCopy(*copy, kind);
            refreshSelecting(selectionOf(m_view->currentIndex()));
        }
    });
    return menu;
}

// "Others": a submenu with the items the Paste as setting leaves unticked, unless paste_as_others is off.
void PopupWindow::addOthersMenu(QMenu* menu, const QList<pasteas::Item>& items, const QStringList& shown,
                                const std::function<void(QMenu*, const QString&)>& addItem)
{
    if (!m_pasteAsOthers) {
        return;
    }
    auto* others = new QMenu(tr("Ot&hers"), menu);
    for (const pasteas::Item& item : items) {
        if (!shown.contains(item.id)) {
            addItem(others, item.id);
        }
    }
    if (others->isEmpty()) {
        delete others;
        return;
    }
    fixMnemonics(others);
    if (menu->actions().size() > 0) {
        menu->addSeparator();
    }
    menu->addMenu(others);
}

// The choices for a picture (Shift+Enter, and the right-click menu): the items of the paste_as_picture setting,
// by default its text first, then that text changed, then the picture itself.
QMenu* PopupWindow::createPictureMenu(const Entry& picture, QWidget* parent)
{
    auto* menu = new QMenu(tr("Paste &as"), parent);
    const qint64 id = picture.id;
    const bool canRead = m_textFromPicture && m_textFromPictureAvailable;
    const QString reason = m_textFromPictureReason.isEmpty() ? tr("Text recognition is not available here.")
                                                             : m_textFromPictureReason;
    const QList<pasteas::Item> items = pasteas::pictureItems();
    QHash<QString, QString> labels;
    for (const pasteas::Item& item : items) {
        labels.insert(item.id, item.label);
    }
    const auto addItem = [&](QMenu* target, const QString& itemId) {
        const QString label = labels.value(itemId);
        QAction* action = nullptr;
        if (itemId == QLatin1String(pasteas::kPictureText)) {
            action = target->addAction(label, this, [this, id] { pasteTextFromPicture(id); });
        } else if (itemId == QLatin1String(pasteas::kPictureChanged)) {
            QMenu* changed = target->addMenu(label);
            action = changed->menuAction();
            // The changes that make sense for recognized text; the rest (JSON, URL, Base64) stay for text copies.
            for (const texttransform::Info& info : texttransform::all()) {
                const texttransform::Kind kind = info.kind;
                if (kind != texttransform::Kind::OneLine && kind != texttransform::Kind::CollapseSpaces
                    && kind != texttransform::Kind::Trim && kind != texttransform::Kind::Upper
                    && kind != texttransform::Kind::Lower && kind != texttransform::Kind::Title) {
                    continue;
                }
                changed->addAction(info.label, this, [this, id, kind] { pasteTextFromPicture(id, kind); });
            }
        } else if (itemId == QLatin1String(pasteas::kPasteOnce)) {
            action = addPasteOnceItem(target, label, picture);
        } else if (itemId == QLatin1String(pasteas::kPictureTranslate)) {
            // Read the text, then translate it with a pack.
            const int before = int(target->actions().size());
            addTranslateMenu(target, label, QString(),
                             [this, id](const QString& packId) { translatePictureAndPaste(id, packId); }, /*withPreview=*/true);
            action = target->actions().size() > before ? target->actions().last() : nullptr;
        } else if (itemId == QLatin1String(pasteas::kPicturePaste)) {
            const Entry copy = picture;
            target->addAction(label, this, [this, copy] {
                emit entryActivated(copy);
                hidePopup();
            });
        }
        if (action && !canRead && itemId != QLatin1String(pasteas::kPicturePaste)) {
            action->setEnabled(false);
            action->setToolTip(reason);
            target->setToolTipsVisible(true);
        }
    };
    const QStringList shown = pasteas::shownIds(m_pasteAsPicture, items);
    for (const QString& itemId : shown) {
        addItem(menu, itemId);
    }
    addOthersMenu(menu, items, shown, addItem);
    return menu;
}

// Orange items and a border, so the Paste as menu is not mistaken for the list of copies. On a light theme the
// orange is darker (about 4.6:1 against white instead of 2.6:1), and the selected row has light text. The popup's
// own palette decides, which follows the theme setting (a menu has its own default palette, not the theme's).
static void styleTransformMenu(QMenu* menu, const QPalette& around)
{
    const bool light = around.color(QPalette::Window).lightness() > 128;
    const QString orange = light ? QStringLiteral("#b85c00") : QStringLiteral("#e08a1e");
    const QString onOrange = light ? QStringLiteral("#ffffff") : QStringLiteral("#1b1b1b");
    menu->setStyleSheet(QStringLiteral("QMenu { border: 1px solid %1; }"
                                       "QMenu::item { color: %1; }"
                                       "QMenu::item:selected { background-color: %1; color: %2; }"
                                       "QMenu::item:disabled { color: gray; background: transparent; }")
                            .arg(orange, onOrange));
}

// The "Number" item for a copy that is one number: a submenu with the number in the other base and as bits
// (pasted when chosen), then the numbers of its set bits (0-based, as in 0x123 = 8 5 1 0) as information lines.
// A number that can only be one base shows only the other base; one that can be both shows both (hex first).
// The Number submenu, grouped by how the text is read: everything about it as a hex number together, then everything about it
// as a decimal one (a text such as 123 can be both). Each group: the number in the other base, as bits, and which bits are set
// (an information line, nothing to paste).
void PopupWindow::addNumberBits(QMenu* target, const QString& text)
{
    const std::optional<numbertext::Number> number = numbertext::parse(text);
    if (!number) {
        return;
    }
    const bool both = number->canBeHex && number->canBeDec;
    QMenu* sub = target->addMenu(tr("&Number"));
    const auto paste = [&](const QString& label, const QString& out) {
        sub->addAction(label, this, [this, out] {
            emit textActivated(out);
            hidePopup();
        });
    };
    bool first = true;
    // `readAsHex`: the text is read as a hex number (then offered as decimal), else as a decimal one (offered as hex).
    const auto group = [&](bool readAsHex, std::uint64_t value) {
        if (both) { // one reading needs no heading
            if (!first) {
                sub->addSeparator();
            }
            sub->addAction(readAsHex ? tr("Read as hex") : tr("Read as decimal"))->setEnabled(false);
        }
        first = false;
        const QString converted = readAsHex ? numbertext::decText(value) : numbertext::hexText(value);
        paste(readAsHex ? tr("To decimal: %1").arg(converted) : tr("To hex: %1").arg(converted), converted);
        const QString bits = numbertext::binaryText(value);
        paste(tr("As bits: %1").arg(bits), bits);
        if (!numbertext::setBits(value).isEmpty()) {
            sub->addAction(tr("Bits set: %1").arg(numbertext::bitsText(value)))->setEnabled(false);
        }
    };
    if (number->canBeHex) {
        group(true, number->hexValue);
    }
    if (number->canBeDec) {
        group(false, number->decValue);
    }
}

QMenu* PopupWindow::createPasteAsMenu(const Entry& entry, QWidget* parent)
{
    if (entry.image) {
        QMenu* picture = createPictureMenu(entry, parent);
        styleTransformMenu(picture, palette());
        fixMnemonics(picture);
        if (picture->isEmpty()) {
            picture->addAction(tr("No items selected: see Settings › Paste as"))->setEnabled(false);
        }
        return picture;
    }
    auto* menu = new QMenu(tr("Paste &as"), parent);
    styleTransformMenu(menu, palette());
    const QString text = entry.content;
    const QList<texttransform::Info> transforms = texttransform::all();
    const auto addItem = [&](QMenu* target, const QString& itemId) {
        if (itemId == QLatin1String(pasteas::kKeyboardLayout)) {
            addKeyboardLayoutEntries(target, text);
        } else if (itemId == QLatin1String(pasteas::kTranslate)) {
            addTranslateMenu(target, tr("Tran&slate"), text,
                             [this, text](const QString& packId) { translateAndPaste(packId, text); },
                             /*withPreview=*/true);
        } else if (itemId == QLatin1String(pasteas::kPasteOnce)) {
            addPasteOnceItem(target, tr("Paste on&ce"), entry);
        } else if (itemId == QLatin1String(pasteas::kRich)) {
            if (entry.rich) { // a copy without a formatted version has nothing to offer here
                target->addAction(tr("With &formatting"), this, [this, entry] {
                    emit richActivated(entry);
                    hidePopup();
                });
            }
        } else if (itemId == QLatin1String(pasteas::kNumber)) {
            addNumberBits(target, text);
        } else if (itemId == QLatin1String(pasteas::kSmart)) {
            addSmartActions(target, text);
        } else if (itemId == QLatin1String(pasteas::kEdit)) {
            target->addAction(tr("&Edit, then paste…"), this, [this, id = entry.id] { editAndPaste(id); });
        } else if (itemId == QLatin1String(pasteas::kTypeOut)) {
            if (m_canTypeOut && !text.isEmpty() && text.size() <= pasteas::kMaxTypedChars) {
                QAction* type = target->addAction(tr("T&ype it out"), this, [this, text] {
                    emit typeOutRequested(text);
                    hidePopup();
                });
                type->setToolTip(tr("Types the text key by key, for places where a paste is blocked (a remote desktop, a "
                                    "virtual machine, some sign-in fields). It stops if you switch to another window."));
            }
        } else {
            for (const texttransform::Info& info : transforms) {
                if (info.id != itemId) {
                    continue;
                }
                const texttransform::Kind kind = info.kind;
                target->addAction(info.label, this, [this, text, kind] {
                    QString why;
                    const std::optional<QString> out = texttransform::apply(kind, text, &why);
                    if (!out) {
                        showMessage(why);
                        return;
                    }
                    emit textActivated(*out);
                    hidePopup();
                });
            }
        }
    };
    const QList<pasteas::Item> items = pasteas::textItems();
    const QStringList shown = pasteas::shownIds(m_pasteAsText, items);
    for (const QString& itemId : shown) {
        addItem(menu, itemId);
    }
    addOthersMenu(menu, items, shown, addItem);
    fixMnemonics(menu);
    if (menu->isEmpty()) {
        QAction* hint = menu->addAction(tr("No items selected: see Settings › Paste as"));
        hint->setEnabled(false);
    }
    return menu;
}

// The "Paste once" toggle, an item of the Paste as list like the others (Settings › Paste as: shown in the menu or under
// "Others", and its place). Ticked while the copy is marked.
QAction* PopupWindow::addPasteOnceItem(QMenu* menu, const QString& label, const Entry& entry)
{
    const qint64 id = entry.id;
    QAction* once = menu->addAction(label, this, [this, id] { togglePasteOnce(id); });
    once->setCheckable(true);
    once->setChecked(entry.pasteOnce);
    once->setToolTip(platformKeys(tr("Forgotten from the history right after it is pasted from ClipItTo (Ctrl+Shift+Enter pastes "
                                     "and forgets in one go). Pinned and starred copies are kept; their mark is removed.")));
    menu->setToolTipsVisible(true);
    return once;
}

// One mnemonic letter per shown item: the later of two items with the same letter loses it.
void PopupWindow::fixMnemonics(QMenu* menu)
{
    const QList<QAction*> actions = menu->actions();
    QStringList texts;
    for (const QAction* a : actions) {
        texts << a->text();
    }
    const QStringList fixed = pasteas::uniqueMnemonics(texts);
    for (qsizetype i = 0; i < actions.size(); ++i) {
        if (!actions[i]->isSeparator() && actions[i]->text() != fixed[i]) {
            actions[i]->setText(fixed[i]);
        }
    }
}

void PopupWindow::addTranslateMenu(QMenu* menu, const QString& title, const QString& text,
                                   std::function<void(const QString& packId)> chosen, bool withPreview)
{
    if (!m_translation.builtIn || !m_translation.packsFor) {
        return;
    }
    const QList<TranslationPackInfo> packs = m_translation.packsFor(text);
    if (packs.isEmpty()) {
        QAction* none = menu->addAction(title);
        none->setEnabled(false);
        none->setToolTip(m_translation.packsFor(QString()).isEmpty()
                             ? tr("No language pack is installed: add one in Settings › Translation.")
                             : tr("No installed language pack translates from the language of this text."));
        menu->setToolTipsVisible(true);
        return;
    }
    QMenu* sub = menu->addMenu(title);
    for (const TranslationPackInfo& pack : packs) {
        const QString id = pack.id;
        sub->addAction(pack.label, this, [chosen, id] { chosen(id); });
    }
    if (withPreview) {
        // The same as Ctrl+T: see the translation first, paste it only if you choose to.
        QAction* show = sub->addAction(tr("Show the translation only\tCtrl+T"), this, [this] { previewTranslation(); });
        show->setObjectName(QStringLiteral("translate_preview"));
        show->setToolTip(tr("Translate and show the result in a window; nothing is pasted unless you choose Paste there."));
        sub->setToolTipsVisible(true);
    }
}

// Ctrl+T: the selected copy translated with the first installed pack that fits its language, shown but not pasted.
void PopupWindow::previewTranslation()
{
    if (isBusy() || !m_translation.builtIn || !m_translation.packsFor || !m_translation.translate) {
        return;
    }
    const Entry* entry = entryFor(m_view->currentIndex());
    if (entry && entry->image) {
        // A picture: its text is read first (off the GUI thread), then shown translated, like a text copy.
        if (!m_textFromPicture || !m_textFromPictureAvailable) {
            showQuiet(m_textFromPictureReason.isEmpty() ? tr("Text recognition is not available here.") : m_textFromPictureReason);
            return;
        }
        const qint64 id = entry->id; // setWorking() refreshes the list, which frees `entry`
        setWorking(tr("Reading the text in the picture…"));
        m_textFromPicture(id, [this, self = QPointer<PopupWindow>(this)](const QString& text, const QString& error) {
            if (!self) {
                return;
            }
            setWorking(QString());
            if (!error.isEmpty()) {
                showMessage(error);
            } else if (text.trimmed().isEmpty()) {
                showQuiet(tr("No text found in the picture."));
            } else {
                showTranslationOf(text);
            }
        });
        return;
    }
    if (!entry || entry->content.trimmed().isEmpty()) {
        return;
    }
    showTranslationOf(entry->content);
}

void PopupWindow::showTranslationFor(QString text)
{
    if (isBusy()) {
        return;
    }
    if (!m_translation.builtIn || !m_translation.packsFor || !m_translation.translate) {
        showQuiet(tr("Translation is not available in this build of ClipItTo."));
        return;
    }
    if (text.trimmed().isEmpty()) {
        showQuiet(tr("Nothing to translate: the selection is empty."));
        return;
    }
    showTranslationOf(std::move(text));
}

// The text translated with the first installed pack that fits its language, shown in a window with Paste offered.
void PopupWindow::showTranslationOf(QString text)
{
    const QList<TranslationPackInfo> packs = m_translation.packsFor(text);
    if (packs.isEmpty()) {
        showQuiet(m_translation.packsFor(QString()).isEmpty()
                      ? tr("No language pack is installed: add one in Settings › Translation.")
                      : tr("No installed language pack translates from the language of this text."));
        return;
    }
    setWorking(tr("Translating…"));
    translateWithTimeout(packs.first().id, text, [this, self = QPointer<PopupWindow>(this)](const QString& out, const QString& error) {
        if (!self) {
            return;
        }
        setWorking(QString());
        if (!error.isEmpty()) {
            showMessage(error); // a real problem: the warning box
        } else if (out.trimmed().isEmpty()) {
            showQuiet(tr("The translation is empty."));
        } else if (showQuiet(out, /*offerPaste=*/true)) {
            emit textActivated(out); // Paste was chosen in the window
            hidePopup();
        }
    });
}

// Translating runs on a worker thread and cannot be cancelled. If it has not answered after a while the popup stops waiting
// (so it never stays stuck on "Translating…") and says so; a late answer is ignored.
void PopupWindow::translateWithTimeout(const QString& packId, const QString& text,
                                       std::function<void(const QString&, const QString&)> done)
{
    auto finished = std::make_shared<bool>(false);
    // A panic (panicReset) while it runs: whatever comes back, or the time-out, is dropped without a word.
    done = [this, epoch = m_resetEpoch, done = std::move(done)](const QString& out, const QString& error) {
        if (epoch == m_resetEpoch) {
            done(out, error);
        }
    };
    QTimer::singleShot(m_translateTimeoutMs, this, [finished, done, this] {
        if (*finished) {
            return;
        }
        *finished = true;
        done(QString(), tr("The translation did not finish in %1 seconds, so ClipItTo stopped waiting. Details are in "
                           "translation/translation.log in ClipItTo's data folder.")
                            .arg(m_translateTimeoutMs / 1000));
    });
    m_translation.translate(packId, text, [finished, done](const QString& out, const QString& error) {
        if (*finished) {
            return; // it came back after the popup gave up
        }
        *finished = true;
        done(out, error);
    });
}

bool PopupWindow::showQuiet(const QString& text, bool offerPaste)
{
    ModalGuard guard(m_modalDepth);
    return m_viewText && m_viewText(this, text, offerPaste);
}

void PopupWindow::translateAndPaste(const QString& packId, const QString& text)
{
    if (!m_translation.translate) {
        return;
    }
    setWorking(tr("Translating…"));
    translateWithTimeout(packId, text, [this, closings = m_closings, self = QPointer<PopupWindow>(this)](const QString& out, const QString& error) {
        if (!self || !endWorking(closings)) {
            return;
        }
        if (!error.isEmpty()) {
            showMessage(error);
        } else if (out.trimmed().isEmpty()) {
            showQuiet(tr("The translation is empty."));
        } else {
            emit textActivated(out);
            hidePopup();
        }
    });
}

// A picture: its text is read first, then translated; the pack has to fit the language of that text.
void PopupWindow::translatePictureAndPaste(qint64 id, const QString& packId)
{
    if (!m_textFromPicture || !m_textFromPictureAvailable || !m_translation.translate) {
        return;
    }
    setWorking(tr("Reading and translating the text in the picture…"));
    m_textFromPicture(id, [this, packId, closings = m_closings, self = QPointer<PopupWindow>(this)](const QString& text, const QString& error) {
        if (!self) {
            return;
        }
        if (closings != m_closings || !error.isEmpty() || text.trimmed().isEmpty()) {
            if (!endWorking(closings)) {
                return;
            }
            if (error.isEmpty()) {
                showQuiet(tr("No text found in the picture."));
            } else {
                showMessage(error);
            }
            return;
        }
        if (m_translation.fits && !m_translation.fits(packId, text)) {
            setWorking(QString());
            showQuiet(tr("The text in the picture does not look like the language this pack translates from."));
            return;
        }
        translateWithTimeout(packId, text, [this, closings, self](const QString& out, const QString& err) {
            if (!self || !endWorking(closings)) {
                return;
            }
            if (!err.isEmpty()) {
                showMessage(err);
            } else if (out.trimmed().isEmpty()) {
                showQuiet(tr("The translation is empty."));
            } else {
                emit textActivated(out);
                hidePopup();
            }
        });
    });
}

// Text typed with the wrong keyboard layout, converted key for key. One layout to go to (the opposite of the
// text's language): one entry. Several: a submenu with each.
void PopupWindow::addKeyboardLayoutEntries(QMenu* menu, const QString& text)
{
    const QString from = texttransform::layoutOf(text, m_keyboardLayouts);
    const QStringList targets = texttransform::convertibleTo(text, m_keyboardLayouts);
    if (m_keyboardLayouts.isEmpty() || targets.isEmpty()) {
        return;
    }
    const auto add = [this, text, from](QMenu* into, const QString& to, const QString& label) {
        into->addAction(label, this, [this, text, from, to] {
            QString why;
            const std::optional<QString> out = texttransform::convertLayout(text, from, to, &why);
            if (!out) {
                showMessage(why);
                return;
            }
            emit textActivated(*out);
            hidePopup();
        });
    };
    // A short preview of the result in the label, so the right layout is easy to pick.
    const auto preview = [&text, &from](const QString& to) {
        const std::optional<QString> out = texttransform::convertLayout(text, from, to);
        QString shown = out.value_or(QString()).simplified();
        if (shown.size() > 24) {
            shown = shown.left(24) + QStringLiteral("…");
        }
        return shown;
    };
    if (targets.size() == 1) {
        add(menu, targets.first(),
            tr("As %1 &keyboard: %2").arg(texttransform::layoutName(targets.first()), preview(targets.first())));
        return;
    }
    QMenu* sub = menu->addMenu(tr("Another &keyboard layout"));
    for (const QString& to : targets) {
        add(sub, to, tr("%1: %2").arg(texttransform::layoutName(to), preview(to)));
    }
}

void PopupWindow::pasteAs(const QModelIndex& index)
{
    const Entry* e = entryFor(index);
    if (!e || e->secret) {
        // No "Paste as" choices here: a password's text is never changed or shown, and a group, the Groups row and
        // Favorites are not copies. Shift+Enter opens the row's own menu, the one a right-click gives, under the row
        // (a section title has none, and nothing opens).
        if (index.isValid()) {
            showContextMenu(index, m_view->viewport()->mapToGlobal(m_view->visualRect(index).bottomLeft()));
        }
        if (e && isVisible()) {
            m_search->setFocus(); // as after "Paste as"; on a group row the list keeps the focus, as after the Menu key
        }
        return;
    }
    QMenu* menu = createPasteAsMenu(*e, this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction* first = nullptr; // the first choice is ready: one Enter picks it
    for (QAction* action : menu->actions()) {
        if (!action->isSeparator() && action->isEnabled()) {
            first = action;
            break;
        }
    }
    const QRect row = m_view->visualRect(index);
    {
        ModalGuard guard(m_modalDepth); // the menu takes the focus; the popup must not hide because of it
        if (first) {
            // On Wayland the choice is lost while the menu's window opens, and Enter did nothing: set it again after that.
            QTimer::singleShot(0, menu, [menu, first] {
                if (!menu->activeAction()) {
                    menu->setActiveAction(first);
                }
            });
        }
        menu->exec(m_view->viewport()->mapToGlobal(row.bottomLeft()), first);
    }
    if (isVisible()) {
        m_search->setFocus();
    }
}

void PopupWindow::pasteTextFromPicture(qint64 id, std::optional<texttransform::Kind> kind)
{
    if (!m_textFromPicture || !m_textFromPictureAvailable) {
        return;
    }
    setWorking(tr("Reading the text in the picture…")); // not a message box: that would wait for a click
    m_textFromPicture(id, [this, kind, closings = m_closings, self = QPointer<PopupWindow>(this)](const QString& text, const QString& error) {
        if (!self || !endWorking(closings)) {
            return;
        }
        if (!error.isEmpty()) {
            showMessage(error);
        } else if (text.trimmed().isEmpty()) {
            showQuiet(tr("No text found in the picture."));
        } else {
            QString out = text;
            if (kind) {
                QString why;
                const std::optional<QString> changed = texttransform::apply(*kind, text, &why);
                if (!changed) {
                    showMessage(why);
                    return;
                }
                out = *changed;
            }
            emit textActivated(out); // on the clipboard, and pasted like any copy
            hidePopup();
        }
    });
}

void PopupWindow::addOutOfRecentAction(QMenu* menu, const QString& path)
{
    bool out = false;
    try {
        out = path.isEmpty() ? m_repo.favoritesHiddenFromRecent() : m_repo.groupHiddenFromRecent(path);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "reading the Recent rule failed:" << err.what();
    }
    QAction* action = menu->addAction(tr("Keep out of Recent"), this,
                                      [this, path](bool checked) { setGroupOutOfRecent(path, checked); });
    action->setCheckable(true);
    action->setChecked(out);
    action->setToolTip(tr("Copies in this group don't appear in the Recent list (they stay here)."));
}

void PopupWindow::setGroupOutOfRecent(const QString& path, bool out)
{
    try {
        if (path.isEmpty()) {
            m_repo.setFavoritesHiddenFromRecent(out);
        } else {
            m_repo.setGroupHiddenFromRecent(path, out);
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "saving the Recent rule failed:" << err.what();
    }
    refreshSelecting(selectionOf(m_view->currentIndex()));
}

QMenu* PopupWindow::createFavoritesMenu(QWidget* parent)
{
    auto* menu = new QMenu(parent);
    addOutOfRecentAction(menu, QString());
    return menu;
}

QMenu* PopupWindow::createGroupMenu(const QString& path, QWidget* parent)
{
    auto* menu = new QMenu(parent);
    if (path.isEmpty()) {
        menu->addAction(tr("New group…"), this, [this] { newGroup(QString()); });
        menu->addAction(tr("Snapshots…"), this, [this] { openSnapshots(); });
        return menu;
    }
    if (isPasswordsGroup(path)) {
        menu->addAction(platformKeys(tr("New password…\tCtrl+N")), this, &PopupWindow::createPassword);
    }
    menu->addAction(tr("New sub-group…"), this, [this, path] { newGroup(path); });
    menu->addAction(tr("Rename group…\tF2"), this, [this, path] { renameGroup(path); });
    menu->addAction(tr("Move up (Alt+↑)"), this, [this, path] { moveGroup(path, -1); });
    menu->addAction(tr("Move down (Alt+↓)"), this, [this, path] { moveGroup(path, 1); });
    addOutOfRecentAction(menu, path);
    menu->addSeparator();
    menu->addAction(tr("Save group as snapshot…"), this, [this, path] { saveGroupAsSnapshot(path); });
    menu->addAction(tr("Snapshots…"), this, [this] { openSnapshots(); });
    menu->addSeparator();
    menu->addAction(tr("Delete group"), this, [this, path] { deleteGroup(path); });
    return menu;
}

void PopupWindow::showContextMenu(const QModelIndex& index, const QPoint& globalPos)
{
    QMenu* menu = nullptr;
    if (const Entry* e = entryFor(index)) {
        menu = createContextMenu(*e, this, index);
    } else if (m_model->kindAt(index) == Kind::Group || m_model->kindAt(index) == Kind::GroupsRoot) {
        menu = createGroupMenu(expandKey(*m_model, index), this);
    } else if (m_model->kindAt(index) == Kind::Favorites) {
        menu = createFavoritesMenu(this);
    }
    if (!menu) {
        return;
    }
    {
        ModalGuard guard(m_modalDepth);
        menu->exec(globalPos);
    }
    menu->deleteLater();
}

bool PopupWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::KeyPress && quickPasteKey(*static_cast<QKeyEvent*>(event))) {
        return true;
    }
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        if (m_similar) { // the first Esc leaves the "similar copies" view, the next one closes the popup
            endSimilar(true);
            return true;
        }
        hidePopup();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

bool PopupWindow::startSystemMove()
{
    QWindow* handle = windowHandle();
    if (!handle) {
        return false;
    }
    // Set first: the compositor may take focus away as soon as the move starts.
    m_systemMove = true;
    m_pointerLeftDuringMove = false;
    if (!(m_systemMoveStarter ? m_systemMoveStarter(handle) : handle->startSystemMove())) {
        m_systemMove = false;
        return false;
    }
    // Backstop, should no sign of the move's end ever arrive.
    m_moveEnd->start(kSystemMoveTimeoutMs);
    return true;
}

void PopupWindow::endSystemMove()
{
    if (!m_systemMove) {
        return;
    }
    m_systemMove = false;
    m_moveEnd->stop();
    // A focus loss during the move was let pass; if the focus didn't come back, act on it now.
    if (isVisible() && !isActiveWindow() && m_hideOnFocusLoss && m_modalDepth == 0) {
        hidePopup();
    }
}

bool PopupWindow::event(QEvent* event)
{
    if (m_systemMove) {
        if (event->type() == QEvent::Leave) {
            m_pointerLeftDuringMove = true; // the compositor grabbed the pointer
        } else if (event->type() == QEvent::Enter && m_pointerLeftDuringMove) {
            // The compositor gave the pointer back: the move is over. Its focus may follow
            // a moment later, so give that time before deciding to close.
            m_moveEnd->start(kSystemMoveSettleMs);
        }
    }
    return QWidget::event(event);
}

void PopupWindow::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() != QEvent::ActivationChange || !isVisible()) {
        return;
    }
    if (isActiveWindow()) {
        m_unfocused.invalidate();
        if (m_systemMove) { // a compositor move ends with the focus back here
            m_systemMove = false;
            m_moveEnd->stop();
        }
        return;
    }
    m_unfocused.start();
    // While the compositor moves us (Wayland) it may hold the focus: no reason to close yet.
    if (m_hideOnFocusLoss && m_modalDepth == 0 && !m_systemMove) {
        hidePopup();
    }
}

void PopupWindow::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    m_unfocused.invalidate();
    m_fileThumbnails->clear(); // a file may have changed or gone since the popup was last open
    emit visibilityChanged(true);
}

void PopupWindow::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    ++m_closings;
    returnFocusIfNoWindow(); // macOS: typing goes back to the app the user came from
    m_fileThumbnails->clear(); // nothing of the files stays in memory while the popup is closed
    QPixmapCache::clear(); // nor of pictures: one pruned while closed must not live on as a thumbnail
    forgetHoverPicture();
    // Nothing of a password stays on screen or in the search box once closed.
    m_revealTimer->stop();
    m_model->clearRevealed();
    m_search->leavePasswordMode();
    endSimilar(false);
    m_systemMove = false;
    m_moveEnd->stop();
    if (QGuiApplication::platformName() != QLatin1String("wayland") && m_lastPosition != pos()) {
        m_lastPosition = pos(); // wherever it was placed or dragged to
        emit closedAt(pos());
    }
    emit visibilityChanged(false);
}

void PopupWindow::addSmartActions(QMenu* menu, const QString& text)
{
    using Fit = smart::Action::Kind;
    for (const smart::Action& action : smart::actionsFor(text)) {
        const QString value = action.value;
        switch (action.kind) {
        case Fit::OpenLink:
            menu->addAction(tr("&Open the link"), this, [this, value] {
                hidePopup();
                m_openUrl(QUrl(value, QUrl::StrictMode));
            });
            break;
        case Fit::WriteMail:
            menu->addAction(tr("&Write to this address"), this, [this, value] {
                hidePopup();
                QUrl mail;
                mail.setScheme(QStringLiteral("mailto"));
                mail.setPath(value);
                m_openUrl(mail);
            });
            break;
        case Fit::OpenFolder:
            menu->addAction(tr("Open its &folder"), this, [this, value] {
                // Looked at only now, when it was asked for: a path on a network drive can take seconds to answer.
                QString path = value;
                if (path.startsWith(QLatin1String("~/"))) {
                    path = QDir::homePath() + path.mid(1);
                }
                const QFileInfo info(path);
                if (!info.exists()) {
                    showMessage(tr("This file or folder is not there (any more)."));
                    return;
                }
                hidePopup();
                // The folder itself, or the one a file is in. A Mac application is a folder that opening would start, and
                // a shortcut is followed by the shell its own way: both count as a file here.
                m_openUrl(QUrl::fromLocalFile(info.isDir() && !info.isBundle() && !info.isShortcut() ? info.absoluteFilePath() : info.absolutePath()));
            });
            break;
        case Fit::PasteColor:
        case Fit::PasteResult: {
            QString label = action.kind == Fit::PasteColor ? tr("As %1").arg(value) : tr("Result: %1").arg(value);
            label.replace(QLatin1Char('&'), QStringLiteral("&&"));
            menu->addAction(label, this, [this, value] {
                emit textActivated(value);
                hidePopup();
            });
            break;
        }
        }
    }
}

void PopupWindow::editAndPaste(qint64 id)
{
    std::optional<Entry> entry;
    try {
        entry = m_repo.get(id);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "reading a copy to edit failed:" << err.what();
        return;
    }
    if (!entry || entry->secret || entry->image) {
        return; // a password's text is never shown in an edit box
    }
    std::optional<PasteEdit> answer;
    {
        ModalGuard guard(m_modalDepth);
        answer = m_pasteEditPrompt(this, entry->content);
    }
    if (!answer || answer->text.isEmpty()) {
        if (isVisible()) {
            m_search->setFocus();
        }
        return;
    }
    if (answer->keep && answer->text != entry->content) {
        // Through the same door as a copy from the clipboard would take: the size limit and the password checks apply.
        emit keepEditedRequested(answer->text);
    }
    emit textActivated(answer->text);
    hidePopup();
}

void PopupWindow::previewIndex(const QModelIndex& index)
{
    const Entry* e = entryFor(index);
    if (!e || e->secret) {
        return;
    }
    QImage picture;
    QString text = e->content;
    try {
        if (e->image) {
            picture.loadFromData(m_repo.imageData(e->id), "PNG");
            if (picture.isNull()) {
                return;
            }
        } else if (const std::optional<Entry> whole = m_repo.get(e->id)) {
            if (whole->secret || whole->image) {
                return; // the list held a row read before the copy was marked as a password
            }
            text = whole->content;
        }
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "reading a copy to preview failed:" << err.what();
        return;
    }
    ModalGuard guard(m_modalDepth);
    m_previewView(this, text, picture);
}

void PopupWindow::rememberForCompare(qint64 id)
{
    m_compareId = m_compareId == id ? 0 : id; // choosing it again forgets it
    if (m_compareId != 0) {
        flash(tr("Remembered. Right-click another copy › Compare with the remembered copy."));
    }
}

void PopupWindow::compareWithRemembered(qint64 id)
{
    std::optional<Entry> first;
    std::optional<Entry> second;
    try {
        first = m_repo.get(m_compareId);
        second = m_repo.get(id);
    } catch (const db::DbError& err) {
        qCWarning(lcPopup) << "reading copies to compare failed:" << err.what();
        return;
    }
    if (!first || first->secret || first->image) {
        m_compareId = 0; // deleted meanwhile, or turned into a password
        showMessage(tr("The remembered copy is not there any more."));
        return;
    }
    if (!second || second->secret || second->image) {
        return;
    }
    ModalGuard guard(m_modalDepth);
    m_compareView(this, first->content, second->content);
}

} // namespace clipitto::ui
