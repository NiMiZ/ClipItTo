#include "SettingsDialog.h"
#include "AiAccess.h"
#include "BuildInfo.h"

#include "Paths.h"

#include "GroupPath.h"
#include "Hotkey.h"
#include "PasswordKeeper.h"
#include "AutoForget.h"
#include "PasswordIgnore.h"
#include "PasswordRules.h"
#include "SearchHelp.h"
#include "SecretScan.h"
#include "PasteKeys.h"
#include "PlatformKeys.h"
#include "TextTransform.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <algorithm>

#include <QCheckBox>
#include <QDir>
#include <QDate>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QCoreApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QSet>
#include <QKeyEvent>
#include <QShortcut>
#include <QStackedLayout>
#include <QTextDocumentFragment>
#include <QFrame>
#include <QPainter>
#include <QPointer>
#include <QClipboard>
#include <QGuiApplication>
#include <QScreen>
#include <QScrollArea>
#include <QStyle>
#include <QTabBar>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QRegularExpressionValidator>
#include <QPointer>
#include <QDesktopServices>
#include <QMenu>
#include <QPushButton>
#include <QUrl>
#include <QSpinBox>
#include <QTabWidget>
#include <QStyle>
#include <QScopeGuard>
#include <QToolButton>
#include <QUrlQuery>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace clipitto::ui {

namespace {

// Where "Donate" can lead. Another entry is one more line here (and in the FUNDING file); with more than
// one the button becomes a small menu. ClipItTo contacts nothing: a link is opened only when chosen.
struct SupportLink {
    const char* label;
    const char* url;
};
constexpr const char* kSupportEmail = "support@cohenzco.com";

QString systemName()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("Windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macOS");
#else
    return QStringLiteral("Linux");
#endif
}

constexpr SupportLink kSupportLinks[] = {
    {QT_TRANSLATE_NOOP("SettingsDialog", "PayPal"), "https://paypal.me/cnimiz"},
};

const QString kDefaultHotkey = Config{}.hotkey;

// Measured with tests/bench_encryption (see README, "Encrypted history").
constexpr const char* kEncryptionNote = QT_TRANSLATE_NOOP(
    "clipitto::ui::SettingsDialog",
    "256-bit encryption (ChaCha20-Poly1305); the key is kept in your system keyring, so there is no "
    "password to type. Cost: about 25 ms more when ClipItTo starts and under 1 ms more per saved copy; searching is just as fast. Turning it on or off converts the history once. Copies made before turning it on may "
    "remain readable in free disk space; for that, use full-disk encryption.");

// On a Mac, Qt's "Ctrl" is the ⌘ key and its "Meta" is ⌃, while the config names the keys as
// they are labelled (Ctrl, Alt, Shift, Cmd): translate between the two spellings.
QString swapMacModifiers(const QString& shortcut, bool toQt)
{
#ifdef Q_OS_MACOS
    QStringList parts = shortcut.split(QLatin1Char('+'));
    for (int i = 0; i + 1 < parts.size(); ++i) { // the last part is the key
        const QString mod = parts[i].trimmed().toLower();
        if (toQt && (mod == QLatin1String("ctrl") || mod == QLatin1String("control"))) {
            parts[i] = QStringLiteral("Meta");
        } else if (toQt && (mod == QLatin1String("cmd") || mod == QLatin1String("command") || mod == QLatin1String("win")
                            || mod == QLatin1String("super") || mod == QLatin1String("meta"))) {
            parts[i] = QStringLiteral("Ctrl");
        } else if (!toQt && mod == QLatin1String("ctrl")) {
            parts[i] = QStringLiteral("Cmd");
        } else if (!toQt && mod == QLatin1String("meta")) {
            parts[i] = QStringLiteral("Ctrl");
        }
    }
    return parts.join(QLatin1Char('+'));
#else
    if (!toQt) {
        return shortcut; // Qt's "Meta" is read as the Win (Super) key by parseHotkey
    }
    QStringList parts = shortcut.split(QLatin1Char('+'));
    for (int i = 0; i + 1 < parts.size(); ++i) { // the last part is the key
        const QString mod = parts[i].trimmed().toLower();
        if (mod == QLatin1String("win") || mod == QLatin1String("super") || mod == QLatin1String("cmd")
            || mod == QLatin1String("command")) {
            parts[i] = QStringLiteral("Meta");
        }
    }
    return parts.join(QLatin1Char('+'));
#endif
}

// The shortcut with the Win key added or taken away (canonical spelling), or empty when that leaves no valid shortcut.
QString withWinKey(const QString& shortcut, bool on)
{
    QStringList parts = shortcut.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return {};
    }
    const QString key = parts.takeLast().trimmed();
    QStringList kept;
    for (const QString& part : parts) {
        const QString mod = part.trimmed().toLower();
        if (mod != QLatin1String("win") && mod != QLatin1String("super") && mod != QLatin1String("meta")
            && mod != QLatin1String("cmd") && mod != QLatin1String("command")) {
            kept << part.trimmed();
        }
    }
    if (on) {
        kept << QStringLiteral("Win");
    }
    kept << key;
    const auto parsed = parseHotkey(kept.join(QLatin1Char('+')));
    return parsed ? parsed->canonical : QString();
}

bool hasWinKey(const QString& shortcut)
{
    const auto parsed = parseHotkey(shortcut);
    return parsed && (parsed->modifiers & win32::ModWin);
}

QKeySequence sequenceFor(const QString& hotkey)
{
    return QKeySequence::fromString(swapMacModifiers(hotkey, /*toQt=*/true), QKeySequence::PortableText);
}

// Qt calls the Windows key "Meta" (as Linux toolkits do); the keyboard says Win (Super on Linux).
QString withKeyboardNames(QString text)
{
#ifdef Q_OS_WIN
    text.replace(QLatin1String("Meta+"), QLatin1String("Win+"));
#elif !defined(Q_OS_MACOS)
    text.replace(QLatin1String("Meta+"), QLatin1String("Super+"));
#endif
    return text;
}

QString shownSequence(const QKeySequence& sequence)
{
    return withKeyboardNames(sequence.toString(QKeySequence::NativeText));
}

// A box that records a shortcut. Two differences from QKeySequenceEdit: the Windows key is shown by its name, and on
// Windows the key is the one on the keyboard whatever layout is active. With a Hebrew layout V arrives as "ה", which no
// shortcut can use; the shortcut is registered by its virtual key, so that is what is recorded.
class ShortcutEdit : public QKeySequenceEdit {
public:
    explicit ShortcutEdit(QWidget* parent) : QKeySequenceEdit(parent)
    {
        if (auto* line = findChild<QLineEdit*>()) {
            connect(line, &QLineEdit::textChanged, line, [line](const QString& text) {
                const QString named = withKeyboardNames(text);
                if (named != text) {
                    line->setText(named);
                }
            });
        }
    }

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if (const int key = keyboardKey(*event)) {
            QKeyEvent mapped(event->type(), key, event->modifiers(), QString(), event->isAutoRepeat());
            QKeySequenceEdit::keyPressEvent(&mapped);
            event->setAccepted(mapped.isAccepted());
            return;
        }
        QKeySequenceEdit::keyPressEvent(event);
    }
    void keyReleaseEvent(QKeyEvent* event) override
    {
        if (const int key = keyboardKey(*event)) {
            QKeyEvent mapped(event->type(), key, event->modifiers(), QString(), event->isAutoRepeat());
            QKeySequenceEdit::keyReleaseEvent(&mapped);
            event->setAccepted(mapped.isAccepted());
            return;
        }
        QKeySequenceEdit::keyReleaseEvent(event);
    }

private:
    // The letter or digit of the key itself, or 0 to take the event as it is.
    static int keyboardKey(const QKeyEvent& event)
    {
#ifdef Q_OS_WIN
        const quint32 vk = event.nativeVirtualKey(); // VK_A..VK_Z and VK_0..VK_9 equal Qt's Key_A.. and Key_0..
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
            return int(vk);
        }
#else
        Q_UNUSED(event)
#endif
        return 0;
    }
};

// An (i) icon whose explanation shows as a tooltip on hover, or right away on click, so
// longer notes don't take room in the window. `html` may hold simple markup.
QToolButton* makeInfoButton(QWidget* parent)
{
    auto* button = new QToolButton(parent);
    const QIcon icon = parent->style()->standardIcon(QStyle::SP_MessageBoxInformation);
    if (icon.isNull()) {
        button->setText(QStringLiteral("ⓘ"));
    } else {
        button->setIcon(icon);
        button->setIconSize(QSize(16, 16));
    }
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::TabFocus);
    button->setAccessibleName(SettingsDialog::tr("More information"));
    QObject::connect(button, &QToolButton::clicked, button, [button] {
        QToolTip::showText(button->mapToGlobal(QPoint(0, button->height())), button->toolTip(), button);
    });
    return button;
}

void setInfo(QToolButton* button, const QString& html)
{
    // A paragraph makes Qt treat it as rich text, which wraps instead of one long line.
    button->setToolTip(QStringLiteral("<p>%1</p>").arg(html));
}

// A dim, wrapping note under a field, hidden while it has nothing to say.
void setNote(QLabel* label, const QString& text)
{
    label->setText(text);
    label->setVisible(!text.isEmpty());
}

} // namespace

SettingsDialog::SettingsDialog(const Config& config, db::Repository& repo, ShortcutSupport shortcut,
                               EncryptionSupport encryption, QWidget* parent, PasswordSupport passwords,
                               StartupSupport startup, TranslationSupport translation, SyncSupport sync)
    : QDialog(parent)
    , m_config(config)
    , m_repo(repo)
    , m_hotkey(config.hotkey)
    , m_theme(new QComboBox(this))
    , m_copies(new QSpinBox(this))
    , m_kept(new QSpinBox(this))
    , m_images(new QSpinBox(this))
    , m_ocrLanguages(new QLineEdit(this))
    , m_indexPictures(new QCheckBox(tr("Search inside pictures"), this))
    , m_keepFormatting(new QCheckBox(tr("Keep formatting of copied text"), this))
    , m_ignoreWhileGaming(new QCheckBox(tr("Don't record copies while a game is running"), this))
    , m_debugLog(new QCheckBox(tr("Write a diagnostic log (for troubleshooting)"), this))
    , m_lines(new QSpinBox(this))
    , m_favorites(new QSpinBox(this))
    , m_position(new QComboBox(this))
    , m_startFocus(new QComboBox(this))
    , m_encrypt(new QCheckBox(tr("Encrypt the history on disk"), this))
    , m_startupSupport(std::move(startup))
    , m_startup(new QCheckBox(tr("Start ClipItTo when I sign in"), this))
    , m_paste(new QCheckBox(tr("Paste it into the window I came from"), this))
    , m_latest(new QCheckBox(tr("Make it the latest copy in the history"), this))
    , m_quickPaste(new QCheckBox(tr("Paste the numbered copies with the number keys"), this))
    , m_quickPasteKey(new QComboBox(this))
    , m_quickPasteCount(new QSpinBox(this))
    , m_quickPasteFrom(new QComboBox(this))
    , m_pasteKeys(new QComboBox(this))
    , m_pasteKeysPerApp(new QCheckBox(tr("Choose the paste keys by the program (Ctrl+Shift+V in terminals)"), this))
    , m_ignoreCase(new QCheckBox(tr("Ignore letter case (ABC = abc)"), this))
    , m_detectSecrets(new QCheckBox(tr("Keep copies that look like secrets as password copies"), this))
    , m_detectPasswords(new QCheckBox(tr("Keep copies that look like generated passwords as password copies"), this))
    , m_passwordsPerNote(new QCheckBox(tr("Keep the same password separately when its note differs"), this))
    , m_tabs(new QTabWidget(this))
    , m_buttons(new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this))
    , m_shortcut(new ShortcutEdit(this))
    , m_shortcutStatus(new QLabel(this))
    , m_shortcutInfo(makeInfoButton(this))
    , m_encryptionInfo(makeInfoButton(this))
    , m_encryptionStatus(new QLabel(this))
    , m_version(new QLabel(this))
    , m_groups(new QTreeWidget(this))
    , m_subGroupButton(new QPushButton(tr("New sub-group…"), this))
    , m_renameButton(new QPushButton(tr("Rename or move…"), this))
    , m_deleteButton(new QPushButton(tr("Delete"), this))
    , m_upButton(new QPushButton(tr("Move up"), this))
    , m_downButton(new QPushButton(tr("Move down"), this))
    , m_passwordSupport(std::move(passwords))
    , m_keepPasswords(new QCheckBox(tr("Keep copies marked by password managers, encrypted"), this))
    , m_passwordsInGroup(new QCheckBox(tr("Put new password copies in the \"Passwords\" group"), this))
    , m_passwordsInRecent(new QCheckBox(tr("Show passwords entries in Recent"), this))
    , m_askNote(new QCheckBox(tr("After copying a password, ask for a name"), this))
    , m_lockOnScreenLock(new QCheckBox(tr("Lock the passwords when the screen locks or the PC sleeps"), this))
    , m_unlockMinutes(new QSpinBox(this))
    , m_clearSeconds(new QSpinBox(this))
    , m_pasteOnceClearSeconds(new QSpinBox(this))
    , m_hello(new QCheckBox(tr("Unlock with Windows Hello too"), this))
    , m_keyword(new QLineEdit(this))
    , m_masterStatus(new QLabel(this))
    , m_setMaster(new QPushButton(this))
    , m_removeMaster(new QPushButton(tr("Remove…"), this))
    , m_resetMaster(new QPushButton(tr("Forgot it…"), this))
    , m_useOpen(new QPushButton(tr("Use without one…"), this))
    , m_openWarning(new QLabel(this))
    , m_backupCopies(new QCheckBox(tr("Copies, groups and passwords"), this))
    , m_backupSettings(new QCheckBox(tr("Settings"), this))
    , m_export(new QPushButton(tr("Export…"), this))
    , m_import(new QPushButton(tr("Import…"), this))
    , m_textPrompt(defaultTextPrompt())
    , m_confirm(defaultConfirmPrompt())
    , m_notify([](QWidget* p, const QString& message) { QMessageBox::warning(p, QStringLiteral("ClipItTo"), message); })
    , m_inform([](QWidget* p, const QString& message) { QMessageBox::information(p, QStringLiteral("ClipItTo"), message); })
    , m_passwordPrompt(defaultPasswordPrompt())
    , m_masterPrompt(defaultMasterPasswordPrompt())
{
    m_syncSupport = std::move(sync);
    m_syncPrompt = defaultSyncPassphrasePrompt();
    m_folderPrompt = [](QWidget* parent, const QString& current) {
        return QFileDialog::getExistingDirectory(parent, tr("Sync folder"), current);
    };
    setWindowTitle(tr("ClipItTo Settings"));
    setMinimumWidth(480); // the height follows the contents (see the end)

    // --- General -----------------------------------------------------------------------
    // The old General tab was one long form. It is now three pages (General, History & storage, Popup & pasting),
    // each made of titled sections, so the search can say where a setting lives.
    auto* general = new QWidget(this);
    auto* generalBox = new QVBoxLayout(general);
    auto* storage = new QWidget(this);
    auto* storageBox = new QVBoxLayout(storage);
    auto* popupPage = new QWidget(this);
    auto* popupBox = new QVBoxLayout(popupPage);
    const auto section = [this](QVBoxLayout* page, const QString& title) {
        auto* box = new QGroupBox(title, this);
        auto* sectionForm = new QFormLayout(box);
        page->addWidget(box);
        return std::pair<QGroupBox*, QFormLayout*>(box, sectionForm);
    };
    auto* const appearanceForm = section(generalBox, tr("Look and start")).second;
    auto* const helpForm = section(generalBox, tr("Help and support")).second;
    auto* const aiForm = section(generalBox, tr("AI tools and scripts")).second;
    const auto updatesSection = section(generalBox, tr("Updates"));
    m_updatesGroup = updatesSection.first;
    auto* const updatesForm = updatesSection.second;
    auto* const keptForm = section(storageBox, tr("What is kept")).second;
    auto* const picturesForm = section(storageBox, tr("Pictures")).second;
    auto* const privacyForm = section(storageBox, tr("Privacy")).second;
    auto* const popupForm = section(popupBox, tr("The popup")).second;
    auto* const pasteForm = section(popupBox, tr("Pasting")).second;
    generalBox->addStretch(1);
    storageBox->addStretch(1);
    popupBox->addStretch(1);

    m_theme->addItem(tr("Same as the system"), int(Theme::System));
    m_theme->addItem(tr("Light"), int(Theme::Light));
    m_theme->addItem(tr("Dark"), int(Theme::Dark));
    m_theme->setCurrentIndex(m_theme->findData(int(config.theme)));
    appearanceForm->addRow(tr("Theme:"), m_theme);
    m_copySound = new QCheckBox(tr("Play a sound when something is copied"), this);
    m_copySound->setObjectName(QStringLiteral("copySoundBox"));
    m_copySound->setChecked(config.copySound);
    m_copySound->setToolTip(QStringLiteral("<p>%1</p>").arg(tr("A short knock sound each time ClipItTo receives a copy. Off by default.")));
    appearanceForm->addRow(QString(), m_copySound);
    m_restoreClipboard = new QCheckBox(tr("After a restart, put the latest copy back on the clipboard"), this);
    m_restoreClipboard->setObjectName(QStringLiteral("restoreClipboardBox"));
    m_restoreClipboard->setChecked(config.restoreClipboard);
    m_restoreClipboard->setToolTip(QStringLiteral("<p>%1</p>").arg(
        tr("When ClipItTo starts and the clipboard is empty, as it is after the computer restarted, the latest copy "
           "goes back on it, so Ctrl+V pastes it at once. What is on the clipboard is never replaced. Never a password, a "
           "Paste once copy or a snippet. Windows only for now.")));
    appearanceForm->addRow(QString(), m_restoreClipboard);

    m_copies->setRange(1, 500);
    m_copies->setValue(config.recentCount);
    m_copies->setToolTip(tr("How many recent copies the popup lists when the search box is empty (1-500). "
                            "Searching looks through the whole history, unless you turn that off on the Search page."));
    popupForm->addRow(tr("Copies listed:"), m_copies);
    m_scroll = new QSpinBox(this);
    m_scroll->setObjectName(QStringLiteral("scrollCountBox"));
    m_scroll->setRange(1, 2000);
    m_scroll->setValue(config.scrollCount);
    m_scroll->setToolTip(tr("Scrolling down to the end of the list loads older copies, up to this many recent copies in all "
                            "(1-2,000). The same number as Copies listed, or less: nothing more is loaded."));
    popupForm->addRow(tr("Scrolling loads up to:"), m_scroll);

    m_kept->setRange(10, 1'000'000);
    m_kept->setGroupSeparatorShown(true);
    m_kept->setValue(config.maxHistory);
    m_kept->setToolTip(tr("How many copies the history keeps before the oldest are deleted (10-1,000,000). "
                          "Pinned, starred and grouped copies are always kept and don't count."));
    keptForm->addRow(tr("Copies kept in history:"), m_kept);
    m_ignoreCase->setChecked(config.ignoreCase);
    m_ignoreCase->setToolTip(tr("Texts that differ only in capital letters are one copy. The wording you copied "
                                "last is the one kept; turning this on merges the copies already there."));
    keptForm->addRow(QString(), m_ignoreCase);

    m_images->setRange(0, 100'000);
    m_images->setGroupSeparatorShown(true);
    m_images->setSpecialValueText(tr("Don't record pictures")); // shown for 0
    m_images->setValue(config.maxImages);
    m_images->setToolTip(tr("How many copied pictures the history keeps, apart from text copies (0-100,000; 0 "
                            "records no pictures). Pinned, starred and grouped pictures are always kept. "
                            "Pictures larger than %1 MB are not recorded.")
                             .arg(config.maxImageBytes / (1024 * 1024)));
    keptForm->addRow(tr("Pictures kept in history:"), m_images);

    m_ocrLanguages->setText(config.ocrLanguages);
    m_ocrLanguages->setPlaceholderText(tr("automatic"));
    m_ocrLanguages->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[A-Za-z0-9_,+ -]{0,64}")), m_ocrLanguages));
    m_ocrLanguages->setToolTip(QStringLiteral("<p>%1</p>")
                                   .arg(tr("Languages that \"Paste text from picture\" reads, like <b>en, he</b> "
                                           "(empty: automatic). Windows reads the languages installed for your account "
                                           "(Settings › Time & language) and uses the first of these it has; macOS "
                                           "detects the language by itself when this is empty; on Linux it is English "
                                           "plus your locale's language, and the language data has to be installed "
                                           "(for Hebrew: tesseract-ocr-heb).")));
    picturesForm->addRow(tr("Read pictures in:"), m_ocrLanguages);
    m_indexPictures->setChecked(config.indexPictures);
    m_indexPictures->setToolTip(QStringLiteral("<p>%1</p>")
                                    .arg(tr("Read the text in every copied picture (on this computer, in the background) "
                                            "and keep it with the picture, so typing a word finds the screenshot that "
                                            "shows it. Turning this off deletes the text that was read; the pictures "
                                            "stay. It is stored in the history file, so it is encrypted with it.")));
    picturesForm->addRow(QString(), m_indexPictures);
    m_keepFormatting->setChecked(config.keepFormatting);
    m_keepFormatting->setToolTip(QStringLiteral("<p>%1</p>")
                                     .arg(tr("When a copy has formatting (bold, links, lists, tables…), also keep its "
                                             "formatted version, so Shift+Enter › <b>With formatting</b> pastes it "
                                             "as it was. Plain text stays the default. Turning this off deletes the "
                                             "formatted versions kept so far; the text stays. They are stored in the "
                                             "history file, so they are encrypted with it. Copies marked by a "
                                             "password manager never keep any.")));
    keptForm->addRow(QString(), m_keepFormatting);
    m_ignoreWhileGaming->setChecked(config.ignoreWhileGaming);
#ifdef Q_OS_WIN
    m_ignoreWhileGaming->setToolTip(QStringLiteral("<p>%1</p>")
                                        .arg(tr("While a game is running, copies are not added to the history: a full-screen "
                                                "Direct3D game, or a game that zNiM reports. Passwords and pasting from "
                                                "the history keep working. The tray icon's tooltip says when this is the case.")));
#else
    m_ignoreWhileGaming->setText(tr("Don't record copies while a game is running (Windows only)"));
    m_ignoreWhileGaming->setEnabled(false);
    m_ignoreWhileGaming->setToolTip(
        QStringLiteral("<p>%1</p>").arg(tr("ClipItTo can tell that a game is running on Windows only; here every copy is recorded.")));
#endif
    keptForm->addRow(QString(), m_ignoreWhileGaming);
    m_debugLog->setChecked(config.debugLog);
    m_debugLog->setToolTip(
        QStringLiteral("<p>%1</p><p>%2</p>")
            .arg(tr("When something does not work (a missing name box, a copy that was not kept), turn this on, repeat it, and "
                    "send the file. ClipItTo writes what it does, with the time, to <b>%1</b> (and an older part next to it). "
                    "Turning this off stops the log and deletes the files; quitting ClipItTo leaves them.")
                     .arg(QDir::toNativeSeparators(paths::debugLogFile()).toHtmlEscaped()),
                 tr("It does not contain what you copied (text, pictures, passwords, notes, group names). It does contain file "
                    "paths (with your user name), error messages and the times things happened, also when a password was copied, "
                    "so look at it before you send it.")));
    helpForm->addRow(QString(), m_debugLog);
    m_logPath = paths::debugLogFile();
    m_logButton = new QPushButton(tr("View the log…"), this);
    m_logButton->setObjectName(QStringLiteral("logButton"));
    m_logButton->setToolTip(QStringLiteral("<p>%1</p>")
                                .arg(tr("Shows the diagnostic log in a window, with a filter and a button that copies it. It is "
                                        "empty until the log is turned on.")));
    connect(m_logButton, &QPushButton::clicked, this, &SettingsDialog::openLog);
    helpForm->addRow(QString(), m_logButton);
    m_aiAccess = new QCheckBox(tr("Let AI tools and scripts use ClipItTo"), this);
    m_aiAccess->setObjectName(QStringLiteral("aiAccessBox"));
    m_aiAccess->setChecked(config.aiAccess);
    m_aiAccess->setToolTip(
        QStringLiteral("<p>%1</p><p>%2</p><p>%3</p>")
            .arg(tr("An AI tool or a script on this computer can then list, search, read and copy your copies with the "
                    "<code>clipitto</code> command. Off by default."),
                 tr("Passwords stay off limits: password copies, Paste once copies and copies that look like a key or a "
                    "password are never listed, read or copied for it. It can only ask you for a password and say where it "
                    "wants it; you paste it yourself, if that is the right place."),
                 tr("What an AI tool reads, it may send to the company that runs it. Turn this on only for tools you "
                    "trust with what you copy.")));
    aiForm->addRow(QString(), m_aiAccess);
    m_aiGuideButton = new QPushButton(tr("Create the AI guide file…"), this);
    m_aiGuideButton->setObjectName(QStringLiteral("aiGuideButton"));
    m_aiGuideButton->setToolTip(QStringLiteral("<p>%1</p>")
                                    .arg(tr("Saves a Markdown file that tells an AI tool how to work with ClipItTo: the commands "
                                            "and the rules, passwords included. Give the file to the tool, or put it where the "
                                            "tool reads its instructions. <code>clipitto --ai-guide</code> prints the same text.")));
    connect(m_aiGuideButton, &QPushButton::clicked, this, &SettingsDialog::saveAiGuide);
    aiForm->addRow(QString(), m_aiGuideButton);
    m_selfTestButton = new QPushButton(tr("Check this installation…"), this);
    m_selfTestButton->setObjectName(QStringLiteral("selfTestButton"));
    m_selfTestButton->setToolTip(QStringLiteral("<p>%1</p>")
                                     .arg(tr("When something does not work, this tells you what works and what does not: whether "
                                             "copies are seen, the shortcut is registered, the keyring answers, paste works, and "
                                             "more, each with what to do. It puts a short test text on the clipboard. The "
                                             "report never contains what you copied.")));
    m_selfTestButton->setEnabled(false); // until the daemon gives it the checks (setSelfTest)
    connect(m_selfTestButton, &QPushButton::clicked, this, &SettingsDialog::openSelfTest);
    helpForm->addRow(QString(), m_selfTestButton);
    m_phoneButton = new QPushButton(tr("Receive from phone…"), this);
    m_phoneButton->setObjectName(QStringLiteral("phoneButton"));
    m_phoneButton->setToolTip(QStringLiteral("<p>%1</p>")
                                  .arg(tr("Send a picture or text from your phone to this computer over your home network: a window "
                                          "shows a QR code for the phone, and the text in each picture you send is added to your "
                                          "history. It works for 5 minutes, only on the local network, and the program listens "
                                          "only while that window is open. Nothing goes over the internet.")));
    m_phoneButton->setEnabled(false); // until the daemon gives it the window (setPhone)
    connect(m_phoneButton, &QPushButton::clicked, this, [this] {
        if (m_phone.open) {
            m_phone.open(this);
        }
    });
    helpForm->addRow(QString(), m_phoneButton);
    m_openUrl = [](const QUrl& url) { QDesktopServices::openUrl(url); };
    m_copyText = [](const QString& text) { QGuiApplication::clipboard()->setText(text); };
    m_supportButton = new QPushButton(tr("Donate…"), this);
    m_supportButton->setObjectName(QStringLiteral("supportButton"));
    m_supportButton->setToolTip(QStringLiteral("<p>%1</p>")
                                    .arg(tr("ClipItTo is free. If you want to support it, this opens a web page in your "
                                            "browser. Donating is optional. ClipItTo itself makes no connection.")));
    if (std::size(kSupportLinks) == 1) {
        const QUrl url(QString::fromLatin1(kSupportLinks[0].url));
        connect(m_supportButton, &QPushButton::clicked, this, [this, url] {
            if (m_openUrl) {
                m_openUrl(url);
            }
            // A browser may take long, or none may be set up: the address is shown either way.
            QToolTip::showText(m_supportButton->mapToGlobal(QPoint(0, m_supportButton->height())),
                               tr("Opening %1 in your browser").arg(url.toString()), m_supportButton, QRect(), 4000);
        });
    } else {
        auto* menu = new QMenu(m_supportButton);
        for (const SupportLink& link : kSupportLinks) {
            const QUrl url(QString::fromLatin1(link.url));
            menu->addAction(tr(link.label), this, [this, url] {
                if (m_openUrl) {
                    m_openUrl(url);
                }
            });
        }
        m_supportButton->setMenu(menu);
    }
    helpForm->insertRow(0, QString(), m_supportButton); // first: easy to find
    // Contact support: the mail program opens a new message to the support address; nothing is sent unless the user sends it.
    // The subject names the version and system, which the user sees and can change before sending.
    m_contactButton = new QPushButton(tr("Contact support…"), this);
    m_contactButton->setObjectName(QStringLiteral("contactButton"));
    m_contactButton->setToolTip(QStringLiteral("<p>%1</p>")
                                    .arg(tr("Opens a new e-mail to %1 in your mail program, with the ClipItTo version and your "
                                            "system in the subject. Nothing is sent until you send it yourself; ClipItTo adds "
                                            "no copies, settings or logs. To include the diagnostic log, attach it yourself.")
                                             .arg(QString::fromLatin1(kSupportEmail))));
    connect(m_contactButton, &QPushButton::clicked, this, [this] {
        if (m_openUrl) {
            m_openUrl(supportMailUrl());
        }
        // No mail program set up shows nothing at all: the address is also on the clipboard, and a short note says so.
        if (m_copyText) {
            m_copyText(QString::fromLatin1(kSupportEmail));
            m_contactNote = tr("%1 copied to the clipboard").arg(QString::fromLatin1(kSupportEmail));
            QToolTip::showText(m_contactButton->mapToGlobal(QPoint(0, m_contactButton->height())), m_contactNote,
                               m_contactButton, QRect(), 3000);
        }
    });
    helpForm->insertRow(1, QString(), m_contactButton);
    m_updateButton = new QPushButton(tr("Check for updates…"), this);
    m_updateButton->setObjectName(QStringLiteral("updateButton"));
    m_updateButton->setToolTip(QStringLiteral("<p>%1</p>")
                                   .arg(tr("Asks cohenzco.com whether a newer version of ClipItTo exists, when you click this and "
                                           "not otherwise. It sends the version number and your system (Windows, Linux or macOS); "
                                           "the server also sees your IP address, as any web server does. Nothing is downloaded "
                                           "or installed: if there is a newer version you can open its download page.")));
    m_updateButton->setEnabled(false); // until the daemon gives it the check (setUpdates)
    connect(m_updateButton, &QPushButton::clicked, this, [this] {
        if (m_updates.check) {
            m_updates.check(this);
        }
    });
    updatesForm->addRow(QString(), m_updateButton);
    m_updateAuto = new QCheckBox(tr("Look for a new version when ClipItTo starts (once a day at most)"), this);
    m_updateAuto->setObjectName(QStringLiteral("updateAutoBox"));
    m_updateAuto->setChecked(config.updateCheckAuto);
    m_updateAuto->setToolTip(QStringLiteral("<p>%1</p>")
                                 .arg(tr("Off by default: ClipItTo then connects to the internet only when you click Check for "
                                         "updates. When on, it asks cohenzco.com once a day when it starts (the version number "
                                         "and your system are sent; the server sees your IP address) and says something only "
                                         "if a newer version exists.")));
    updatesForm->addRow(QString(), m_updateAuto);
    // Keyboard layouts that Paste as… can convert text to and from (text typed with the wrong layout).
    m_layoutsSetting = config.keyboardLayouts;
    const QStringList chosenLayouts = texttransform::enabledLayouts(config.keyboardLayouts, QLocale::system().bcp47Name());
    auto* layoutRow = new QHBoxLayout;
    for (const texttransform::Layout& layout : texttransform::layouts()) {
        auto* box = new QCheckBox(texttransform::layoutName(layout.id), this);
        box->setProperty("layout", layout.id);
        box->setChecked(chosenLayouts.contains(layout.id));
        m_layoutBoxes.append(box);
        layoutRow->addWidget(box);
    }
    layoutRow->addStretch(1);
    auto* layoutWidget = new QWidget(this);
    layoutWidget->setLayout(layoutRow);
    layoutRow->setContentsMargins(0, 0, 0, 0);
    layoutWidget->setToolTip(QStringLiteral("<p>%1</p>")
                                 .arg(tr("Paste as… (Shift+Enter) can fix text that was typed with the wrong keyboard "
                                         "layout: copy <b>xccv</b> and paste it as the Hebrew keyboard, <b>סבבה</b>. "
                                         "Tick the languages you type in. With one, the menu offers the opposite of the "
                                         "text's language (English ⇄ that language); with several it offers a submenu "
                                         "of them. Empty: the language of your system.")));
    pasteForm->addRow(tr("Keyboard layouts for Paste as…:"), layoutWidget);

    m_lines->setRange(1, 10);
    m_lines->setValue(config.previewLines);
    m_lines->setToolTip(tr("1 squeezes each copy onto one line; more shows its first lines"));
    popupForm->addRow(tr("Preview lines per copy:"), m_lines);

    m_favorites->setRange(1, 20);
    m_favorites->setValue(config.favoritesLimit);
    m_favorites->setToolTip(tr("Starred copies that are in no group are kept in Favorites, up to this many. "
                               "A group holds up to 10 starred copies, listed first."));
    popupForm->addRow(tr("Favorites limit:"), m_favorites);

    m_paste->setChecked(config.pasteOnEnter);
    m_paste->setToolTip(tr("Off: choosing a copy only puts it on the clipboard. On GNOME Wayland, "
                           "pasting needs the ClipItTo GNOME Shell extension."));
    pasteForm->addRow(tr("After choosing a copy:"), m_paste);
    m_latest->setChecked(config.latestAfterPaste);
    m_latest->setToolTip(tr("As if you had copied it again. Off: it keeps its place in Recent."));
    pasteForm->addRow(QString(), m_latest);

    // Quick paste: a small number beside the first copies, and one press that pastes by it.
    m_quickPaste->setChecked(config.quickPaste);
    m_quickPaste->setToolTip(tr("While the popup is open, a small number stands beside the first copies, and holding the keys "
                                "below with that number pastes the copy at once. The history keeps its order: copy 3 "
                                "is still copy 3 afterwards. During a search the results get the numbers."));
    pasteForm->addRow(tr("Quick paste:"), m_quickPaste);
    m_quickPasteKey->addItem(platformKeys(tr("Ctrl+1 … 9")), int(QuickPasteKey::Ctrl));
    m_quickPasteKey->addItem(platformKeys(tr("Alt+1 … 9")), int(QuickPasteKey::Alt));
    m_quickPasteKey->addItem(platformKeys(tr("Ctrl+Alt+1 … 9")), int(QuickPasteKey::CtrlAlt));
    m_quickPasteKey->setCurrentIndex(m_quickPasteKey->findData(int(config.quickPasteKey)));
    m_quickPasteKey->setToolTip(tr("The keys held together with the number. They work while the popup is open."));
    pasteForm->addRow(tr("Quick paste shortcut:"), m_quickPasteKey);
    m_quickPasteCount->setRange(1, 9);
    m_quickPasteCount->setValue(config.quickPasteCount);
    m_quickPasteCount->setToolTip(tr("How many copies get a number, 1 to 9"));
    pasteForm->addRow(tr("Copies with a number:"), m_quickPasteCount);
    m_quickPasteFrom->addItem(tr("Latest copies"), int(QuickPasteFrom::Latest));
    m_quickPasteFrom->addItem(tr("Pinned copies"), int(QuickPasteFrom::Pinned));
    m_quickPasteFrom->addItem(tr("Starred copies"), int(QuickPasteFrom::Starred));
    m_quickPasteFrom->setCurrentIndex(m_quickPasteFrom->findData(int(config.quickPasteFrom)));
    m_quickPasteFrom->setToolTip(tr("Which copies get the numbers. Starred: Favorites first, then the starred copies in "
                                    "your groups; the popup opens those groups so the numbers can be seen."));
    pasteForm->addRow(tr("Number the:"), m_quickPasteFrom);
    const auto enableQuickPaste = [this](bool on) {
        m_quickPasteKey->setEnabled(on);
        m_quickPasteCount->setEnabled(on);
        m_quickPasteFrom->setEnabled(on);
    };
    enableQuickPaste(config.quickPaste);
    connect(m_quickPaste, &QCheckBox::toggled, this, enableQuickPaste);

    // The global paste keys: for every program no rule names, and for all of them where the program cannot be told.
    m_pasteKeys->addItem(tr("Ctrl+V"), int(PasteKeys::CtrlV));
    m_pasteKeys->addItem(tr("Ctrl+Shift+V"), int(PasteKeys::CtrlShiftV));
    m_pasteKeys->addItem(tr("Shift+Insert"), int(PasteKeys::ShiftInsert));
    m_pasteKeys->setCurrentIndex(m_pasteKeys->findData(int(config.pasteKeys)));
    m_pasteKeys->setToolTip(
        tr("The keys ClipItTo types to paste into every program that no rule below names. Where ClipItTo cannot tell "
           "which program you came from (KDE and wlroots Wayland), this is used for every program: choose "
           "Ctrl+Shift+V there if you paste into a terminal. Per-program rules and the built-in terminals come first "
           "where the program is known."));
    pasteForm->addRow(tr("Paste keys:"), m_pasteKeys);

    // Paste keys per program (roadmap 8): terminals do not paste with Ctrl+V.
    m_pasteKeysPerApp->setChecked(config.pasteKeysPerApp);
    m_pasteKeysPerApp->setToolTip(
        tr("ClipItTo types the paste keys into the program you came from. Well-known terminals get Ctrl+Shift+V "
           "(Shift+Insert in Windows consoles); every other program gets the Paste keys chosen above "
           "(Ctrl+V unless you changed it). Your own rules below come first."));
    pasteForm->addRow(QString(), m_pasteKeysPerApp);
    m_pasteKeysPanel = new QWidget(this);
    auto* pasteKeysOuter = new QVBoxLayout(m_pasteKeysPanel);
    pasteKeysOuter->setContentsMargins(0, 0, 0, 0);
    auto* pasteKeysIntro = new QLabel(
        tr("Your own rules, tried before the built-in terminals. The program is its executable name (Windows), "
           "window class (X11) or app id; letter case does not matter, <b>*</b> matches any text. "
           "<b>Works on:</b> Windows, X11 and GNOME Wayland with the ClipItTo extension (log out and back in once "
           "after updating it). <b>Does not work on:</b> macOS (always ⌘V) and other Wayland desktops: there "
           "the Paste keys chosen above are used for every program."),
        m_pasteKeysPanel);
    pasteKeysIntro->setWordWrap(true);
    pasteKeysIntro->setTextFormat(Qt::RichText);
    pasteKeysOuter->addWidget(pasteKeysIntro);
    m_pasteKeysLayout = new QVBoxLayout;
    pasteKeysOuter->addLayout(m_pasteKeysLayout);
    m_addPasteKeys = new QPushButton(tr("Add a program"), m_pasteKeysPanel);
    m_addPasteKeys->setAutoDefault(false);
    m_addPasteKeys->setToolTip(tr("Up to %1 programs").arg(pastekeys::kMaxRules));
    connect(m_addPasteKeys, &QPushButton::clicked, this, [this] {
        addPasteKeysRow(PasteKeyRule());
        refreshPasteKeys();
    });
    auto* pasteKeysAdd = new QHBoxLayout;
    pasteKeysAdd->addWidget(m_addPasteKeys);
    pasteKeysAdd->addStretch(1);
    pasteKeysOuter->addLayout(pasteKeysAdd);
    m_pasteKeysError = new QLabel(m_pasteKeysPanel);
    m_pasteKeysError->setWordWrap(true);
    m_pasteKeysError->setStyleSheet(QStringLiteral("color: #c0392b;"));
    m_pasteKeysError->hide();
    pasteKeysOuter->addWidget(m_pasteKeysError);
    for (const PasteKeyRule& rule : config.pasteKeysApps) {
        addPasteKeysRow(rule);
    }
    m_pasteKeysPanel->setEnabled(config.pasteKeysPerApp);
    connect(m_pasteKeysPerApp, &QCheckBox::toggled, m_pasteKeysPanel, &QWidget::setEnabled);
    connect(m_pasteKeysPerApp, &QCheckBox::toggled, this, [this] { updateOkButton(); });
    m_pasteKeysWindow = addRulesWindow(pasteForm, tr("Programs:"), tr("Paste keys per program"), m_pasteKeysPanel,
                                       tr("Edit programs…"));
    m_pasteKeysWindow.button->setEnabled(config.pasteKeysPerApp);
    connect(m_pasteKeysPerApp, &QCheckBox::toggled, m_pasteKeysWindow.button, &QWidget::setEnabled);
    refreshPasteKeys();

    m_position->addItem(tr("Near the mouse pointer"), int(PopupPosition::Cursor));
    m_position->addItem(tr("Center of the screen"), int(PopupPosition::Center));
    m_position->addItem(tr("Top left corner"), int(PopupPosition::TopLeft));
    m_position->addItem(tr("Top right corner"), int(PopupPosition::TopRight));
    m_position->addItem(tr("Bottom left corner"), int(PopupPosition::BottomLeft));
    m_position->addItem(tr("Bottom right corner"), int(PopupPosition::BottomRight));
    m_position->addItem(tr("Where it was last (drag it by its name)"), int(PopupPosition::Last));
    m_position->setCurrentIndex(m_position->findData(int(config.popupPosition)));
    m_position->setToolTip(tr("On Wayland desktops the desktop decides where the popup opens"));
    popupForm->addRow(tr("Open the popup:"), m_position);
    if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) {
        // A choice that silently does nothing is worse than none: say so where it is chosen.
        auto* waylandNote = new QLabel(tr("<b>Wayland:</b> applications cannot place their own windows, so on most "
                                          "desktops the desktop decides where the popup opens, whatever is chosen "
                                          "here. On GNOME the ClipItTo extension places it (log out and back in "
                                          "after an update). X11, Windows and macOS need nothing extra."),
                                       this);
        waylandNote->setWordWrap(true);
        waylandNote->setTextFormat(Qt::RichText);
        popupForm->addRow(QString(), waylandNote);
    }

    m_startFocus->addItem(tr("Pinned copies"), int(StartFocus::Pinned));
    m_startFocus->addItem(tr("Group copies"), int(StartFocus::Grouped));
    m_startFocus->addItem(tr("Unsaved history"), int(StartFocus::Unsaved));
    m_startFocus->setCurrentIndex(m_startFocus->findData(int(config.startFocus)));
    m_startFocus->setToolTip(tr("Where the selection starts when the popup opens and after each search: on the "
                                "first copy of that kind (the first copy when there is none). Unsaved history: "
                                "the top of Recent, saved or not."));
    popupForm->addRow(tr("Start on:"), m_startFocus);

    auto* shortcutRow = new QHBoxLayout;
    m_shortcut->setKeySequence(sequenceFor(config.hotkey));
    auto* resetShortcut = new QPushButton(tr("Default"), this);
    resetShortcut->setToolTip(kDefaultHotkey);
    shortcutRow->addWidget(m_shortcut, 1);
#ifdef Q_OS_WIN
    m_shortcutWin = makeWinKeyButton(config.hotkey);
    m_shortcutWin->setObjectName(QStringLiteral("shortcutWinKey"));
    shortcutRow->addWidget(m_shortcutWin);
#endif
    shortcutRow->addWidget(resetShortcut);
    shortcutRow->addWidget(m_shortcutInfo);
    auto* shortcutLabel = new QLabel(tr("Shortcut:"), this);
    shortcutLabel->setBuddy(m_shortcut);
    appearanceForm->addRow(shortcutLabel, shortcutRow);
    setInfo(m_shortcutInfo, shortcut.note.toHtmlEscaped());
    m_shortcutInfo->setVisible(!shortcut.note.isEmpty());
    m_shortcutStatus->setWordWrap(true);
    m_shortcutStatus->setEnabled(false); // dim
    // Shown only when it matters: why the field can't be changed here; later, feedback on
    // a newly typed shortcut.
    setNote(m_shortcutStatus, shortcut.editable ? QString() : shortcut.note);
    appearanceForm->addRow(QString(), m_shortcutStatus);
    auto* searchKeys = new QLabel(QStringLiteral("<a href=\"search\">%1</a>").arg(tr("Search shortcuts…")), this);
    searchKeys->setObjectName(QStringLiteral("searchShortcutsLink"));
    searchKeys->setTextInteractionFlags(Qt::TextBrowserInteraction); // the keyboard too
    connect(searchKeys, &QLabel::linkActivated, this, [this] { showPage(pageIndex(tr("Search"))); });
    appearanceForm->addRow(QString(), searchKeys);
    if (!shortcut.editable) {
        m_shortcut->setEnabled(false);
        resetShortcut->setEnabled(false);
        if (m_shortcutWin) {
            m_shortcutWin->setEnabled(false);
        }
    }
    connect(m_shortcut, &QKeySequenceEdit::keySequenceChanged, this, &SettingsDialog::onShortcutEdited);
    if (m_shortcutWin) {
        connect(m_shortcutWin, &QToolButton::toggled, this, [this](bool on) {
            const QString next = withWinKey(m_hotkey, on);
            if (next.isEmpty()) {
                if (!on) {
                    // Win+V without Win is a bare key: the button stays off, so the next shortcut pressed is recorded without Win.
                    setNote(m_shortcutStatus, tr("Now press the new shortcut in the box. Keeping %1 until then.").arg(m_hotkey));
                    return;
                }
                QSignalBlocker block(m_shortcutWin);
                m_shortcutWin->setChecked(!on);
                setNote(m_shortcutStatus, tr("The shortcut needs Ctrl, Alt, Shift or Win. Keeping %1.").arg(m_hotkey));
                return;
            }
            m_shortcut->setKeySequence(sequenceFor(next)); // checked by onShortcutEdited (e.g. against the panic key)
        });
    }

    m_encrypt->setChecked(config.encryptHistory);
    auto* encryptRow = new QHBoxLayout;
    encryptRow->addWidget(m_encrypt);
    encryptRow->addWidget(m_encryptionInfo);
    encryptRow->addStretch(1);
    if (m_startupSupport.available) {
        QSignalBlocker block(m_startup);
        m_startup->setChecked(m_startupSupport.enabled);
        appearanceForm->addRow(tr("Startup:"), m_startup);
        connect(m_startup, &QCheckBox::toggled, this, [this](bool on) {
            QString error;
            if (!m_startupSupport.set || !m_startupSupport.set(on, &error)) {
                QSignalBlocker revert(m_startup);
                m_startup->setChecked(!on); // it didn't work: show what is true
                m_notify(this, tr("Could not change the startup setting: %1").arg(error));
            }
        });
    } else {
        m_startup->hide();
    }
    privacyForm->addRow(QString(), encryptRow);
    m_encryptionStatus->setWordWrap(true);
    setEncryptionSupport(encryption);
    privacyForm->addRow(QString(), m_encryptionStatus);
    connect(resetShortcut, &QPushButton::clicked, this, [this] {
        if (m_shortcutWin) {
            QSignalBlocker block(m_shortcutWin);
            m_shortcutWin->setChecked(hasWinKey(kDefaultHotkey)); // or the default would get the Win key added
        }
        m_shortcut->setKeySequence(sequenceFor(kDefaultHotkey));
    });

    // --- Groups ------------------------------------------------------------------------
    auto* groupsPage = new QWidget(this);
    auto* groupsLayout = new QVBoxLayout(groupsPage);
    m_groups->setColumnCount(3);
    m_groups->setHeaderLabels({tr("Group"), tr("Copies"), tr("Examples")});
    m_groups->header()->setStretchLastSection(false);
    m_groups->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_groups->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_groups->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    groupsLayout->addWidget(m_groups, 1);
    auto* buttons = new QHBoxLayout;
    auto* newButton = new QPushButton(tr("New group…"), this);
    for (QPushButton* b : {newButton, m_subGroupButton, m_renameButton, m_deleteButton}) {
        b->setAutoDefault(false);
        buttons->addWidget(b);
    }
    groupsLayout->addLayout(buttons);
    auto* order = new QHBoxLayout;
    for (QPushButton* b : {m_upButton, m_downButton}) {
        b->setAutoDefault(false);
        order->addWidget(b);
    }
    order->addStretch(1);
    groupsLayout->addLayout(order);
    auto* hint = new QLabel(platformKeys(tr("<b>Changes to groups are saved immediately.</b> A copy can be put in a "
                                            "group from the popup (Ctrl+G or right-click). Move up/down sets the order "
                                            "in the popup (Alt+↑/↓ there); Favorites always comes first.")),
                            this);
    hint->setWordWrap(true);
    groupsLayout->addWidget(hint);
    m_autoGroup = new QCheckBox(tr("File new copies in a matching group automatically"), this);
    m_autoGroup->setChecked(config.autoGroup);
    m_autoGroup->setToolTip(QStringLiteral("<p>%1</p>")
                                .arg(tr("ClipItTo learns from the copies you put in your groups (words, a link's site, a "
                                        "path's folder, a command's first word) and files a new copy in the group it "
                                        "matches best, marked <b>auto</b>. It never makes a group, and a copy with no "
                                        "clear match stays in Recent. Moving an auto-filed copy elsewhere, or taking it "
                                        "out of its group, teaches it the other way. Never for passwords or pictures. "
                                        "Everything learned stays in the history file (encrypted with it when history encryption is on). Turning this "
                                        "off keeps the copies already filed.")));
    m_forgetLearned = new QPushButton(tr("Forget what was learned"), this);
    m_forgetLearned->setAutoDefault(false);
    auto* autoRow = new QHBoxLayout;
    autoRow->addWidget(m_autoGroup, 1);
    autoRow->addWidget(m_forgetLearned);
    groupsLayout->addLayout(autoRow);
    connect(m_forgetLearned, &QPushButton::clicked, this, [this] {
        if (!m_confirm(this, tr("Forget everything learned from your groups? Copies already filed stay where they are."))) {
            return;
        }
        try {
            m_repo.forgetAutoLearned();
        } catch (const db::DbError& e) {
            m_notify(this, QString::fromUtf8(e.what()));
        }
        reloadGroups(selectedGroup());
    });
    connect(newButton, &QPushButton::clicked, this, &SettingsDialog::newGroup);
    connect(m_subGroupButton, &QPushButton::clicked, this, &SettingsDialog::newSubGroup);
    connect(m_renameButton, &QPushButton::clicked, this, &SettingsDialog::renameSelectedGroup);
    connect(m_deleteButton, &QPushButton::clicked, this, &SettingsDialog::deleteSelectedGroup);
    connect(m_upButton, &QPushButton::clicked, this, [this] { moveSelectedGroup(-1); });
    connect(m_downButton, &QPushButton::clicked, this, [this] { moveSelectedGroup(1); });
    connect(m_groups, &QTreeWidget::itemDoubleClicked, this, [this] { renameSelectedGroup(); });
    connect(m_groups, &QTreeWidget::itemSelectionChanged, this, [this] {
        const bool any = !selectedGroup().isEmpty();
        for (QPushButton* b : {m_subGroupButton, m_renameButton, m_deleteButton}) {
            b->setEnabled(any);
        }
        // Only where there is a sibling to swap with.
        const QList<QTreeWidgetItem*> items = m_groups->selectedItems();
        QTreeWidgetItem* item = items.isEmpty() ? nullptr : items.first();
        const int row = item ? (item->parent() ? item->parent()->indexOfChild(item) : m_groups->indexOfTopLevelItem(item)) : -1;
        const int siblings = item ? (item->parent() ? item->parent()->childCount() : m_groups->topLevelItemCount()) : 0;
        m_upButton->setEnabled(row > 0);
        m_downButton->setEnabled(row >= 0 && row < siblings - 1);
    });
    reloadGroups();

    // --- Passwords ---------------------------------------------------------------------
    auto* passwordsPage = new QWidget(this);
    auto* passwordsForm = new QFormLayout(passwordsPage);
    auto* masterRow = new QHBoxLayout;
    masterRow->addWidget(m_masterStatus, 1);
    masterRow->addWidget(m_setMaster);
    masterRow->addWidget(m_removeMaster);
    masterRow->addWidget(m_resetMaster);
    masterRow->addWidget(m_useOpen);
    const QString hello = m_passwordSupport.helloName.isEmpty() ? tr("Windows Hello") : m_passwordSupport.helloName;
    m_hello->setText(tr("Unlock with %1 too").arg(hello));
    m_resetMaster->setToolTip(tr("Replace the master password after unlocking with %1. "
                                 "Your password copies are kept.").arg(hello));
    for (QPushButton* b : {m_setMaster, m_removeMaster, m_resetMaster, m_useOpen}) {
        b->setAutoDefault(false);
    }
    auto* masterInfo = makeInfoButton(this);
    setInfo(masterInfo, tr("Copies that password managers (KeePassXC, Bitwarden, KeePass, 1Password, ...) mark as "
                           "secret are kept encrypted once a master password is set, and shown as ●●●●. "
                           "Showing or pasting one asks for the master password. The master password "
                           "is never stored: if you forget it, the password copies can't be recovered "
                           "(remove it to start over). It protects them in the history file and from "
                           "others using your computer while they are locked; programs you run can still "
                           "read the clipboard when a password is copied.")
                            .toHtmlEscaped());
    masterRow->addWidget(masterInfo);
    passwordsForm->addRow(tr("Master password:"), masterRow);
    m_openWarning->setWordWrap(true);
    m_openWarning->setTextFormat(Qt::RichText);
    m_openWarning->setText(tr("<b style=\"color:#d03b3b\">Not secure.</b> Without a master password, password "
                              "copies are only hidden: anyone who can read your history file, or use your account, "
                              "can read them. Set a master password to protect them."));
    passwordsForm->addRow(QString(), m_openWarning);
    m_keepPasswords->setChecked(config.keepPasswords);
    passwordsForm->addRow(tr("Password copies:"), m_keepPasswords);
    m_passwordsInGroup->setChecked(config.passwordsInGroup);
    passwordsForm->addRow(QString(), m_passwordsInGroup);
    // Until the Passwords group exists its rule is the default: kept out of Recent.
    m_passwordsInRecent->setChecked(m_repo.groups().contains(PasswordKeeper::passwordsGroup()) &&
                                    !m_repo.groupHiddenFromRecent(PasswordKeeper::passwordsGroup()));
    // A paragraph makes Qt treat a tooltip as rich text, which wraps instead of one long line.
    m_passwordsInRecent->setToolTip(QStringLiteral("<p>%1</p>")
                                        .arg(tr("Password copies in the Passwords group also appear in the Recent list, "
                                                "shown as asterisks (●●●●●●●●), never as text. Off: they appear only in "
                                                "the group and in the password search (%1 or pw:).")
                                                 .arg(config.passwordSearchKeyword.toHtmlEscaped())));
    passwordsForm->addRow(QString(), m_passwordsInRecent);
    connect(m_passwordsInGroup, &QCheckBox::toggled, this, &SettingsDialog::updatePasswordDependents);
    m_detectSecrets->setChecked(config.detectSecrets);
    m_detectSecrets->setToolTip(QStringLiteral("<p>%1</p>")
                                    .arg(tr("A copy that looks like a private key, an API key or access token (AWS, "
                                            "GitHub, GitLab, Slack, Google, Stripe, Anthropic, OpenAI, npm, a JSON "
                                            "web token) or a card number is kept encrypted, like a password a "
                                            "password manager copied, instead of as plain text. It guesses from "
                                            "the shape of the text, so now and then it takes an ordinary copy "
                                            "(use \"Not a password\" in the right-click menu to undo that).")));
    passwordsForm->addRow(QString(), m_detectSecrets);
    m_detectPasswords->setChecked(config.detectPasswords);
    m_detectPasswords->setToolTip(QStringLiteral("<p>%1</p>")
                                      .arg(tr("A single-line copy of 8 to 64 characters without spaces that mixes at "
                                              "least three of lower case, upper case, digits and symbols (like a "
                                              "password a browser or a generator made) is kept encrypted, like a "
                                              "password a password manager copied. It is only a guess from the "
                                              "shape: some ordinary copies, such as an identifier or a code, will be "
                                              "taken too and shown as ●●●● until you use \"Not a password\" in the "
                                              "right-click menu. Off by default.")));
    passwordsForm->addRow(QString(), m_detectPasswords);

    // Own rules: extend the detection above (a copy that fits any rule is kept as a password copy too).
    m_rulesPanel = new QWidget(this);
    auto* rulesOuter = new QVBoxLayout(m_rulesPanel);
    rulesOuter->setContentsMargins(0, 0, 0, 0);
    auto* rulesIntro = new QLabel(tr("Your own rules: a single-line copy without spaces that fits any rule is also "
                                     "kept as a password copy. Counts are minimums (\"2 digits\" means at least 2)."),
                                  m_rulesPanel);
    rulesIntro->setWordWrap(true);
    rulesOuter->addWidget(rulesIntro);
    m_rulesLayout = new QVBoxLayout;
    rulesOuter->addLayout(m_rulesLayout);
    m_addRule = new QPushButton(tr("Add a rule"), m_rulesPanel);
    m_addRule->setToolTip(tr("Up to %1 rules").arg(passwordrules::kMaxRules));
    connect(m_addRule, &QPushButton::clicked, this, [this] {
        addRuleRow(PasswordRule());
        refreshRules();
    });
    auto* addRow = new QHBoxLayout;
    addRow->addWidget(m_addRule);
    addRow->addStretch(1);
    rulesOuter->addLayout(addRow);
    m_ruleError = new QLabel(m_rulesPanel);
    m_ruleError->setWordWrap(true);
    m_ruleError->setStyleSheet(QStringLiteral("color: #c0392b;"));
    m_ruleError->hide();
    rulesOuter->addWidget(m_ruleError);
    auto* tryRow = new QHBoxLayout;
    m_ruleTry = new QLineEdit(m_rulesPanel);
    m_ruleTry->setPlaceholderText(tr("Try it: type a sample to test against the rules"));
    m_ruleTry->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    connect(this, &QDialog::finished, m_ruleTry, &QLineEdit::clear);
    m_ruleTry->setMaxLength(passwordrules::kLengthLimit + 64);
    m_ruleTry->setToolTip(tr("Only tested here against the rules above; it is not saved or logged."));
    tryRow->addWidget(m_ruleTry);
    rulesOuter->addLayout(tryRow);
    m_ruleTryResult = new QLabel(m_rulesPanel);
    m_ruleTryResult->setWordWrap(true);
    rulesOuter->addWidget(m_ruleTryResult);
    connect(m_ruleTry, &QLineEdit::textChanged, this, &SettingsDialog::refreshRules);
    m_rulesWindow = addRulesWindow(passwordsForm, tr("Password rules:"), tr("Password rules"), m_rulesPanel, tr("Edit rules…"));
    for (const PasswordRule& rule : config.passwordRules) {
        addRuleRow(rule);
    }

    // Password ignore: what is never GUESSED to be a password (paths, %VARIABLES%, URLs, your own texts).
    m_ignorePanel = new QWidget(this);
    auto* ignoreOuter = new QVBoxLayout(m_ignorePanel);
    ignoreOuter->setContentsMargins(0, 0, 0, 0);
    auto* ignoreIntro = new QLabel(tr("Things that are clearly not passwords are never kept as password copies by the "
                                      "guesses above (generated-password detection and your password rules). Copies a "
                                      "password manager marked, and keys, tokens and card numbers, are never ignored."),
                                   m_ignorePanel);
    ignoreIntro->setWordWrap(true);
    ignoreOuter->addWidget(ignoreIntro);
    m_ignoreBuiltin = new QCheckBox(tr("Never take paths, %VARIABLES%, URLs and the like as passwords"), m_ignorePanel);
    m_ignoreBuiltin->setChecked(config.passwordIgnoreBuiltin);
    m_ignoreBuiltin->setToolTip(QStringLiteral("<p>%1</p><p>%2</p>")
                                    .arg(tr("The shapes (the whole copy must have one): %1.")
                                             .arg(passwordignore::shapeNames().join(QStringLiteral(", ")).toHtmlEscaped()),
                                         tr("For example %AppData%\\rig, $HOME/bin, $env:APPDATA, ~/x, C:\\Users\\me, "
                                            "\\\\server\\share, /usr/bin, https://…, me@example.com, localhost:8080, "
                                            "HKLM\\Software\\X, com.example.Name.")
                                             .toHtmlEscaped()));
    connect(m_ignoreBuiltin, &QCheckBox::toggled, this, &SettingsDialog::refreshIgnore);
    ignoreOuter->addWidget(m_ignoreBuiltin);
    // Each built-in shape on its own: it can be switched off, but not deleted or edited.
    for (const QString& name : passwordignore::shapeNames()) {
        auto* box = new QCheckBox(name, m_ignorePanel);
        box->setChecked(!config.passwordIgnoreOff.contains(name));
        box->setEnabled(m_ignoreBuiltin->isChecked());
        box->setStyleSheet(QStringLiteral("margin-left: 18px;"));
        connect(box, &QCheckBox::toggled, this, &SettingsDialog::refreshIgnore);
        connect(m_ignoreBuiltin, &QCheckBox::toggled, box, &QWidget::setEnabled);
        ignoreOuter->addWidget(box);
        m_ignoreShapeBoxes.push_back(box);
    }
    auto* ignoreRulesIntro = new QLabel(tr("Your own texts: the whole copy must match; <b>*</b> stands for any text "
                                           "(up to %1), letter case does not matter, and a text needs at least %2 other "
                                           "characters. For example <b>%appdata%*</b>, <b>*\\Users\\*</b>, "
                                           "<b>C:\\work\\*</b>.")
                                            .arg(passwordignore::kMaxWildcards).arg(passwordignore::kMinLiteral),
                                        m_ignorePanel);
    ignoreRulesIntro->setWordWrap(true);
    ignoreRulesIntro->setTextFormat(Qt::RichText);
    ignoreOuter->addWidget(ignoreRulesIntro);
    m_ignoreLayout = new QVBoxLayout;
    ignoreOuter->addLayout(m_ignoreLayout);
    m_addIgnore = new QPushButton(tr("Add a text"), m_ignorePanel);
    m_addIgnore->setAutoDefault(false);
    m_addIgnore->setToolTip(tr("Up to %1 texts").arg(passwordignore::kMaxRules));
    connect(m_addIgnore, &QPushButton::clicked, this, [this] {
        addIgnoreRow(QString());
        refreshIgnore();
    });
    auto* ignoreAdd = new QHBoxLayout;
    ignoreAdd->addWidget(m_addIgnore);
    ignoreAdd->addStretch(1);
    ignoreOuter->addLayout(ignoreAdd);
    m_ignoreError = new QLabel(m_ignorePanel);
    m_ignoreError->setWordWrap(true);
    m_ignoreError->setStyleSheet(QStringLiteral("color: #c0392b;"));
    m_ignoreError->hide();
    ignoreOuter->addWidget(m_ignoreError);
    m_ignoreTry = new QLineEdit(m_ignorePanel);
    m_ignoreTry->setPlaceholderText(tr("Try it: type a sample to see what happens to it"));
    m_ignoreTry->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    m_ignoreTry->setMaxLength(passwordrules::kLengthLimit + 64);
    m_ignoreTry->setToolTip(tr("Only tested here; it is not saved or logged, and it is cleared when this window closes."));
    connect(this, &QDialog::finished, m_ignoreTry, &QLineEdit::clear);
    ignoreOuter->addWidget(m_ignoreTry);
    m_ignoreTryResult = new QLabel(m_ignorePanel);
    m_ignoreTryResult->setWordWrap(true);
    ignoreOuter->addWidget(m_ignoreTryResult);
    connect(m_ignoreTry, &QLineEdit::textChanged, this, &SettingsDialog::refreshIgnore);
    connect(m_detectPasswords, &QCheckBox::toggled, this, &SettingsDialog::refreshIgnore);
    connect(m_detectSecrets, &QCheckBox::toggled, this, &SettingsDialog::refreshIgnore);
    m_ignoreWindow = addRulesWindow(passwordsForm, tr("Password ignore:"), tr("Password ignore rules"), m_ignorePanel,
                                    tr("Edit rules…"));
    connect(m_ignoreWindow.dialog, &QDialog::finished, m_ignoreTry, &QLineEdit::clear);
    for (const QString& rule : config.passwordIgnore) {
        addIgnoreRow(rule);
    }
    refreshIgnore();

    addAppRulesEditor(passwordsForm, config);

    // Auto-forget: copies that remove themselves. Pinned, starred, grouped and password copies are never touched.
    m_forgetPanel = new QWidget(this);
    auto* forgetOuter = new QVBoxLayout(m_forgetPanel);
    forgetOuter->setContentsMargins(0, 0, 0, 0);
    auto* forgetIntro = new QLabel(tr("Copies that remove themselves, quietly. Pinned, starred, grouped and password "
                                      "copies are never removed. With no rules nothing is removed."),
                                   m_forgetPanel);
    forgetIntro->setWordWrap(true);
    forgetOuter->addWidget(forgetIntro);
    m_forgetLayout = new QVBoxLayout;
    forgetOuter->addLayout(m_forgetLayout);
    m_addForget = new QPushButton(tr("Add a rule"), m_forgetPanel);
    m_addForget->setToolTip(tr("Up to %1 rules").arg(autoforget::kMaxRules));
    connect(m_addForget, &QPushButton::clicked, this, [this] {
        addForgetRow(AutoForgetRule());
        refreshForget();
    });
    auto* forgetAdd = new QHBoxLayout;
    forgetAdd->addWidget(m_addForget);
    forgetAdd->addStretch(1);
    forgetOuter->addLayout(forgetAdd);
    m_forgetError = new QLabel(m_forgetPanel);
    m_forgetError->setWordWrap(true);
    m_forgetError->setStyleSheet(QStringLiteral("color: #c0392b;"));
    m_forgetError->hide();
    forgetOuter->addWidget(m_forgetError);
    m_forgetWindow = addRulesWindow(passwordsForm, tr("Auto-forget:"), tr("Auto-forget rules"), m_forgetPanel, tr("Edit rules…"));
    for (const AutoForgetRule& rule : config.autoForget) {
        addForgetRow(rule);
    }
    refreshForget();
    refreshRules();
    m_passwordsPerNote->setChecked(config.passwordsPerNote);
    m_passwordsPerNote->setToolTip(QStringLiteral("<p>%1</p>")
                                       .arg(tr("Off: copying a password you already have only moves it to the top, "
                                               "whatever its note. On: the same password with a different note "
                                               "(for example copied from another app, or under another name) is "
                                               "kept as a separate copy; the same password with the same note is "
                                               "still one copy.")));
    passwordsForm->addRow(QString(), m_passwordsPerNote);
    m_askNote->setChecked(config.passwordAskNote);
    m_askNote->setToolTip(QStringLiteral("<p>%1</p>")
                              .arg(tr("Right after you copy a new password, ClipItTo opens with a box to name it. The "
                                      "app it was copied from is suggested (grey text that goes away when you type); "
                                      "leave it empty to keep that name. Copying the same password again doesn't ask.")));
    passwordsForm->addRow(QString(), m_askNote);
    m_unlockMinutes->setRange(1, PasswordKeeper::kMaxUnlockMinutes);
    m_unlockMinutes->setToolTip(tr("After you type the master password (or use Windows Hello or your fingerprint) the "
                                   "passwords stay open this long, then lock by themselves."));
    m_unlockMinutes->setSuffix(tr(" min"));
    m_unlockMinutes->setValue(config.passwordUnlockMinutes);
    passwordsForm->addRow(tr("Passwords stay open for:"), m_unlockMinutes);
    // Lock with the screen (separate block).
    m_lockOnScreenLock->setChecked(config.lockOnScreenLock);
    m_lockOnScreenLock->setToolTip(
        QStringLiteral("<p>%1</p>")
            .arg(tr("Locks the passwords at once when your screen locks or the PC goes to sleep, as Lock now does. "
                    "Works on Windows (session lock, disconnect, sleep), macOS (screen lock, sleep) and on Linux "
                    "through systemd-logind and the GNOME or freedesktop screensaver; on Linux it depends on "
                    "those being there, and ClipItTo can't tell when they are not (Settings and --status say "
                    "when this system gives no such events). It has no effect without a master password.")));
    passwordsForm->addRow(QString(), m_lockOnScreenLock);
    m_clearSeconds->setRange(0, 60);
    m_clearSeconds->setSuffix(tr(" s"));
    m_clearSeconds->setSpecialValueText(tr("Never"));
    m_clearSeconds->setValue(config.passwordClearSeconds);
    m_clearSeconds->setToolTip(tr("A password you paste from ClipItTo is taken off the clipboard this long after "
                                  "the paste, but only if the clipboard still holds that password: something you "
                                  "copied meanwhile stays. Never = it stays until you copy something else."));
    passwordsForm->addRow(tr("Clear a pasted password after:"), m_clearSeconds);
    m_pasteOnceClearSeconds->setRange(0, 60);
    m_pasteOnceClearSeconds->setSuffix(tr(" s"));
    m_pasteOnceClearSeconds->setSpecialValueText(tr("Never"));
    m_pasteOnceClearSeconds->setValue(config.pasteOnceClearSeconds);
    m_pasteOnceClearSeconds->setToolTip(tr("A copy marked Paste once is forgotten right after it is pasted from "
                                           "ClipItTo, and taken off the clipboard this long after the paste, but only "
                                           "if the clipboard still holds it. Never = it stays on the clipboard until "
                                           "you copy something else."));
    passwordsForm->addRow(tr("Clear a Paste once copy after:"), m_pasteOnceClearSeconds);

    // Panic key: off by default. The shortcut wipes everything at once, with no question.
    m_shortcutsEditable = shortcut.editable;
    m_shortcutProblem = shortcut.problem;
    m_canTakeWinV = shortcut.canTakeWinV;
    m_hotkeyAtOpen = config.hotkey;
    m_untilWinV = shortcut.untilWinV.isEmpty() ? config.hotkey : shortcut.untilWinV;
    if (!shortcut.untilWinV.isEmpty()) {
        showWinVSignOutNote(true);
    }
    m_panicHotkey = config.panicHotkey;
    m_translateHotkey = config.translateHotkey;
    m_panicKey = new QCheckBox(tr("Panic key: wipe everything without asking"), this);
    m_panicKey->setChecked(config.panicKey);
    const QString panicHelp = tr("Pressing the panic shortcut deletes the whole history (also pinned, starred, grouped and "
                                 "password copies, like \"Clear everything, also in groups\"), locks the password copies "
                                 "and empties the system clipboard, at once and WITHOUT asking. It cannot be undone. Your "
                                 "groups, settings and master password stay. With sync on, the other computers in the "
                                 "sync folder delete the same copies at their next sync, pinned, starred and grouped ones "
                                 "too. Off by default. The command "
                                 "\"clipitto --panic\" does the same and works whatever this box says.");
    m_panicKey->setToolTip(panicHelp);
    passwordsForm->addRow(QString(), m_panicKey);
    auto* panicRow = new QHBoxLayout;
    m_panicShortcut = new ShortcutEdit(this);
    m_panicShortcut->setKeySequence(sequenceFor(m_panicHotkey));
    m_panicShortcut->setToolTip(panicHelp);
    auto* panicNone = new QPushButton(tr("None"), this);
    panicNone->setToolTip(tr("Remove the panic shortcut"));
    panicRow->addWidget(m_panicShortcut, 1);
#ifdef Q_OS_WIN
    m_panicWin = makeWinKeyButton(m_panicHotkey);
    m_panicWin->setObjectName(QStringLiteral("panicWinKey"));
    panicRow->addWidget(m_panicWin);
#endif
    panicRow->addWidget(panicNone);
    passwordsForm->addRow(tr("Panic shortcut:"), panicRow);
    // The same action on a button (with a question, because a button is easy to press by mistake). It happens at
    // once, not when OK is pressed: like "Clear everything", it is not a setting.
    m_wipeNow = new QPushButton(tr("Wipe everything now…"), this);
    m_wipeNow->setAutoDefault(false);
    m_wipeNow->setEnabled(static_cast<bool>(m_passwordSupport.panicNow));
    m_wipeNow->setToolTip(tr("Deletes the whole history now (also pinned, starred, grouped and password copies), locks the "
                             "password copies and empties the system clipboard. Cannot be undone. Happens at once, "
                             "whether or not you press OK."));
    connect(m_wipeNow, &QPushButton::clicked, this, [this] {
        if (!m_passwordSupport.panicNow
            || !m_confirm(this, tr("Wipe everything now?\n\nThis deletes every copy in the history (also pinned, starred, "
                                   "grouped and password copies) and every snapshot, locks the password copies and empties the clipboard. "
                                   "It cannot be undone. Your settings, groups and master password stay."))) {
            return;
        }
        m_passwordSupport.panicNow();
    });
    passwordsForm->addRow(QString(), m_wipeNow);
    m_panicStatus = new QLabel(this);
    m_panicStatus->setWordWrap(true);
    m_panicStatus->setEnabled(false); // dim
    passwordsForm->addRow(QString(), m_panicStatus);
    const auto syncPanic = [this] {
        const bool on = m_panicKey->isChecked() && m_shortcutsEditable;
        m_panicShortcut->setEnabled(on);
        if (m_panicWin) {
            m_panicWin->setEnabled(on);
        }
        if (!m_shortcutsEditable) {
            setNote(m_panicStatus, tr("Bind \"clipitto --panic\" to a shortcut in your desktop's keyboard settings."));
        } else if (m_panicKey->isChecked() && m_panicHotkey.isEmpty()) {
            setNote(m_panicStatus, tr("Panic key is on, but no shortcut is set: choose one."));
        } else if (m_panicKey->isChecked()) {
            setNote(m_panicStatus, tr("Wipes everything without asking: %1").arg(m_panicHotkey));
        } else {
            setNote(m_panicStatus, QString());
        }
    };
    connect(m_panicKey, &QCheckBox::toggled, this, syncPanic);
    connect(panicNone, &QPushButton::clicked, this, [this, syncPanic] {
        m_panicHotkey.clear();
        QSignalBlocker block(m_panicShortcut);
        m_panicShortcut->clear();
        if (m_panicWin) {
            QSignalBlocker blockWin(m_panicWin);
            m_panicWin->setChecked(false);
        }
        syncPanic();
    });
    connect(m_panicShortcut, &QKeySequenceEdit::keySequenceChanged, this, [this] { onPanicShortcutEdited(); });
    if (m_panicWin) {
        connect(m_panicWin, &QToolButton::toggled, this, [this](bool on) {
            const QString next = withWinKey(m_panicHotkey, on);
            if (next.isEmpty()) {
                if (m_panicHotkey.isEmpty() && on) {
                    return; // stays on: added to the next key pressed in the box
                }
                if (m_panicHotkey.isEmpty()) {
                    return;
                }
                if (!on) {
                    // Win+V without Win is a bare key: the button stays off, so the next shortcut pressed is recorded without Win.
                    setNote(m_panicStatus, tr("Now press the new shortcut in the box. Keeping %1 until then.").arg(m_panicHotkey));
                    return;
                }
                QSignalBlocker block(m_panicWin);
                m_panicWin->setChecked(!on);
                setNote(m_panicStatus, tr("The shortcut needs Ctrl, Alt, Shift or Win. Keeping %1.").arg(m_panicHotkey));
                return;
            }
            m_panicShortcut->setKeySequence(sequenceFor(next));
        });
    }
    panicNone->setEnabled(m_shortcutsEditable);
    syncPanic();

    auto* helloRow = new QHBoxLayout;
    helloRow->addWidget(m_hello);
    auto* helloInfo = makeInfoButton(this);
    helloRow->addWidget(helloInfo);
    helloRow->addStretch(1);
    passwordsForm->addRow(QString(), helloRow);
    QString helloText = tr("Your face, fingerprint or PIN (%1) unlocks the password copies; the "
                           "master password keeps working too. Turning it on asks for the master password once.").arg(hello)
                            .toHtmlEscaped();
#if defined(__linux__)
    helloText += QStringLiteral("<br><br>")
        + tr("On Linux the fingerprint is a gate in front of a key kept in your login keyring (the fingerprint service, "
             "fprintd, only says yes or no). A program that can read your unlocked keyring can read the key without a "
             "finger; the master password protects the file itself.").toHtmlEscaped();
#endif
    if (!m_passwordSupport.helloAvailable) {
        helloText = tr("<b>Not available:</b> %1").arg(m_passwordSupport.helloReason.toHtmlEscaped())
            + QStringLiteral("<br><br>") + helloText;
    }
    setInfo(helloInfo, helloText);
    m_keyword->setText(config.passwordSearchKeyword);
    m_keyword->setMaxLength(16);
    m_keyword->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\S{1,16}")), m_keyword));
    m_keyword->setToolTip(tr("Type it in the search box with a space after it to search inside your password "
                             "copies; what you type next is shown as asterisks. \"pw:\" with a space always works "
                             "too, whatever you set here. Type /? in the search box for everything it understands."));
    passwordsForm->addRow(tr("Password search keyword:"), m_keyword);
    connect(m_setMaster, &QPushButton::clicked, this, [this] {
        if (m_passwordSupport.keeper && m_passwordSupport.keeper->isSetUp() && !m_passwordSupport.keeper->isOpen()) {
            changeMasterPassword();
        } else {
            setMasterPassword();
        }
    });
    connect(m_removeMaster, &QPushButton::clicked, this, &SettingsDialog::removeMasterPassword);
    connect(m_useOpen, &QPushButton::clicked, this, &SettingsDialog::useWithoutMasterPassword);
    connect(m_resetMaster, &QPushButton::clicked, this, &SettingsDialog::resetMasterPassword);
    connect(m_hello, &QCheckBox::toggled, this, &SettingsDialog::onHelloToggled);
    updatePasswordPage();

    // --- Backup ------------------------------------------------------------------------
    auto* backupPage = new QWidget(this);
    auto* backupLayout = new QVBoxLayout(backupPage);
    auto* backupText = new QLabel(
        tr("Export your copies and/or settings to a file, or import them from one (on this or another "
           "computer). Importing adds to what is here: copies that are already in the history are left as "
           "they are.<br><br>"
           "<b>Passwords</b> are encrypted in the file with your master password, so the file opens on any "
           "computer, with that password. Everything else in the file is <b>plain text</b>: keep it private."),
        backupPage);
    backupText->setWordWrap(true);
    backupText->setTextFormat(Qt::RichText);
    backupLayout->addWidget(backupText);
    m_backupCopies->setChecked(true);
    m_backupSettings->setChecked(true);
    m_backupCopies->setToolTip(tr("The history, with notes, stars, pins, groups, pictures and password copies."));
    m_backupSettings->setToolTip(tr("The settings of the General, History & storage, Popup & pasting and Passwords pages. The shortcut, backend, "
                                    "history encryption and Windows Hello / Touch ID stay as they are on this computer."));
    backupLayout->addWidget(new QLabel(tr("Export includes:"), backupPage));
    backupLayout->addWidget(m_backupCopies);
    backupLayout->addWidget(m_backupSettings);
    auto* backupButtons = new QHBoxLayout;
    backupButtons->addWidget(m_export);
    backupButtons->addWidget(m_import);
    backupButtons->addStretch();
    backupLayout->addLayout(backupButtons);
    backupLayout->addStretch();
    connect(m_export, &QPushButton::clicked, this, &SettingsDialog::exportBackup);
    connect(m_import, &QPushButton::clicked, this, &SettingsDialog::importBackup);

    m_filePrompt = [](QWidget* parent, bool save, const QString& suggestedName) {
        const QString filter = tr("ClipItTo backup (*.json)");
        return save ? QFileDialog::getSaveFileName(parent, tr("Export"), suggestedName, filter)
                    : QFileDialog::getOpenFileName(parent, tr("Import"), QString(), filter);
    };
    m_partsPrompt = [](QWidget* parent, const backup::Info& info) -> std::optional<backup::Parts> {
        QDialog dialog(parent);
        dialog.setWindowTitle(tr("Import"));
        auto* layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel(tr("This backup has both. What do you want to import?"), &dialog));
        auto* copies = new QCheckBox(tr("Copies (%1, with %2 password copies)").arg(info.copies).arg(info.passwords), &dialog);
        auto* settings = new QCheckBox(tr("Settings"), &dialog);
        copies->setChecked(true);
        settings->setChecked(true);
        layout->addWidget(copies);
        layout->addWidget(settings);
        auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(box);
        if (dialog.exec() != QDialog::Accepted) {
            return std::nullopt;
        }
        return backup::Parts{copies->isChecked(), settings->isChecked()};
    };


    // --- Sync --------------------------------------------------------------------------
    auto* syncPage = new QWidget(this);
    auto* syncLayout = new QVBoxLayout(syncPage);
    auto* syncIntro = new QLabel(
        tr("Keep the history of your PCs in step through a folder that something else already syncs (Syncthing, "
           "Nextcloud, OneDrive, a network share). ClipItTo itself makes <b>no network connection</b> for this. It writes one "
           "small <b>encrypted</b> file of its own into the folder and reads the other PCs' files. The history file "
           "itself is never put there.<br><br>"
           "<b>Synced:</b> text copies and pictures (up to the size below), with their pins, stars, groups and notes, "
           "and what you delete.<br>"
           "<b>Never synced:</b> password copies, copies kept as secrets (keys, tokens, card numbers) and Paste once "
           "copies."),
        syncPage);
    syncIntro->setWordWrap(true);
    syncIntro->setTextFormat(Qt::RichText);
    syncLayout->addWidget(syncIntro);

    m_syncEnabled = new QCheckBox(tr("Keep my PCs in step through this folder"), syncPage);
    m_syncEnabled->setChecked(config.syncEnabled);
    syncLayout->addWidget(m_syncEnabled);

    auto* syncForm = new QFormLayout;
    m_syncFolder = new QLineEdit(syncPage);
    m_syncFolder->setText(config.syncFolder);
    m_syncFolder->setPlaceholderText(tr("The folder your sync program shares"));
    m_syncFolder->setToolTip(tr("ClipItTo never creates this folder: if it is not there (an unplugged drive or share), "
                                "it waits and tries again."));
    m_syncBrowse = new QPushButton(tr("Browse…"), syncPage);
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(m_syncFolder, 1);
    folderRow->addWidget(m_syncBrowse);
    syncForm->addRow(tr("Folder:"), folderRow);
    m_syncName = new QLineEdit(syncPage);
    m_syncName->setText(config.syncDeviceName);
    m_syncName->setMaxLength(64);
    m_syncName->setPlaceholderText(m_syncSupport.computerName ? m_syncSupport.computerName() : tr("this computer's name"));
    m_syncName->setToolTip(tr("How this PC is named in the other PCs' lists."));
    syncForm->addRow(tr("This PC is called:"), m_syncName);
    m_syncPassphraseState = new QLabel(syncPage);
    m_syncPassphraseState->setWordWrap(true); // the keyring's own error can be long
    m_syncSet = new QPushButton(syncPage);
    m_syncRemove = new QPushButton(tr("Remove…"), syncPage);
    auto* passRow = new QHBoxLayout;
    passRow->addWidget(m_syncPassphraseState, 1);
    passRow->addWidget(m_syncSet);
    passRow->addWidget(m_syncRemove);
    syncForm->addRow(tr("Sync passphrase:"), passRow);
    m_syncMaxCopies = new QSpinBox(syncPage);
    m_syncMaxCopies->setRange(100, 20'000);
    m_syncMaxCopies->setGroupSeparatorShown(true);
    m_syncMaxCopies->setValue(config.syncMaxCopies);
    m_syncMaxCopies->setToolTip(tr("How many of the newest unsaved copies this PC puts in its sync file. Every pinned, "
                                   "starred and grouped copy is in it besides."));
    syncForm->addRow(tr("Copies shared:"), m_syncMaxCopies);
    m_syncPictures = new QCheckBox(tr("Share pictures too, up to"), syncPage);
    m_syncPictures->setChecked(config.syncPictures);
    m_syncPictureKb = new QSpinBox(syncPage);
    m_syncPictureKb->setRange(64, 20'480);
    m_syncPictureKb->setSuffix(tr(" KB"));
    m_syncPictureKb->setGroupSeparatorShown(true);
    m_syncPictureKb->setValue(config.syncPictureMaxKb);
    m_syncPictureKb->setEnabled(config.syncPictures);
    auto* pictureRow = new QHBoxLayout;
    pictureRow->addWidget(m_syncPictures);
    pictureRow->addWidget(m_syncPictureKb);
    pictureRow->addStretch(1);
    syncForm->addRow(QString(), pictureRow);
    m_syncDays = new QSpinBox(syncPage);
    m_syncDays->setRange(1, 365);
    m_syncDays->setSuffix(tr(" days"));
    m_syncDays->setValue(config.syncTombstoneDays);
    m_syncDays->setToolTip(tr("A deletion is announced to the other PCs this long. A PC that stays off longer than this "
                              "can bring a deleted copy back."));
    syncForm->addRow(tr("Announce deletions for:"), m_syncDays);
    syncLayout->addLayout(syncForm);
    m_syncNowButton = new QPushButton(tr("Sync now"), syncPage);
    m_syncStatus = new QLabel(syncPage);
    m_syncStatus->setWordWrap(true);
    m_syncStatus->setTextFormat(Qt::PlainText); // device names come from files in the folder
    m_syncStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* nowRow = new QHBoxLayout;
    nowRow->addWidget(m_syncNowButton);
    nowRow->addStretch(1);
    syncLayout->addLayout(nowRow);
    syncLayout->addWidget(m_syncStatus);
    auto* phoneBox = new QGroupBox(tr("Phone"), syncPage);
    auto* phoneLayout = new QHBoxLayout(phoneBox);
    auto* phoneText = new QLabel(tr("See the text copies and passwords of this computer on your phone, in the ClipItTo app."), phoneBox);
    phoneText->setWordWrap(true);
    m_pairedPhonesButton = new QPushButton(tr("Phones…"), phoneBox);
    m_pairedPhonesButton->setEnabled(false); // until setPairedPhones()
    connect(m_pairedPhonesButton, &QPushButton::clicked, this, [this] { PairedPhonesDialog(m_pairedPhones, this).exec(); });
    phoneLayout->addWidget(phoneText, 1);
    phoneLayout->addWidget(m_pairedPhonesButton);
    syncLayout->addWidget(phoneBox);
    syncLayout->addStretch();
    connect(m_syncBrowse, &QPushButton::clicked, this, &SettingsDialog::browseSyncFolder);
    connect(m_syncSet, &QPushButton::clicked, this, &SettingsDialog::setSyncPassphrase);
    connect(m_syncRemove, &QPushButton::clicked, this, &SettingsDialog::removeSyncPassphrase);
    connect(m_syncNowButton, &QPushButton::clicked, this, [this] {
        if (m_syncSupport.syncNow) {
            m_syncSupport.syncNow();
        }
        refreshSync();
    });
    connect(m_syncPictures, &QCheckBox::toggled, m_syncPictureKb, &QWidget::setEnabled);
    connect(m_syncFolder, &QLineEdit::textChanged, this, [this] { refreshSync(); });
    auto* syncRefresh = new QTimer(this);
    syncRefresh->setInterval(2000);
    connect(syncRefresh, &QTimer::timeout, this, [this] {
        if (isVisible() && m_tabs->currentWidget() && m_tabs->currentWidget()->isAncestorOf(m_syncStatus)) {
            refreshSync();
        }
    });
    syncRefresh->start();
    refreshSync();
    connect(m_syncEnabled, &QCheckBox::toggled, this, [this] { refreshSync(); }); // ticking it is what first asks the keyring

    // --- Dialog ------------------------------------------------------------------------
    // Every page scrolls: the Passwords page in particular is taller than a small screen, and a window cut off at the
    // bottom hid its last settings. `pageHint` is the biggest page, to size the window (below).
    QSize pageHint;
    const auto addPage = [this, &pageHint](QWidget* page, const QString& title) -> QWidget* {
        pageHint = pageHint.expandedTo(page->sizeHint());
        auto* area = new QScrollArea(m_tabs);
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setWidget(page);
        m_tabs->addTab(area, title);
        m_pages.append(page);
        return area;
    };
    addPage(general, tr("General"));
    addPage(storage, tr("History & storage"));
    addPage(popupPage, tr("Popup & pasting"));
    addPage(createSearchPage(config), tr("Search"));
    m_groupsArea = addPage(groupsPage, tr("Groups"));
    addPage(passwordsPage, tr("Passwords"));
    addPage(backupPage, tr("Backup"));
    addPage(syncPage, tr("Sync"));
    {
        // --- Paste as: which items the Shift+Enter menu shows, and in what order ---------------------------
        auto* page = new QWidget(this);
        auto* box = new QVBoxLayout(page);
        auto* intro = new QLabel(tr("Choose what the <b>Paste as</b> menu (Shift+Enter, and right-click) shows and in what "
                                    "order: tick to show, drag or use the arrows to move."),
                                 page);
        intro->setWordWrap(true);
        intro->setTextFormat(Qt::RichText);
        box->addWidget(intro);
        m_pasteAsText = createPasteAsEditor(page, box, tr("For text"), pasteas::textItems(), config.pasteAsText);
        m_pasteAsPicture = createPasteAsEditor(page, box, tr("For pictures"), pasteas::pictureItems(), config.pasteAsPicture);
        m_pasteAsOthers = new QCheckBox(tr("Show the other items in the menu, under \"Others\""), page);
        m_pasteAsOthers->setChecked(config.pasteAsOthers);
        box->addWidget(m_pasteAsOthers);
        addPage(page, tr("Paste as"));
    }
    m_translation = std::move(translation);
    if (m_translation.builtIn) {
        // --- Translation: the language packs the popup's Translate menus use --------------------------------
        auto* page = new QWidget(this);
        auto* box = new QVBoxLayout(page);
        auto* intro = new QLabel(
            tr("<p>Translation runs on this computer only: nothing you copy is sent anywhere, and ClipItTo "
               "never downloads anything by itself. Add a <b>language pack</b> (one per direction, e.g. "
               "Chinese → English, English → Chinese, Hebrew → English) from a <code>.argosmodel</code> file. "
               "The list of packs and their links is at <a href=\"https://github.com/argosopentech/argospm-index\">argospm-index</a>; "
               "download one in your browser and choose it here. They are about 70-150 MB each and are credited "
               "to OPUS-MT (CC BY 4.0).</p>"
               "<p>Then copy a text or a picture, press Shift+Enter and choose <b>Translate</b>.</p>"),
            page);
        intro->setWordWrap(true);
        intro->setTextFormat(Qt::RichText);
        intro->setOpenExternalLinks(true);
        box->addWidget(intro);
        m_packList = new QListWidget(page);
        box->addWidget(m_packList, 1);
        auto* row = new QHBoxLayout;
        m_addPack = new QPushButton(tr("Add language pack…"), page);
        m_removePack = new QPushButton(tr("Remove"), page);
        for (QPushButton* b : {m_addPack, m_removePack}) {
            b->setAutoDefault(false);
            row->addWidget(b);
        }
        row->addStretch(1);
        box->addLayout(row);
        m_packPrompt = [](QWidget* parent) {
            return QFileDialog::getOpenFileName(parent, tr("Add a language pack"), QString(),
                                                tr("Language packs (*.argosmodel);;All files (*)"));
        };
        connect(m_addPack, &QPushButton::clicked, this, [this] {
            const QString file = m_packPrompt(this);
            if (file.isEmpty()) {
                return;
            }
            QString error;
            if (!m_translation.install || !m_translation.install(file, &error)) {
                m_notify(this, error.isEmpty() ? tr("The language pack could not be added.") : error);
                return;
            }
            reloadPacks();
        });
        connect(m_removePack, &QPushButton::clicked, this, [this] {
            const QListWidgetItem* item = m_packList->currentItem();
            if (!item || !m_translation.remove) {
                return;
            }
            if (m_confirm(this, tr("Remove the language pack \"%1\"?").arg(item->text()))) {
                m_translation.remove(item->data(Qt::UserRole).toString());
                reloadPacks();
            }
        });
        connect(m_packList, &QListWidget::currentRowChanged, this,
                [this](int row) { m_removePack->setEnabled(row >= 0); });
        reloadPacks();
        addTranslateSelectionRow(page, box);
        addPage(page, tr("Translation"));
    }
    // Group edits are already saved, so Cancel would promise an undo it can't give: the
    // Groups tab only offers Close (which also keeps any General changes, like OK).
    QPushButton* close = m_buttons->addButton(QDialogButtonBox::Close);
    close->setToolTip(tr("Close the settings, keeping all changes"));
    connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    const auto showButtonsFor = [this, close](int tab) {
        const bool groupsTab = m_tabs->widget(tab) == m_groupsArea;
        m_buttons->button(QDialogButtonBox::Ok)->setVisible(!groupsTab);
        m_buttons->button(QDialogButtonBox::Cancel)->setVisible(!groupsTab);
        close->setVisible(groupsTab);
    };
    connect(m_tabs, &QTabWidget::currentChanged, this, showButtonsFor);
    showButtonsFor(0);

    // --- Sidebar and search ----------------------------------------------------------------------
    // The pages are picked in a list down the left (the tab bar is hidden); a box on top filters them.
    m_tabs->tabBar()->hide();
    m_tabs->setDocumentMode(true); // no frame around the page: the sidebar is its edge
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("settingsSearch"));
    m_search->setClearButtonEnabled(true);
    m_search->setPlaceholderText(tr("Search settings"));
    m_search->setToolTip(tr("Type a word to find a setting (Ctrl+F). Esc clears the box."));
    m_search->setAccessibleName(tr("Search settings"));
    m_sidebar = new QListWidget(this);
    m_sidebar->setObjectName(QStringLiteral("settingsSidebar"));
    m_sidebar->setAccessibleName(tr("Settings pages"));
    m_sidebar->setFrameShape(QFrame::NoFrame);
    m_sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_sidebar->setUniformItemSizes(true);
    m_sidebar->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    int sidebarWidth = 0;
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto* item = new QListWidgetItem(m_tabs->tabText(i), m_sidebar);
        item->setSizeHint(QSize(0, fontMetrics().height() + 14));
        sidebarWidth = qMax(sidebarWidth, fontMetrics().horizontalAdvance(item->text()));
    }
    sidebarWidth += 36; // padding of an item, and room for its dimmed/bold variants
    m_sidebar->setFixedWidth(sidebarWidth);
    for (int i = 0; i < m_sidebar->count(); ++i) {
        m_sidebar->item(i)->setSizeHint(QSize(sidebarWidth, fontMetrics().height() + 14));
    }
    m_sidebar->setCurrentRow(0);
    connect(m_sidebar, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0) {
            m_tabs->setCurrentIndex(row);
            showPage(row);
        }
    });
    connect(m_sidebar, &QListWidget::itemClicked, this, [this](QListWidgetItem*) { showPage(m_sidebar->currentRow()); });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) { // set from code: follow it
        QSignalBlocker block(m_sidebar);
        m_sidebar->setCurrentRow(index);
    });
    m_results = new QListWidget(this);
    m_results->setObjectName(QStringLiteral("settingsResults"));
    m_results->setAccessibleName(tr("Search results"));
    m_results->setFrameShape(QFrame::NoFrame);
    m_results->setUniformItemSizes(true);
    connect(m_results, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        goToHit(item->data(Qt::UserRole).toInt());
    });
    connect(m_search, &QLineEdit::textChanged, this, [this] { updateSearch(); });
    m_search->installEventFilter(this);
    m_results->installEventFilter(this);
    m_sidebar->installEventFilter(this);
    for (QWidget* page : std::as_const(m_pages)) {
        page->installEventFilter(this); // to keep the outlines on their settings
    }
    new QShortcut(QKeySequence::Find, this, [this] {
        m_search->setFocus();
        m_search->selectAll();
    });

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_search);
    auto* body = new QHBoxLayout;
    body->setSpacing(6);
    body->addWidget(m_sidebar);
    auto* divider = new QFrame(this);
    divider->setFrameShape(QFrame::VLine);
    divider->setFrameShadow(QFrame::Sunken);
    body->addWidget(divider);
    m_content = new QStackedLayout;
    m_content->addWidget(m_tabs);
    m_content->addWidget(m_results);
    body->addLayout(m_content, 1);
    layout->addLayout(body, 1);
    // Which version is running, so it's clear what the settings belong to.
    const QString version = versionText(); // "(build 1a2b3c4)" after it for a build that is not a release
    m_version->setText(version.isEmpty() ? QStringLiteral("ClipItTo") : QStringLiteral("ClipItTo %1").arg(version));
    m_version->setEnabled(false); // dim
    m_version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_version);
    bottom->addStretch(1);
    bottom->addWidget(m_buttons);
    layout->addLayout(bottom);
    // The window opens on whichever screen the desktop picks (on Wayland a program cannot know or choose it), so it
    // has to fit the narrowest and the lowest of them: a vertical screen is far narrower than the primary one.
    int mostWidth = QWIDGETSIZE_MAX;
    int mostHeight = QWIDGETSIZE_MAX;
    for (const QScreen* screen : QGuiApplication::screens()) {
        const QSize area = screen->availableGeometry().size();
        mostWidth = qMin(mostWidth, area.width() * 95 / 100);
        mostHeight = qMin(mostHeight, area.height() * 9 / 10);
    }
    setMinimumWidth(qMin(sidebarWidth + 480, mostWidth));
    // As tall as the contents need (wrapped notes included), instead of a fixed size that
    // cut text off with larger fonts.
    // The window is as tall as the tallest page, but never taller than the screen (the pages scroll).
    const int chrome = m_search->sizeHint().height() + m_buttons->sizeHint().height() + 70;
    int wantHeight = pageHint.height() + chrome;
    int wantWidth = qMax(520, pageHint.width() + 30) + sidebarWidth + 20;
    if (wantHeight > mostHeight) {
        wantHeight = mostHeight;
        wantWidth += style()->pixelMetric(QStyle::PM_ScrollBarExtent); // room for the scroll bar
    }
    resize(qMin(wantWidth, mostWidth), wantHeight);
}

// What a search looks through, and everything that can be typed or pressed in the search box. The words come from the
// table behind the "/?" help, so the two always say the same.
QWidget* SettingsDialog::createSearchPage(const Config& config)
{
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);
    const auto section = [&](const QString& title) {
        auto* box = new QGroupBox(title, page);
        auto* form = new QFormLayout(box);
        outer->addWidget(box);
        return form;
    };

    auto* const scope = section(tr("What is searched"));
    m_searchAll = new QCheckBox(tr("Search the whole history"), page);
    m_searchAll->setObjectName(QStringLiteral("searchAllBox"));
    m_searchAll->setChecked(config.searchAll);
    m_searchAll->setToolTip(QStringLiteral("<p>%1</p>").arg(
        tr("On: a search looks through every copy ClipItTo keeps, also those too old to be in the list. Off: only the "
           "copies the list shows while the search box is empty (Pinned and Recent, as far as it scrolls: see the Popup & "
           "pasting page). A password search always looks at all your passwords.")));
    scope->addRow(m_searchAll);
    m_searchResults = new QSpinBox(page);
    m_searchResults->setObjectName(QStringLiteral("searchResultsBox"));
    m_searchResults->setRange(10, 1000);
    m_searchResults->setValue(config.searchResults);
    m_searchResults->setToolTip(tr("A search first lists this many matches, the newest ones (10-1,000). Scrolling down to "
                                   "the end loads older ones, up to 2,000."));
    scope->addRow(tr("Matches listed:"), m_searchResults);
    m_closeNewestOnly = new QCheckBox(tr("Faster close matches: look only at the newest copies"), page);
    m_closeNewestOnly->setObjectName(QStringLiteral("closeMatchesNewestOnlyBox"));
    m_closeNewestOnly->setChecked(config.closeMatchesNewestOnly);
    m_closeNewestOnly->setToolTip(QStringLiteral("<p>%1</p>").arg(
        tr("For a large or long history (tens of thousands of copies). When a search finds nothing as typed, ClipItTo "
           "lists copies that match with a typing mistake. In a very large history that can take a moment while you "
           "type. It looks at the 20,000 newest copies; with this on, only at the 5,000 newest. Older ones are found only "
           "when typed exactly. "
           "With a few thousand copies you do not need it.")));
    scope->addRow(m_closeNewestOnly);

    const auto addLine = [page](QFormLayout* form, const QString& what, const QString& meaning) {
        auto* left = new QLabel(what, page);
        left->setTextFormat(Qt::PlainText);
        left->setTextInteractionFlags(Qt::TextSelectableByMouse);
        QFont bold = left->font();
        bold.setBold(true);
        left->setFont(bold);
        auto* right = new QLabel(meaning, page);
        right->setTextFormat(Qt::PlainText);
        right->setWordWrap(true);
        form->addRow(left, right);
        return left;
    };
    auto* const words = section(tr("What you can type in the search box"));
    for (const searchhelp::Row& row : searchhelp::rows(config.passwordSearchKeyword)) {
        QLabel* example = addLine(words, row.example, row.meaning);
        if (row.kind == searchhelp::Kind::Password && row.prefix != searchhelp::passwordPrefix()) {
            connect(m_keyword, &QLineEdit::textChanged, example, [example](const QString& keyword) {
                example->setText(keyword + QStringLiteral(" hunter")); // as it is on the Passwords page now
            });
        }
    }
    auto* const keys = section(tr("Keys in the search box"));
    addLine(keys, tr("Down / Up"), tr("move through the results while you type"));
    addLine(keys, tr("Enter"), tr("use the selected copy"));
    addLine(keys, tr("Shift+Enter"), tr("the Paste as menu for it"));
    addLine(keys, tr("Ctrl+Shift+Enter"), tr("paste it once, then forget it"));
    addLine(keys, tr("Page Down"), tr("go to the list"));
    addLine(keys, tr("Right"), tr("in the empty box: open Groups"));
    addLine(keys, tr("Delete"), tr("with the cursor at the end: delete the selected copy"));
    addLine(keys, tr("F2"), tr("rename the selected group, or edit the note of the copy"));
    addLine(keys, tr("Esc"), tr("close the popup"));
    outer->addStretch(1);
    return page;
}

int SettingsDialog::pageIndex(const QString& title) const
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (m_tabs->tabText(i) == title) {
            return i;
        }
    }
    return -1;
}

namespace {

// Plain, comparable text of a label, a tooltip or a title: no mnemonic &, no HTML, no trailing colon.
QString plainText(QString text)
{
    if (Qt::mightBeRichText(text)) {
        text = QTextDocumentFragment::fromHtml(text).toPlainText();
    }
    text.remove(QLatin1Char('&'));
    text = text.simplified();
    while (text.endsWith(QLatin1Char(':'))) {
        text.chop(1);
    }
    return text;
}

QString shortened(const QString& text, int most = 60)
{
    return text.size() > most ? text.left(most - 1).trimmed() + QStringLiteral("…") : text;
}

// The outline around a setting the search found: drawn by hand (a style sheet on each one costs a polish apiece).
class SearchOutline : public QWidget {
public:
    explicit SearchOutline(QWidget* parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("searchHighlight"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 4, 4);
    }
};

// A widget that is on its page (not hidden by itself or by a section that is hidden, like the update check in the Store build).
bool shownOn(const QWidget* w, const QWidget* page, const QWidget* dialog)
{
    if (w->window() != dialog) {
        return false;
    }
    for (const QWidget* p = w; p; p = p->parentWidget()) {
        if (p->isHidden()) {
            return false;
        }
        if (p == page) {
            return true;
        }
    }
    return false;
}

} // namespace

// What on a page can be found: group titles, labelled settings (the label is the name, the tooltip is searched too),
// buttons and boxes with text, and the notes.
QList<SettingsDialog::SearchEntry> SettingsDialog::searchEntries(const QWidget* page) const
{
    QList<SearchEntry> out;
    QSet<const QWidget*> done;
    const auto add = [&out](const QString& name, const QString& text, QWidget* target) {
        if (!name.isEmpty()) {
            out.append({name, text, target});
        }
    };
    const QList<QWidget*> all = page->findChildren<QWidget*>();
    for (QWidget* w : all) {
        if (!shownOn(w, page, this)) {
            continue;
        }
        if (const auto* label = qobject_cast<const QLabel*>(w); label && label->buddy() && shownOn(label->buddy(), page, this)) {
            QWidget* target = label->buddy();
            const QString name = plainText(label->text());
            QString own;
            if (const auto* button = qobject_cast<const QAbstractButton*>(target)) {
                own = plainText(button->text());
            }
            add(name, name + QLatin1Char(' ') + own + QLatin1Char(' ') + plainText(target->toolTip()) + QLatin1Char(' ') +
                          plainText(label->toolTip()),
                target);
            done.insert(target);
            done.insert(label);
        }
    }
    for (QWidget* w : all) {
        if (done.contains(w) || !shownOn(w, page, this)) {
            continue;
        }
        if (const auto* box = qobject_cast<const QGroupBox*>(w)) {
            add(plainText(box->title()), plainText(box->title()), w);
        } else if (const auto* button = qobject_cast<const QAbstractButton*>(w)) {
            const QString name = plainText(button->text());
            add(name, name + QLatin1Char(' ') + plainText(button->toolTip()), w);
        } else if (const auto* label = qobject_cast<const QLabel*>(w)) {
            const QString text = plainText(label->text());
            if (!text.isEmpty() && !qobject_cast<const QAbstractButton*>(label->parentWidget())) {
                add(shortened(text), text + QLatin1Char(' ') + plainText(label->toolTip()), w);
            }
        }
    }
    return out;
}

void SettingsDialog::updateSearch()
{
    clearHighlights();
    m_hits.clear();
    m_results->clear();
    const QStringList terms = m_search->text().simplified().toCaseFolded().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QSet<int> pagesWithHits;
    if (terms.isEmpty()) {
        m_index.clear(); // the next search reads the pages again (rows may have been added meanwhile)
    } else {
        if (m_index.isEmpty()) { // once per search, not per keystroke: walking every page takes a while
            for (int i = 0; i < m_pages.size(); ++i) {
                const QString title = m_tabs->tabText(i);
                m_index.append({i, title, title.toCaseFolded(), nullptr, true});
                for (const SearchEntry& entry : searchEntries(m_pages.at(i))) {
                    m_index.append({i, entry.name, entry.text.toCaseFolded(), entry.target});
                }
            }
        }
        const auto matches = [&terms](const QString& folded) {
            return std::all_of(terms.begin(), terms.end(), [&folded](const QString& t) { return folded.contains(t); });
        };
        for (const IndexEntry& entry : std::as_const(m_index)) {
            if (!matches(entry.folded)) {
                continue;
            }
            // Only a match is checked: gone, or hidden since the search started?
            if (entry.isPage || (entry.target && shownOn(entry.target, m_pages.at(entry.page), this))) {
                m_hits.append({entry.page, m_tabs->tabText(entry.page), entry.name, entry.target});
            }
        }
    }
    for (const SearchHit& hit : std::as_const(m_hits)) {
        pagesWithHits.insert(hit.page);
    }
    // Pages without a match are dimmed (still reachable); those with one are bold.
    const bool searching = !terms.isEmpty();
    const QBrush dim = palette().brush(QPalette::Disabled, QPalette::Text);
    for (int i = 0; i < m_sidebar->count(); ++i) {
        QListWidgetItem* item = m_sidebar->item(i);
        const bool hit = pagesWithHits.contains(i);
        QFont font = m_sidebar->font();
        font.setBold(searching && hit);
        item->setFont(font);
        item->setForeground(searching && !hit ? dim : QBrush());
        item->setToolTip(searching && hit ? tr("%n match(es)", "", int(std::count_if(m_hits.begin(), m_hits.end(), [i](const SearchHit& h) { return h.page == i; })))
                                          : QString());
    }
    if (!searching) {
        m_content->setCurrentWidget(m_tabs);
        return;
    }
    for (int i = 0; i < m_hits.size(); ++i) {
        auto* item = new QListWidgetItem(QStringLiteral("%1  ›  %2").arg(m_hits.at(i).pageTitle, m_hits.at(i).name), m_results);
        item->setData(Qt::UserRole, i);
    }
    if (m_hits.isEmpty()) {
        auto* none = new QListWidgetItem(tr("No setting matches \"%1\"").arg(m_search->text().simplified()), m_results);
        none->setFlags(Qt::NoItemFlags);
    } else {
        m_results->setCurrentRow(0);
    }
    m_content->setCurrentWidget(m_results);
}

void SettingsDialog::clearHighlights()
{
    for (const auto& [outline, target] : std::as_const(m_highlights)) {
        delete outline.data();
    }
    m_highlights.clear();
}

// Each outline back on its setting (the page was resized, so the settings moved).
void SettingsDialog::moveHighlights()
{
    const int index = m_tabs->currentIndex();
    if (index < 0 || index >= m_pages.size()) {
        return;
    }
    const QWidget* page = m_pages.at(index);
    for (const auto& [outline, target] : std::as_const(m_highlights)) {
        if (outline && target && outline->parentWidget() == page) {
            outline->setGeometry(QRect(target->mapTo(page, QPoint(0, 0)), target->size()).adjusted(-3, -2, 3, 2));
        }
    }
}

// The page view; while the box holds text the matching settings of this page are outlined.
void SettingsDialog::showPage(int index)
{
    if (index < 0 || index >= m_tabs->count()) {
        return;
    }
    m_content->setCurrentWidget(m_tabs);
    if (m_tabs->currentIndex() != index) {
        m_tabs->setCurrentIndex(index);
    }
    placeHighlights();
}

void SettingsDialog::placeHighlights()
{
    clearHighlights();
    const int index = m_tabs->currentIndex();
    if (m_search->text().trimmed().isEmpty() || index < 0 || index >= m_pages.size() || m_content->currentWidget() != m_tabs) {
        return;
    }
    QWidget* page = m_pages.at(index);
    QSet<const QWidget*> seen;
    for (const SearchHit& hit : std::as_const(m_hits)) {
        if (hit.page != index || !hit.target || seen.contains(hit.target.data())) {
            continue;
        }
        seen.insert(hit.target.data());
        auto* outline = new SearchOutline(page);
        outline->show();
        outline->raise();
        m_highlights.append({outline, hit.target});
    }
    moveHighlights();
}

void SettingsDialog::goToHit(int index)
{
    if (index < 0 || index >= m_hits.size()) {
        return;
    }
    const SearchHit hit = m_hits.at(index);
    m_content->setCurrentWidget(m_tabs);
    m_tabs->setCurrentIndex(hit.page);
    QTimer::singleShot(0, this, [this, hit] { // after the page has been laid out
        placeHighlights();
        if (!hit.target) {
            return;
        }
        if (auto* area = qobject_cast<QScrollArea*>(m_tabs->widget(hit.page))) {
            area->ensureWidgetVisible(hit.target);
        }
        QWidget* focus = hit.target;
        if (focus->focusPolicy() == Qt::NoFocus) { // a row of boxes, a title: its first control
            for (QWidget* child : focus->findChildren<QWidget*>()) {
                if (child->focusPolicy() != Qt::NoFocus && child->isEnabled()) {
                    focus = child;
                    break;
                }
            }
        }
        if (focus->focusPolicy() != Qt::NoFocus && focus->isEnabled()) {
            focus->setFocus(Qt::OtherFocusReason);
        }
        placeHighlights();
    });
}

// Esc clears the search box first, and closes the window only when the box is already empty.
void SettingsDialog::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && m_search && !m_search->text().isEmpty()) {
        m_search->clear();
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

bool SettingsDialog::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
        if (watched == m_search) {
            if (enter) { // would press the dialog's OK button
                goToHit(m_hits.isEmpty() ? -1 : 0);
                return true;
            }
            if (key->key() == Qt::Key_Down && m_results->count() > 0 && m_content->currentWidget() == m_results) {
                m_results->setFocus();
                return true;
            }
        } else if (watched == m_results && enter) {
            if (const QListWidgetItem* item = m_results->currentItem(); item && (item->flags() & Qt::ItemIsEnabled)) {
                goToHit(item->data(Qt::UserRole).toInt());
            }
            return true;
        } else if (watched == m_sidebar && (enter || key->key() == Qt::Key_Tab || key->key() == Qt::Key_Right)) {
            // Into the page: the first control after the list that is on the shown page.
            showPage(m_sidebar->currentRow());
            const QWidget* page = m_tabs->currentWidget();
            QWidget* w = m_sidebar->nextInFocusChain();
            for (int guard = 0; w && w != m_sidebar && guard < 2000; w = w->nextInFocusChain(), ++guard) {
                if (page->isAncestorOf(w) && w->isVisibleTo(page) && w->isEnabled() && (w->focusPolicy() & Qt::TabFocus)) {
                    w->setFocus(Qt::TabFocusReason);
                    return true;
                }
            }
            return enter; // nothing to focus: Enter must still not close the window
        }
    } else if (event->type() == QEvent::Resize && !m_highlights.isEmpty() &&
               watched == m_pages.value(m_tabs->currentIndex())) {
        // The page that holds the outlines (not its scroll area) was resized: its settings moved. After the layout
        // has placed them; the outlines are only moved, which resizes nothing, so this does not come back.
        QTimer::singleShot(0, this, [this] { moveHighlights(); });
    }
    return QDialog::eventFilter(watched, event);
}

void SettingsDialog::setSelfTest(SelfTestSupport support)
{
    m_selfTest = std::move(support);
    m_selfTestButton->setEnabled(m_selfTest.create != nullptr);
}

void SettingsDialog::setLogViewer(const QString& path, LogWindow::TextCopier copyText)
{
    m_logPath = path;
    m_copyLog = std::move(copyText);
}

// The guide is the same text for everyone: nothing of this user's is in it.
void SettingsDialog::saveAiGuide()
{
    const QString path = m_guidePrompt ? m_guidePrompt(this)
                                       : QFileDialog::getSaveFileName(this, tr("Create the AI guide file"), QStringLiteral("CLIPITTO.md"),
                                                                      tr("Markdown (*.md)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    const QByteArray text = ai::guide().toUtf8();
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(text) != text.size()) {
        m_notify(this, tr("The guide could not be saved: %1").arg(file.errorString()));
    }
}

void SettingsDialog::openLog()
{
    if (!m_logWindow) {
        m_logWindow = new LogWindow(m_logPath, m_copyLog, this);
        m_logWindow->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_logWindow->show();
    m_logWindow->raise();
    m_logWindow->activateWindow();
}

void SettingsDialog::setUpdates(UpdateSupport support)
{
    m_updates = std::move(support);
    m_index.clear(); // a section may be shown or hidden below: the next search reads the pages again
    m_updateButton->setEnabled(m_updates.check != nullptr);
    m_updateButton->setVisible(!m_updates.hidden);
    m_updateAuto->setVisible(!m_updates.hidden);
    if (m_updatesGroup) {
        m_updatesGroup->setVisible(!m_updates.hidden); // no empty section where the check is off (the Store build)
    }
}

void SettingsDialog::setPhone(PhoneSupport support)
{
    m_phone = std::move(support);
    m_phoneButton->setEnabled(m_phone.open != nullptr);
}

void SettingsDialog::setPairedPhones(PairedPhonesSupport support)
{
    m_pairedPhones = std::move(support);
    // A paired phone gets every copy and the sealed passwords: whoever sits at an unlocked PC must not be able to pair one.
    m_pairedPhones.authorize = [this](QWidget* window, std::function<void()> proceed) {
        withMasterPassword(tr("pair a phone"), [proceed = std::move(proceed)](const QByteArray&) { proceed(); }, window);
    };
    m_pairedPhonesButton->setEnabled(m_pairedPhones.phones != nullptr);
}

void SettingsDialog::openSelfTest()
{
    if (!m_selfTest.create) {
        return;
    }
    if (!m_selfTestWindow) {
        m_selfTestWindow = new SelfTestWindow(m_selfTest, this);
        m_selfTestWindow->setAttribute(Qt::WA_DeleteOnClose);
        m_selfTestWindow->setModal(false);
    }
    m_selfTestWindow->show();
    m_selfTestWindow->raise();
    m_selfTestWindow->activateWindow();
    if (!m_selfTestWindow->isRunning()) {
        m_selfTestWindow->run();
    }
}

Config SettingsDialog::config() const
{
    if (m_imported) {
        return *m_imported;
    }
    Config c = m_config;
    c.theme = Theme(m_theme->currentData().toInt());
    c.recentCount = m_copies->value();
    c.scrollCount = m_scroll->value();
    c.searchResults = m_searchResults->value();
    c.maxHistory = m_kept->value();
    c.maxImages = m_images->value();
    c.ocrLanguages = m_ocrLanguages->text().trimmed();
    c.indexPictures = m_indexPictures->isChecked();
    c.searchAll = m_searchAll->isChecked();
    c.closeMatchesNewestOnly = m_closeNewestOnly->isChecked();
    c.keepFormatting = m_keepFormatting->isChecked();
    c.ignoreWhileGaming = m_ignoreWhileGaming->isChecked();
    c.autoGroup = m_autoGroup->isChecked();
    c.debugLog = m_debugLog->isChecked();
    c.updateCheckAuto = m_updateAuto->isChecked();
    c.copySound = m_copySound->isChecked();
    c.restoreClipboard = m_restoreClipboard->isChecked();
    c.aiAccess = m_aiAccess->isChecked();
    {
        QStringList ids;
        for (const QCheckBox* box : m_layoutBoxes) {
            if (box->isChecked()) {
                ids << box->property("layout").toString();
            }
        }
        // Unchanged from what the setting meant: keep it as it was (empty stays "the system language's").
        const QStringList before = texttransform::enabledLayouts(m_layoutsSetting, QLocale::system().bcp47Name());
        c.keyboardLayouts = ids == before ? m_layoutsSetting : (ids.isEmpty() ? QStringLiteral("none") : ids.join(QStringLiteral(", ")));
    }
    c.pasteAsText = pasteAsSetting(m_pasteAsText, m_config.pasteAsText);
    c.pasteAsPicture = pasteAsSetting(m_pasteAsPicture, m_config.pasteAsPicture);
    c.pasteAsOthers = m_pasteAsOthers->isChecked();
    c.previewLines = m_lines->value();
    c.favoritesLimit = m_favorites->value();
    c.hotkey = m_hotkey;
    c.popupPosition = PopupPosition(m_position->currentData().toInt());
    c.startFocus = StartFocus(m_startFocus->currentData().toInt());
    c.encryptHistory = m_encrypt->isChecked();
    c.pasteOnEnter = m_paste->isChecked();
    c.latestAfterPaste = m_latest->isChecked();
    c.quickPaste = m_quickPaste->isChecked();
    c.quickPasteKey = QuickPasteKey(m_quickPasteKey->currentData().toInt());
    c.quickPasteCount = m_quickPasteCount->value();
    c.quickPasteFrom = QuickPasteFrom(m_quickPasteFrom->currentData().toInt());
    c.pasteKeys = PasteKeys(m_pasteKeys->currentData().toInt());
    c.pasteKeysPerApp = m_pasteKeysPerApp->isChecked();
    c.pasteKeysApps.clear();
    for (const PasteKeyRule& rule : pasteKeysValues()) {
        if (pastekeys::validate(rule).isEmpty()) {
            c.pasteKeysApps << rule;
        }
    }
    c.ignoreCase = m_ignoreCase->isChecked();
    c.detectSecrets = m_detectSecrets->isChecked();
    c.detectPasswords = m_detectPasswords->isChecked();
    c.passwordRules.clear();
    for (const PasswordRule& rule : ruleValues()) {
        if (passwordrules::validate(rule).isEmpty()) {
            c.passwordRules << rule;
        }
    }
    c.passwordIgnoreBuiltin = m_ignoreBuiltin->isChecked();
    c.passwordIgnoreOff.clear();
    for (const QCheckBox* box : m_ignoreShapeBoxes) {
        if (!box->isChecked()) {
            c.passwordIgnoreOff << box->text();
        }
    }
    c.passwordIgnore.clear();
    for (const QString& rule : ignoreValues()) {
        if (passwordignore::validate(rule).isEmpty()) {
            c.passwordIgnore << rule;
        }
    }
    c.pasteOnceCodes = m_pasteOnceCodes->isChecked();
    c.appRules.clear();
    for (const AppRule& rule : appRuleValues()) {
        if (apprules::validate(rule).isEmpty()) {
            c.appRules << rule;
        }
    }
    c.autoForget.clear();
    for (const AutoForgetRule& rule : forgetValues()) {
        if (autoforget::validate(rule).isEmpty()) {
            c.autoForget << rule;
        }
    }
    c.passwordsPerNote = m_passwordsPerNote->isChecked();
    c.keepPasswords = m_keepPasswords->isChecked();
    c.passwordsInGroup = m_passwordsInGroup->isChecked();
    c.passwordAskNote = m_askNote->isChecked();
    c.lockOnScreenLock = m_lockOnScreenLock->isChecked();
    c.passwordUnlockMinutes = m_unlockMinutes->value();
    c.passwordClearSeconds = m_clearSeconds->value();
    c.pasteOnceClearSeconds = m_pasteOnceClearSeconds->value();
    c.panicKey = m_panicKey->isChecked();
    c.panicHotkey = m_panicHotkey;
    c.translateHotkey = m_translateHotkey;
    c.windowsHello = m_passwordSupport.keeper && m_passwordSupport.keeper->helloEnabled();
    c.syncEnabled = m_syncEnabled->isChecked();
    c.syncFolder = m_syncFolder->text().trimmed();
    c.syncDeviceName = m_syncName->text().trimmed();
    c.syncMaxCopies = m_syncMaxCopies->value();
    c.syncPictures = m_syncPictures->isChecked();
    c.syncPictureMaxKb = m_syncPictureKb->value();
    c.syncTombstoneDays = m_syncDays->value();
    if (m_keyword->hasAcceptableInput()) {
        c.passwordSearchKeyword = m_keyword->text();
    }
    return c;
}

void SettingsDialog::browseSyncFolder()
{
    const QString chosen = m_folderPrompt(this, m_syncFolder->text());
    if (!chosen.isEmpty()) {
        m_syncFolder->setText(QDir::toNativeSeparators(chosen));
    }
}

void SettingsDialog::setEncryptionSupport(const EncryptionSupport& encryption)
{
    // The explanation lives behind the (i); the window only says something when it's wrong.
    QString info = tr(kEncryptionNote).toHtmlEscaped();
    QString status;
    m_encrypt->setEnabled(encryption.available); // otherwise: the current state stays visible but unchangeable
    if (encryption.checking) {
        status = tr("Asking the system keyring…");
    } else if (!encryption.available) {
        status = tr("Not available on this system.");
        info = tr("<b>Not available:</b> %1").arg(encryption.reason.toHtmlEscaped()) + QStringLiteral("<br><br>") + info;
    }
    const bool warn = m_config.encryptHistory && !encryption.active;
    if (warn) {
        // The setting asks for it, the file is not: say so plainly, never let it look done.
        status = tr("<b>Currently NOT encrypted.</b>") + (encryption.available ? QString() : QLatin1Char(' ') + status);
        if (!encryption.problem.isEmpty()) {
            info = tr("<b>Last problem:</b> %1").arg(encryption.problem.toHtmlEscaped()) + QStringLiteral("<br><br>") + info;
        }
    }
    setInfo(m_encryptionInfo, info);
    m_encryptionStatus->setEnabled(warn); // a warning isn't dimmed
    setNote(m_encryptionStatus, status);
}

void SettingsDialog::setSyncAvailable(bool available, const QString& reason)
{
    m_syncSupport.checking = false;
    m_syncSupport.available = available;
    m_syncSupport.reason = reason;
    refreshSync();
}

void SettingsDialog::refreshSync()
{
    if (m_syncLookingUp) {
        return; // called from the events that run while the keyring is asked below
    }
    // The keyring is asked only once sync is on (or a folder is chosen): opening Settings must not touch it, because
    // that can show the keyring's unlock window or ClipItTo's note about it for a feature that is off.
    // Nor before the keyring is known to answer: the window would wait for it.
    const bool lookUp = m_syncSupport.available && !m_syncSupport.checking
        && ((m_syncEnabled && m_syncEnabled->isChecked()) || !m_syncFolder->text().trimmed().isEmpty());
    m_syncLookingUp = true;
    const bool has = lookUp && m_syncSupport.hasPassphrase && m_syncSupport.hasPassphrase();
    m_syncLookingUp = false;
    const QString problem = lookUp && !has && m_syncSupport.keyProblem ? m_syncSupport.keyProblem() : QString();
    const bool folder = !m_syncFolder->text().trimmed().isEmpty();
    m_syncPassphraseState->setText(m_syncSupport.checking ? tr("Asking the system keyring…")
                                   : !m_syncSupport.available
                                       ? tr("Needs the system keyring: %1").arg(m_syncSupport.reason)
                                   : has ? tr("Set (the key is kept in the system keyring)")
                                   : !problem.isEmpty() ? tr("Could not be checked: %1").arg(problem)
                                                        : tr("Not set"));
    m_syncSet->setText(has ? tr("Change…") : tr("Set…"));
    m_syncSet->setEnabled(m_syncSupport.available && m_syncSupport.setPassphrase && !m_syncBusy);
    m_syncRemove->setEnabled(has && !m_syncBusy);
    // Also when the keyring did not answer: Sync now is what asks it again at once.
    m_syncNowButton->setEnabled((has || !problem.isEmpty()) && folder && m_syncSupport.syncNow && !m_syncBusy);
    QString status = m_syncSupport.status ? m_syncSupport.status() : QString();
    if (m_syncBusy) {
        status = tr("Working out the key from the passphrase…");
    } else if (!has && problem.isEmpty() && status.isEmpty()) {
        status = tr("Choose the folder, then set the same sync passphrase on each PC.");
    }
    m_syncStatus->setText(status);
}

void SettingsDialog::setSyncPassphrase()
{
    if (!m_syncSupport.available || !m_syncSupport.setPassphrase || m_syncBusy) {
        return;
    }
    const QString folder = m_syncFolder->text().trimmed();
    if (folder.isEmpty()) {
        m_notify(this, tr("Choose the sync folder first: a passphrase that matches the other PCs' is found from the "
                          "files already in it."));
        return;
    }
    const bool change = m_syncSupport.hasPassphrase && m_syncSupport.hasPassphrase();
    std::optional<QString> typed = m_syncPrompt(this, change);
    if (!typed) {
        return;
    }
    if (typed->size() < kMinSyncPassphrase) {
        PasswordVault::wipe(*typed);
        m_notify(this, tr("The sync passphrase needs at least %1 characters.").arg(kMinSyncPassphrase));
        return;
    }
    QByteArray bytes = PasswordVault::passwordBytes(*typed); // wipes `typed`
    startSyncPassphrase(folder, std::move(bytes), /*startNew=*/false);
}

void SettingsDialog::startSyncPassphrase(const QString& folder, QByteArray bytes, bool startNew)
{
    QByteArray again = bytes; // for the second try, when the files in the folder need a new group
    m_syncBusy = true;
    refreshSync();
    m_syncSupport.setPassphrase(folder, std::move(bytes), startNew,
                                [this, self = QPointer<SettingsDialog>(this), folder, again = std::move(again),
                                 startNew](QString error, bool mismatch) mutable {
        if (!self) {
            PasswordVault::wipe(again);
            return;
        }
        m_syncBusy = false;
        refreshSync();
        if (error.isEmpty()) {
            PasswordVault::wipe(again);
            m_inform(this, tr("Sync passphrase set. Turn sync on and press Sync now."));
        } else if (mismatch && !startNew
                   && m_confirm(this, tr("The sync files in this folder do not open with this passphrase.\n\nStart a new "
                                         "sync group with it? Those files are then ignored (you can delete them), and "
                                         "every other PC must be given this passphrase too."))) {
            startSyncPassphrase(folder, std::move(again), /*startNew=*/true);
        } else {
            PasswordVault::wipe(again);
            m_notify(this, error);
        }
    });
}

void SettingsDialog::removeSyncPassphrase()
{
    if (!m_syncSupport.removePassphrase || m_syncBusy) {
        return;
    }
    if (!m_confirm(this, tr("Remove the sync passphrase from this PC? It stops syncing. The files in the folder and "
                            "your history stay as they are."))) {
        return;
    }
    m_syncSupport.removePassphrase();
    refreshSync();
}

void SettingsDialog::withMasterPassword(const QString& purpose, std::function<void(QByteArray password)> proceed, QWidget* over)
{
    const QPointer<QWidget> parent(over ? over : this);
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (!keeper || !keeper->isSetUp() || keeper->isOpen()) {
        proceed({});
        return;
    }
    std::optional<QString> typed = m_passwordPrompt(parent, tr("Master password (needed to %1):").arg(purpose));
    if (!typed) {
        return;
    }
    QByteArray bytes = PasswordVault::passwordBytes(*typed);
    QByteArray copy = bytes;
    m_busy = true;
    updatePasswordPage();
    keeper->unlock(std::move(bytes), [this, parent, proceed = std::move(proceed), copy = std::move(copy),
                                       self = QPointer<SettingsDialog>(this)](bool ok) mutable {
        if (!self) {
            PasswordVault::wipe(copy);
            return;
        }
        m_busy = false;
        updatePasswordPage();
        if (!ok) {
            PasswordVault::wipe(copy);
            m_notify(parent ? parent.data() : this, tr("Wrong master password."));
            return;
        }
        proceed(copy);
        PasswordVault::wipe(copy);
    });
}

void SettingsDialog::exportBackup()
{
    const backup::Parts parts{m_backupCopies->isChecked(), m_backupSettings->isChecked()};
    if (!parts.any()) {
        m_notify(this, tr("Tick what to export: copies, settings, or both."));
        return;
    }
    withMasterPassword(tr("export"), [this, parts](QByteArray password) {
        const QString path = m_filePrompt(this, /*save=*/true,
                                          QStringLiteral("clipitto-backup-%1.json").arg(QDate::currentDate().toString(Qt::ISODate)));
        if (path.isEmpty()) {
            return;
        }
        QString error;
        backup::PasswordExport mode = backup::PasswordExport::Encrypted;
        PasswordKeeper* keeper = m_passwordSupport.keeper;
        if (keeper && keeper->isOpen() && parts.copies && m_repo.countSecrets() > 0) {
            mode = m_confirm(this, tr("There is no master password, so password copies can only be exported as "
                                      "PLAIN TEXT: anyone who gets the file can read them.\n\nInclude the "
                                      "password copies in clear text? (No: export without them.)"))
                ? backup::PasswordExport::Clear
                : backup::PasswordExport::Omit;
        }
        // The settings to export are the ones in the dialog now.
        if (!backup::exportTo(path, m_repo, config(), keeper, parts, password, &error, mode)) {
            m_notify(this, error);
            return;
        }
        m_inform(this, tr("Exported to %1.").arg(path));
    });
}

void SettingsDialog::importBackup()
{
    withMasterPassword(tr("import"), [this](QByteArray password) {
        const QString path = m_filePrompt(this, /*save=*/false, QString());
        if (path.isEmpty()) {
            return;
        }
        const backup::Info info = backup::inspect(path);
        if (!info.valid) {
            m_notify(this, info.error);
            return;
        }
        finishImport(path, info, password);
    });
}

void SettingsDialog::finishImport(const QString& path, const backup::Info& info, const QByteArray& masterPassword)
{
    backup::Parts parts = info.parts;
    if (info.parts.copies && info.parts.settings) {
        const auto chosen = m_partsPrompt(this, info);
        if (!chosen || !chosen->any()) {
            return;
        }
        parts = *chosen;
    }

    // Password copies: they need a master password here and the backup's password.
    QByteArray backupPassword = masterPassword;
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (parts.copies && info.passwords > 0) {
        if (!keeper || !keeper->isSetUp()) {
            if (!m_confirm(this, tr("This backup has %n password copies, but no master password is set here, so "
                                    "they can't be imported. Import the rest?", nullptr, info.passwords))) {
                return;
            }
        } else if (!info.passwordsClear && (backupPassword.isEmpty() || !backup::passwordOpens(path, backupPassword))) {
            PasswordVault::wipe(backupPassword);
            std::optional<QString> typed =
                m_passwordPrompt(this, tr("The backup's password copies use another master password. Enter it:"));
            if (typed) {
                backupPassword = PasswordVault::passwordBytes(*typed);
            }
            if (!typed || !backup::passwordOpens(path, backupPassword)) {
                PasswordVault::wipe(backupPassword);
                if (!m_confirm(this, tr("The password copies can't be opened with that. Import the rest without them?"))) {
                    return;
                }
            }
        }
    }

    QString error;
    const Config here = config();
    const auto report = backup::importFrom(path, parts, m_repo, keeper, backupPassword, &error,
                                           backup::Limits{here.maxHistory, here.maxImages});
    PasswordVault::wipe(backupPassword);
    if (!report) {
        m_notify(this, error);
        return;
    }
    QStringList lines;
    if (parts.copies) {
        m_groupsChanged = true;
        lines << tr("%n copies added", nullptr, report->added)
              << tr("%n already there", nullptr, report->alreadyThere);
        if (report->passwordsAdded > 0) {
            lines << tr("%n password copies added", nullptr, report->passwordsAdded);
        }
        if (report->passwordsSkipped > 0) {
            lines << tr("%n password copies skipped", nullptr, report->passwordsSkipped);
        }
        if (report->leftOut > 0) {
            lines << tr("%n left out: the history is full (raise the limit in History & storage to import them)", nullptr,
                        report->leftOut);
        }
        reloadGroups();
        // The Passwords group's rule may have come with the copies.
        m_passwordsInRecent->setChecked(m_repo.groups().contains(PasswordKeeper::passwordsGroup()) &&
                                        !m_repo.groupHiddenFromRecent(PasswordKeeper::passwordsGroup()));
    }
    if (report->settings) {
        // What belongs to this computer stays as it is here.
        Config merged = *report->settings;
        const Config mine = config();
        merged.hotkey = mine.hotkey;
        merged.panicKey = mine.panicKey; // a file never turns the panic key on
        merged.panicHotkey = mine.panicHotkey;
        merged.translateHotkey = mine.translateHotkey;
        merged.backend = mine.backend;
        merged.encryptHistory = mine.encryptHistory;
        merged.windowsHello = mine.windowsHello;
        // Sync belongs to this computer too: its folder path, whether it is on, and its name in the other PCs' lists.
        merged.syncEnabled = mine.syncEnabled;
        merged.syncFolder = mine.syncFolder;
        merged.syncDeviceName = mine.syncDeviceName;
        m_imported = merged;
        lines << tr("settings imported");
    }
    m_inform(this, tr("Imported: %1.").arg(lines.join(tr(", "))));
    if (m_imported) {
        accept(); // the settings apply now
    }
}

void SettingsDialog::accept()
{
    if (m_passwordsInRecent->isEnabled()) {
        try {
            m_repo.setGroupHiddenFromRecent(PasswordKeeper::passwordsGroup(), !m_passwordsInRecent->isChecked());
        } catch (const db::DbError& err) {
            qWarning() << "saving the Recent setting failed:" << err.what();
        }
    }
    QDialog::accept();
}

QList<QSpinBox*> SettingsDialog::ruleSpinBoxes(int row) const
{
    const RuleRow& r = m_ruleRows.at(size_t(row));
    return {r.minLength, r.maxLength, r.lower, r.upper, r.digits, r.symbols};
}

void SettingsDialog::addRuleRow(const PasswordRule& rule)
{
    if (int(m_ruleRows.size()) >= passwordrules::kMaxRules) {
        return;
    }
    RuleRow r;
    r.row = new QWidget(m_rulesPanel);
    auto* v = new QVBoxLayout(r.row);
    v->setContentsMargins(0, 2, 0, 2);
    const auto spin = [&](int min, int max, int value) {
        auto* s = new QSpinBox(r.row);
        s->setRange(min, max);
        s->setValue(value);
        connect(s, &QSpinBox::valueChanged, this, &SettingsDialog::refreshRules);
        return s;
    };
    const int limit = passwordrules::kLengthLimit;
    r.minLength = spin(passwordrules::kMinLength, limit, std::max(rule.minLength, passwordrules::kMinLength));
    r.maxLength = spin(passwordrules::kMinLength, limit, std::max(rule.maxLength, passwordrules::kMinLength));
    r.lower = spin(0, limit, rule.lower);
    r.upper = spin(0, limit, rule.upper);
    r.digits = spin(0, limit, rule.digits);
    r.symbols = spin(0, limit, rule.symbols);
    r.end = new QCheckBox(tr("digits at the end"), r.row);
    r.end->setChecked(rule.digitsAtEnd);
    r.end->setToolTip(tr("The copy must end with a digit"));
    connect(r.end, &QCheckBox::toggled, this, &SettingsDialog::refreshRules);
    r.remove = new QPushButton(tr("Remove"), r.row);
    QWidget* rowWidget = r.row;
    connect(r.remove, &QPushButton::clicked, this, [this, rowWidget] { removeRuleRow(rowWidget); });
    r.title = new QLabel(r.row);

    auto* top = new QHBoxLayout;
    top->addWidget(r.title);
    top->addWidget(r.minLength);
    top->addWidget(new QLabel(tr("to"), r.row));
    top->addWidget(r.maxLength);
    top->addWidget(new QLabel(tr("characters"), r.row));
    top->addStretch(1);
    top->addWidget(r.remove);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(new QLabel(tr("at least:"), r.row));
    for (const auto& [label, box] : {std::pair{tr("lower case"), r.lower}, std::pair{tr("upper case"), r.upper},
                                     std::pair{tr("digits"), r.digits}, std::pair{tr("symbols"), r.symbols}}) {
        bottom->addWidget(new QLabel(label, r.row));
        bottom->addWidget(box);
    }
    bottom->addWidget(r.end);
    bottom->addStretch(1);
    v->addLayout(top);
    v->addLayout(bottom);
    m_rulesLayout->addWidget(r.row);
    m_ruleRows.push_back(r);
}

void SettingsDialog::removeRuleRow(QWidget* row)
{
    for (auto it = m_ruleRows.begin(); it != m_ruleRows.end(); ++it) {
        if (it->row == row) {
            m_ruleRows.erase(it);
            m_rulesLayout->removeWidget(row);
            row->hide();
            row->deleteLater();
            break;
        }
    }
    refreshRules();
}

QList<PasswordRule> SettingsDialog::ruleValues() const
{
    QList<PasswordRule> rules;
    for (const RuleRow& r : m_ruleRows) {
        PasswordRule rule;
        rule.minLength = r.minLength->value();
        rule.maxLength = r.maxLength->value();
        rule.lower = r.lower->value();
        rule.upper = r.upper->value();
        rule.digits = r.digits->value();
        rule.symbols = r.symbols->value();
        rule.digitsAtEnd = r.end->isChecked();
        rules << rule;
    }
    return rules;
}

void SettingsDialog::refreshRules()
{
    if (!m_rulesPanel || !m_ruleError) {
        return;
    }
    const QList<PasswordRule> rules = ruleValues();
    QStringList errors;
    for (qsizetype i = 0; i < rules.size(); ++i) {
        m_ruleRows[size_t(i)].title->setText(tr("Rule %1: length").arg(i + 1));
        const QString why = passwordrules::validate(rules.at(i));
        if (!why.isEmpty()) {
            errors << tr("Rule %1: %2.").arg(i + 1).arg(why);
        }
    }
    setNote(m_ruleError, errors.join(QLatin1Char(' ')));
    m_ruleError->setEnabled(true);
    showRulesSummary(m_rulesWindow, tr("%n rule(s)", "", int(rules.size())), !errors.isEmpty());
    m_addRule->setEnabled(rules.size() < passwordrules::kMaxRules);
    updateOkButton();
    refreshIgnore(); // its "Try it" verdict names the password rules too
    // "Try it": which rule keeps the sample. Only the verdict is shown, never the text.
    const QString sample = m_ruleTry->text();
    if (sample.isEmpty()) {
        setNote(m_ruleTryResult, QString());
    } else if (rules.isEmpty()) {
        setNote(m_ruleTryResult, tr("No rules yet."));
    } else {
        QString result;
        QStringList reasons;
        for (qsizetype i = 0; i < rules.size(); ++i) {
            if (!passwordrules::validate(rules.at(i)).isEmpty()) {
                continue;
            }
            const QString why = passwordrules::whyNot(rules.at(i), sample);
            if (why.isEmpty()) {
                result = tr("Kept as a password copy by rule %1.").arg(i + 1);
                break;
            }
            reasons << tr("rule %1: %2").arg(i + 1).arg(why);
        }
        setNote(m_ruleTryResult, result.isEmpty() ? tr("Not kept by your rules (%1).").arg(reasons.join(QStringLiteral("; ")))
                                                  : result);
    }
}

void SettingsDialog::addAppRulesEditor(QFormLayout* form, const Config& config)
{
    m_pasteOnceCodes = new QCheckBox(tr("Paste a copied 6-digit code only once"), this);
    m_pasteOnceCodes->setChecked(config.pasteOnceCodes);
    m_pasteOnceCodes->setToolTip(QStringLiteral("<p>%1</p>")
                                     .arg(tr("A new copy that is just six digits (also 123 456 or 123-456), such as a sign-in "
                                             "code, is marked Paste once: it leaves the history right after you paste it. "
                                             "Undo brings it back.")));
    form->addRow(QString(), m_pasteOnceCodes);

    m_appRulesPanel = new QWidget(this);
    auto* outer = new QVBoxLayout(m_appRulesPanel);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* intro = new QLabel(tr("What happens to text copied from a program from now on. Pictures are not affected. The name "
                                "is the one the program gives itself: in Windows the one Task Manager shows (\"Google "
                                "Chrome\"), on Linux its window class or app name, on macOS its name in the menu bar. "
                                "ClipItTo does not store which program a copy came from, except as the name of a password "
                                "copy. A program that closes or hides itself right after the copy can be missed. On "
                                "Wayland this needs GNOME with ClipItTo's extension."),
                             m_appRulesPanel);
    intro->setWordWrap(true);
    outer->addWidget(intro);
    m_appRulesLayout = new QVBoxLayout;
    outer->addLayout(m_appRulesLayout);
    m_addAppRule = new QPushButton(tr("Add a program"), m_appRulesPanel);
    m_addAppRule->setToolTip(tr("Up to %1 rules").arg(apprules::kMaxRules));
    connect(m_addAppRule, &QPushButton::clicked, this, [this] {
        addAppRuleRow(AppRule());
        refreshAppRules();
    });
    auto* add = new QHBoxLayout;
    add->addWidget(m_addAppRule);
    add->addStretch(1);
    outer->addLayout(add);
    m_appRulesError = new QLabel(m_appRulesPanel);
    m_appRulesError->setWordWrap(true);
    m_appRulesError->setStyleSheet(QStringLiteral("color: #c0392b;"));
    m_appRulesError->hide();
    outer->addWidget(m_appRulesError);
    m_appRulesWindow = addRulesWindow(form, tr("Copies from a program:"), tr("Rules for programs"), m_appRulesPanel, tr("Edit rules…"));
    for (const AppRule& rule : config.appRules) {
        addAppRuleRow(rule);
    }
    refreshAppRules();
}

void SettingsDialog::addAppRuleRow(const AppRule& rule)
{
    if (int(m_appRuleRows.size()) >= apprules::kMaxRules) {
        return;
    }
    AppRuleRow r;
    r.row = new QWidget(m_appRulesPanel);
    auto* h = new QHBoxLayout(r.row);
    h->setContentsMargins(0, 2, 0, 2);
    r.app = new QLineEdit(rule.app, r.row);
    r.app->setMaxLength(apprules::kMaxAppLength);
    r.app->setPlaceholderText(tr("program, e.g. Google Chrome"));
    r.app->setToolTip(tr("The whole name; letter case does not matter."));
    r.action = new QComboBox(r.row);
    r.action->addItem(tr("Paste once"), int(AppRule::Action::Once));
    r.action->addItem(tr("Forget after"), int(AppRule::Action::Forget));
    r.action->addItem(tr("Keep as a password"), int(AppRule::Action::Password));
    r.action->setItemData(2, tr("For a password app that does not mark its copies. Without a master password these copies are not kept."),
                          Qt::ToolTipRole);
    r.action->setCurrentIndex(int(rule.action));
    r.minutes = new QSpinBox(r.row);
    r.minutes->setRange(1, apprules::kMaxMinutes);
    r.minutes->setSuffix(tr(" min"));
    r.minutes->setValue(rule.minutes);
    r.remove = new QPushButton(tr("Remove"), r.row);
    QWidget* rowWidget = r.row;
    connect(r.remove, &QPushButton::clicked, this, [this, rowWidget] {
        std::erase_if(m_appRuleRows, [rowWidget](const AppRuleRow& other) { return other.row == rowWidget; });
        m_appRulesLayout->removeWidget(rowWidget);
        rowWidget->hide();
        rowWidget->deleteLater();
        refreshAppRules();
    });
    connect(r.app, &QLineEdit::textChanged, this, &SettingsDialog::refreshAppRules);
    connect(r.action, &QComboBox::currentIndexChanged, this, &SettingsDialog::refreshAppRules);
    h->addWidget(r.app, 1);
    h->addWidget(r.action);
    h->addWidget(r.minutes);
    h->addWidget(r.remove);
    m_appRulesLayout->addWidget(r.row);
    m_appRuleRows.push_back(r);
}

QList<AppRule> SettingsDialog::appRuleValues() const
{
    QList<AppRule> rules;
    for (const AppRuleRow& r : m_appRuleRows) {
        AppRule rule;
        rule.action = AppRule::Action(r.action->currentData().toInt());
        if (rule.action == AppRule::Action::Forget) {
            rule.minutes = r.minutes->value();
        }
        rule.app = r.app->text().simplified();
        rules << rule;
    }
    return rules;
}

void SettingsDialog::refreshAppRules()
{
    const QList<AppRule> rules = appRuleValues();
    QStringList errors;
    for (qsizetype i = 0; i < rules.size(); ++i) {
        m_appRuleRows[size_t(i)].minutes->setVisible(rules.at(i).action == AppRule::Action::Forget);
        const QString why = apprules::validate(rules.at(i));
        if (!why.isEmpty()) {
            errors << tr("Program rule %1: %2.").arg(i + 1).arg(why);
        }
    }
    setNote(m_appRulesError, errors.join(QLatin1Char(' ')));
    m_appRulesError->setEnabled(true);
    showRulesSummary(m_appRulesWindow, tr("%n rule(s)", "", int(rules.size())), !errors.isEmpty());
    m_addAppRule->setEnabled(rules.size() < apprules::kMaxRules);
    updateOkButton();
}

void SettingsDialog::addForgetRow(const AutoForgetRule& rule)
{
    if (int(m_forgetRows.size()) >= autoforget::kMaxRules) {
        return;
    }
    ForgetRow r;
    r.row = new QWidget(m_forgetPanel);
    auto* h = new QHBoxLayout(r.row);
    h->setContentsMargins(0, 2, 0, 2);
    r.type = new QComboBox(r.row);
    r.type->addItem(tr("Older than"), int(AutoForgetRule::Type::Age));
    r.type->addItem(tr("Text containing"), int(AutoForgetRule::Type::Contains));
    r.type->addItem(tr("Looks like a secret:"), int(AutoForgetRule::Type::Secret));
    r.type->setCurrentIndex(int(rule.type));
    r.amount = new QSpinBox(r.row);
    r.amount->setRange(1, rule.type == AutoForgetRule::Type::Age ? autoforget::kMaxDays : autoforget::kMaxMinutes);
    r.amount->setValue(rule.amount);
    r.unit = new QLabel(r.row);
    r.scope = new QComboBox(r.row);
    r.scope->addItem(tr("any copy"), int(AutoForgetRule::Scope::Any));
    r.scope->addItem(tr("text only"), int(AutoForgetRule::Scope::Text));
    r.scope->addItem(tr("pictures only"), int(AutoForgetRule::Scope::Picture));
    r.scope->setCurrentIndex(int(rule.scope));
    r.text = new QLineEdit(rule.text, r.row);
    r.text->setMaxLength(autoforget::kMaxTextLength);
    r.text->setPlaceholderText(tr("text to look for, e.g. Bearer "));
    r.text->setToolTip(tr("Letter case is ignored. Copies that contain this are removed after the time. At least "
                          "%1 characters; no double quote.").arg(autoforget::kMinTextLength));
    r.secret = new QComboBox(r.row);
    r.secret->addItem(tr("token, key or card number"), int(AutoForgetRule::SecretKind::Any));
    r.secret->addItem(tr("access token"), int(AutoForgetRule::SecretKind::Token));
    r.secret->addItem(tr("key"), int(AutoForgetRule::SecretKind::Key));
    r.secret->addItem(tr("card number"), int(AutoForgetRule::SecretKind::Card));
    r.secret->setCurrentIndex(int(rule.secret));
    r.remove = new QPushButton(tr("Remove"), r.row);
    QWidget* rowWidget = r.row;
    connect(r.remove, &QPushButton::clicked, this, [this, rowWidget] { removeForgetRow(rowWidget); });
    connect(r.type, &QComboBox::currentIndexChanged, this, &SettingsDialog::refreshForget);
    connect(r.amount, &QSpinBox::valueChanged, this, &SettingsDialog::refreshForget);
    connect(r.scope, &QComboBox::currentIndexChanged, this, &SettingsDialog::refreshForget);
    connect(r.text, &QLineEdit::textChanged, this, &SettingsDialog::refreshForget);
    connect(r.secret, &QComboBox::currentIndexChanged, this, &SettingsDialog::refreshForget);
    h->addWidget(r.type);
    h->addWidget(r.text, 1);
    h->addWidget(r.secret);
    h->addWidget(r.amount);
    h->addWidget(r.unit);
    h->addWidget(r.scope);
    h->addStretch(1);
    h->addWidget(r.remove);
    m_forgetLayout->addWidget(r.row);
    m_forgetRows.push_back(r);
}

void SettingsDialog::removeForgetRow(QWidget* row)
{
    for (auto it = m_forgetRows.begin(); it != m_forgetRows.end(); ++it) {
        if (it->row == row) {
            m_forgetRows.erase(it);
            m_forgetLayout->removeWidget(row);
            row->hide();
            row->deleteLater();
            break;
        }
    }
    refreshForget();
}

QList<AutoForgetRule> SettingsDialog::forgetValues() const
{
    QList<AutoForgetRule> rules;
    for (const ForgetRow& r : m_forgetRows) {
        AutoForgetRule rule;
        rule.type = AutoForgetRule::Type(r.type->currentData().toInt());
        rule.amount = r.amount->value();
        if (rule.type == AutoForgetRule::Type::Age) {
            rule.scope = AutoForgetRule::Scope(r.scope->currentData().toInt());
        } else if (rule.type == AutoForgetRule::Type::Contains) {
            rule.text = r.text->text();
        } else {
            rule.secret = AutoForgetRule::SecretKind(r.secret->currentData().toInt());
        }
        rules << rule;
    }
    return rules;
}

void SettingsDialog::refreshForget()
{
    if (!m_forgetPanel || !m_forgetError) {
        return;
    }
    const QList<AutoForgetRule> rules = forgetValues();
    QStringList errors;
    for (qsizetype i = 0; i < rules.size(); ++i) {
        ForgetRow& r = m_forgetRows[size_t(i)];
        const auto type = rules.at(i).type;
        const bool age = type == AutoForgetRule::Type::Age;
        // A day count goes up to kMaxDays, a minute count to kMaxMinutes (the spin box follows the kind).
        const int limit = age ? autoforget::kMaxDays : autoforget::kMaxMinutes;
        if (r.amount->maximum() != limit) {
            r.amount->setMaximum(limit);
        }
        r.unit->setText(age ? tr("days since last used") : tr("minutes after the copy"));
        r.scope->setVisible(age);
        r.text->setVisible(type == AutoForgetRule::Type::Contains);
        r.secret->setVisible(type == AutoForgetRule::Type::Secret);
        const QString why = autoforget::validate(rules.at(i));
        if (!why.isEmpty()) {
            errors << tr("Auto-forget rule %1: %2.").arg(i + 1).arg(why);
        }
    }
    setNote(m_forgetError, errors.join(QLatin1Char(' ')));
    m_forgetError->setEnabled(true);
    showRulesSummary(m_forgetWindow, tr("%n rule(s)", "", int(rules.size())), !errors.isEmpty());
    m_addForget->setEnabled(rules.size() < autoforget::kMaxRules);
    updateOkButton();
}

// A rules editor in its own window: the page only has the row "Label:  [Edit…]  2 rules". The window is created now (so
// every widget exists and config() reads it as before) and is opened by the button.
SettingsDialog::RulesWindow SettingsDialog::addRulesWindow(QFormLayout* form, const QString& label, const QString& title,
                                                           QWidget* panel, const QString& buttonText)
{
    RulesWindow w;
    w.dialog = new QDialog(this);
    w.dialog->setWindowTitle(title);
    auto* layout = new QVBoxLayout(w.dialog);
    layout->addWidget(panel, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, w.dialog);
    connect(buttons, &QDialogButtonBox::rejected, w.dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::accepted, w.dialog, &QDialog::accept);
    layout->addWidget(buttons);
    w.dialog->setMinimumWidth(600);
    w.button = new QPushButton(buttonText, this);
    w.button->setAutoDefault(false);
    QDialog* dialog = w.dialog;
    connect(w.button, &QPushButton::clicked, this, [dialog] {
        dialog->open();
        dialog->raise();
    });
    w.summary = new QLabel(this);
    w.summary->setEnabled(false); // dim
    auto* row = new QHBoxLayout;
    row->addWidget(w.button);
    row->addWidget(w.summary, 1);
    auto* labelWidget = new QLabel(label, this);
    labelWidget->setBuddy(w.button);
    form->addRow(labelWidget, row);
    return w;
}

void SettingsDialog::showRulesSummary(const RulesWindow& window, const QString& text, bool problem)
{
    if (!window.summary) {
        return;
    }
    if (problem) { // the editor's own message is in the window; the page must not hide that OK is waiting for a fix
        window.summary->setEnabled(true);
        window.summary->setStyleSheet(QStringLiteral("color: #c0392b;"));
        window.summary->setText(tr("A rule is not valid: open the editor to fix it."));
    } else {
        window.summary->setEnabled(false);
        window.summary->setStyleSheet(QString());
        window.summary->setText(text);
    }
}

void SettingsDialog::updateOkButton()
{
    // Each editor can hold an error: OK waits for all of them.
    bool fine = true;
    for (const QLabel* error : {m_ruleError, m_forgetError, m_pasteKeysError, m_ignoreError, m_appRulesError}) {
        // The paste keys rules are not saved while their switch is off: their errors do not count then.
        const bool ignored = error == m_pasteKeysError && m_pasteKeysPerApp && !m_pasteKeysPerApp->isChecked();
        fine = fine && (ignored || !error || error->text().isEmpty());
    }
    if (QPushButton* ok = m_buttons ? m_buttons->button(QDialogButtonBox::Ok) : nullptr) {
        ok->setEnabled(fine);
    }
}

void SettingsDialog::addPasteKeysRow(const PasteKeyRule& rule)
{
    if (int(m_pasteKeysRows.size()) >= pastekeys::kMaxRules) {
        return;
    }
    PasteKeysRow r;
    r.row = new QWidget(m_pasteKeysPanel);
    auto* h = new QHBoxLayout(r.row);
    h->setContentsMargins(0, 2, 0, 2);
    r.pattern = new QLineEdit(rule.pattern, r.row);
    r.pattern->setMaxLength(pastekeys::kMaxPatternLength);
    r.pattern->setPlaceholderText(tr("program, e.g. WindowsTerminal.exe, XTerm or org.gnome.Terminal"));
    r.pattern->setToolTip(tr("The executable name (Windows), the window class (X11) or the app id (GNOME). Letter "
                             "case and a trailing .exe do not matter; * matches any text."));
    r.chord = new QComboBox(r.row);
    for (const PasteKeys keys : {PasteKeys::CtrlV, PasteKeys::ShiftInsert, PasteKeys::CtrlShiftV}) {
        r.chord->addItem(pastekeys::chordName(keys), int(keys));
    }
    r.chord->setCurrentIndex(r.chord->findData(int(rule.keys)));
    r.remove = new QPushButton(tr("Remove"), r.row);
    r.remove->setAutoDefault(false);
    QWidget* rowWidget = r.row;
    connect(r.remove, &QPushButton::clicked, this, [this, rowWidget] { removePasteKeysRow(rowWidget); });
    connect(r.pattern, &QLineEdit::textChanged, this, &SettingsDialog::refreshPasteKeys);
    connect(r.chord, &QComboBox::currentIndexChanged, this, &SettingsDialog::refreshPasteKeys);
    h->addWidget(r.pattern, 1);
    h->addWidget(r.chord);
    h->addWidget(r.remove);
    m_pasteKeysLayout->addWidget(r.row);
    m_pasteKeysRows.push_back(r);
}

void SettingsDialog::removePasteKeysRow(QWidget* row)
{
    for (auto it = m_pasteKeysRows.begin(); it != m_pasteKeysRows.end(); ++it) {
        if (it->row == row) {
            m_pasteKeysRows.erase(it);
            m_pasteKeysLayout->removeWidget(row);
            row->hide();
            row->deleteLater();
            break;
        }
    }
    refreshPasteKeys();
}

QList<PasteKeyRule> SettingsDialog::pasteKeysValues() const
{
    QList<PasteKeyRule> rules;
    for (const PasteKeysRow& r : m_pasteKeysRows) {
        PasteKeyRule rule;
        rule.pattern = r.pattern->text().trimmed();
        rule.keys = PasteKeys(r.chord->currentData().toInt());
        rules << rule;
    }
    return rules;
}

void SettingsDialog::refreshPasteKeys()
{
    if (!m_pasteKeysPanel || !m_pasteKeysError) {
        return;
    }
    const QList<PasteKeyRule> rules = pasteKeysValues();
    QStringList errors;
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const QString why = pastekeys::validate(rules.at(i));
        if (!why.isEmpty()) {
            errors << tr("Program %1: %2.").arg(i + 1).arg(why);
        }
    }
    setNote(m_pasteKeysError, errors.join(QLatin1Char(' ')));
    m_pasteKeysError->setEnabled(true);
    showRulesSummary(m_pasteKeysWindow, tr("%n program(s)", "", int(rules.size())), !errors.isEmpty());
    m_addPasteKeys->setEnabled(rules.size() < pastekeys::kMaxRules);
    updateOkButton();
}

void SettingsDialog::addIgnoreRow(const QString& rule)
{
    if (int(m_ignoreRows.size()) >= passwordignore::kMaxRules) {
        return;
    }
    IgnoreRow r;
    r.row = new QWidget(m_ignorePanel);
    auto* h = new QHBoxLayout(r.row);
    h->setContentsMargins(0, 2, 0, 2);
    r.text = new QLineEdit(rule, r.row);
    r.text->setMaxLength(passwordignore::kMaxRuleLength);
    r.text->setPlaceholderText(tr("e.g. %appdata%*   or   C:\\work\\*"));
    r.text->setToolTip(tr("The whole copy must match. * stands for any text, letter case does not matter."));
    r.remove = new QPushButton(tr("Remove"), r.row);
    r.remove->setAutoDefault(false);
    QWidget* rowWidget = r.row;
    connect(r.remove, &QPushButton::clicked, this, [this, rowWidget] { removeIgnoreRow(rowWidget); });
    connect(r.text, &QLineEdit::textChanged, this, &SettingsDialog::refreshIgnore);
    h->addWidget(r.text, 1);
    h->addWidget(r.remove);
    m_ignoreLayout->addWidget(r.row);
    m_ignoreRows.push_back(r);
}

void SettingsDialog::removeIgnoreRow(QWidget* row)
{
    for (auto it = m_ignoreRows.begin(); it != m_ignoreRows.end(); ++it) {
        if (it->row == row) {
            m_ignoreRows.erase(it);
            m_ignoreLayout->removeWidget(row);
            row->hide();
            row->deleteLater();
            break;
        }
    }
    refreshIgnore();
}

QStringList SettingsDialog::ignoreShapesOff() const
{
    QStringList off;
    for (const QCheckBox* box : m_ignoreShapeBoxes) {
        if (!box->isChecked()) {
            off << box->text();
        }
    }
    return off;
}

QStringList SettingsDialog::ignoreValues() const
{
    QStringList rules;
    for (const IgnoreRow& r : m_ignoreRows) {
        rules << passwordignore::normalize(r.text->text());
    }
    return rules;
}

void SettingsDialog::refreshIgnore()
{
    if (!m_ignorePanel || !m_ignoreError || !m_ignoreTry || !m_ignoreWindow.dialog) {
        return;
    }
    const QStringList rules = ignoreValues();
    QStringList errors;
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const QString why = passwordignore::validate(rules.at(i));
        if (!why.isEmpty()) {
            errors << tr("Text %1: %2.").arg(i + 1).arg(why); // never quotes the text
        }
    }
    setNote(m_ignoreError, errors.join(QLatin1Char(' ')));
    m_ignoreError->setEnabled(true);
    showRulesSummary(m_ignoreWindow,
                     (m_ignoreBuiltin->isChecked() ? tr("built-in on, %n of yours", "", int(rules.size()))
                                                   : tr("built-in off, %n of yours", "", int(rules.size()))),
                     !errors.isEmpty());
    m_addIgnore->setEnabled(rules.size() < passwordignore::kMaxRules);
    updateOkButton();

    // "Try it": what would happen to the sample. Only the verdict is shown, never the text; nothing is stored or logged.
    const QString sample = m_ignoreTry->text();
    if (sample.isEmpty()) {
        setNote(m_ignoreTryResult, QString());
        return;
    }
    if (m_detectSecrets->isChecked()) {
        const QString kind = secretscan::kindOf(sample);
        if (!kind.isEmpty()) {
            setNote(m_ignoreTryResult, tr("Kept as a password copy: it looks like a %1 (never ignored).").arg(kind));
            return;
        }
    }
    const passwordignore::Verdict verdict = passwordignore::check(m_ignoreBuiltin->isChecked(), rules, sample, ignoreShapesOff());
    if (verdict.kind == passwordignore::Verdict::Kind::Rule) {
        setNote(m_ignoreTryResult, tr("Ignored by your rule %1: not taken as a password.").arg(verdict.rule + 1));
        return;
    }
    if (verdict.kind == passwordignore::Verdict::Kind::Builtin) {
        setNote(m_ignoreTryResult, tr("Ignored: %1 (built-in shape). Not taken as a password.").arg(verdict.shape));
        return;
    }
    const QList<PasswordRule> passwordRules = ruleValues();
    for (qsizetype i = 0; i < passwordRules.size(); ++i) {
        if (passwordrules::validate(passwordRules.at(i)).isEmpty() && passwordrules::matches(passwordRules.at(i), sample)) {
            setNote(m_ignoreTryResult, tr("Kept as a password copy by password rule %1.").arg(i + 1));
            return;
        }
    }
    if (m_detectPasswords->isChecked() && secretscan::looksLikeGeneratedPassword(sample)) {
        setNote(m_ignoreTryResult, tr("Kept as a password copy: it looks like a generated password."));
        return;
    }
    setNote(m_ignoreTryResult, tr("Not taken as a password."));
}

void SettingsDialog::updatePasswordDependents()
{
    // Only a password copy that is in the Passwords group can be kept out of Recent.
    m_passwordsInRecent->setEnabled(m_passwordsInGroup->isEnabled() && m_passwordsInGroup->isChecked());
}

void SettingsDialog::updatePasswordPage()
{
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    const bool setUp = keeper && keeper->isSetUp();
    const bool open = setUp && keeper->isOpen();
    if (!keeper) {
        m_masterStatus->setText(tr("Not available here."));
    } else if (!setUp) {
        m_masterStatus->setText(tr("Not set: password copies are not kept."));
    } else {
        qint64 count = 0;
        try {
            count = m_repo.countSecrets();
        } catch (const db::DbError&) {
        }
        m_masterStatus->setText(open ? tr("None (not secure). %n password copies kept.", nullptr, int(count))
                                     : tr("Set. %n password copies kept.", nullptr, int(count)));
    }
    m_setMaster->setText(setUp && !open ? tr("Change…") : tr("Set…"));
    m_setMaster->setEnabled(keeper && !m_busy);
    m_removeMaster->setText(open ? tr("Turn off…") : tr("Remove…"));
    m_removeMaster->setEnabled(setUp && !m_busy);
    m_resetMaster->setVisible(setUp && !open && keeper->helloEnabled() && m_passwordSupport.helloUnlock);
    m_resetMaster->setEnabled(!m_busy);
    m_useOpen->setVisible(!setUp);
    m_useOpen->setEnabled(keeper && !m_busy);
    m_openWarning->setVisible(open);
    m_askNote->setEnabled(setUp);
    m_lockOnScreenLock->setEnabled(setUp);
    m_detectSecrets->setEnabled(setUp);
    m_detectPasswords->setEnabled(setUp);
    m_rulesPanel->setEnabled(setUp);
    m_rulesWindow.button->setEnabled(setUp);
    m_ignorePanel->setEnabled(setUp);
    m_ignoreWindow.button->setEnabled(setUp);
    m_passwordsPerNote->setEnabled(setUp);
    for (QWidget* w : {static_cast<QWidget*>(m_keepPasswords), static_cast<QWidget*>(m_passwordsInGroup),
                       static_cast<QWidget*>(m_unlockMinutes), static_cast<QWidget*>(m_clearSeconds),
                       static_cast<QWidget*>(m_keyword)}) {
        w->setEnabled(setUp);
    }
    updatePasswordDependents();
    const QSignalBlocker block(m_hello);
    m_hello->setChecked(setUp && keeper->helloEnabled());
    m_hello->setEnabled(setUp && !open && m_passwordSupport.helloAvailable && m_passwordSupport.setHello && !m_busy);
}

void SettingsDialog::useWithoutMasterPassword()
{
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (!keeper || keeper->isSetUp() || m_busy) {
        return;
    }
    if (!m_confirm(this, tr("NOT SECURE. Without a master password your password copies are only hidden in the "
                            "list. Anyone who can read your history file or use your account can read them, and "
                            "an export can contain them as plain text.\n\nKeep password copies without a master "
                            "password anyway? You can set a master password later."))) {
        return;
    }
    m_busy = true;
    updatePasswordPage();
    keeper->useWithoutMasterPassword([this, self = QPointer<SettingsDialog>(this)](bool ok) {
        if (!self) {
            return;
        }
        m_busy = false;
        updatePasswordPage();
        if (!ok) {
            m_notify(this, tr("Could not turn this on."));
        }
    });
}

QString SettingsDialog::helloLabel() const
{
    return m_passwordSupport.helloName.isEmpty() ? tr("Windows Hello") : m_passwordSupport.helloName;
}

void SettingsDialog::resetMasterPassword()
{
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (!keeper || !keeper->isSetUp() || keeper->isOpen() || !keeper->helloEnabled() || !m_passwordSupport.helloUnlock
        || m_busy) {
        return;
    }
    m_busy = true;
    updatePasswordPage();
    m_passwordSupport.helloUnlock([this, keeper, self = QPointer<SettingsDialog>(this)](bool unlocked) {
        if (!self) {
            return;
        }
        m_busy = false;
        updatePasswordPage();
        if (!unlocked) {
            m_notify(this, tr("%1 did not unlock the passwords.").arg(helloLabel()));
            return;
        }
        std::optional<MasterPasswordAnswer> answer = m_masterPrompt(this, /*change=*/false);
        if (!answer) {
            return;
        }
        QByteArray chosen = PasswordVault::passwordBytes(answer->chosen);
        m_busy = true;
        updatePasswordPage();
        keeper->resetMasterPassword(std::move(chosen), [this, self](bool ok) {
            if (!self) {
                return;
            }
            m_busy = false;
            updatePasswordPage();
            if (ok) {
                m_inform(this, tr("Master password replaced. Your password copies are kept; turn %1 on "
                                  "again to use it with the new one.").arg(helloLabel()));
            } else {
                m_notify(this, tr("Could not replace the master password."));
            }
        });
    });
}

void SettingsDialog::setMasterPassword()
{
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (!keeper || (keeper->isSetUp() && !keeper->isOpen()) || m_busy) {
        return;
    }
    const bool fromOpen = keeper->isOpen();
    std::optional<MasterPasswordAnswer> answer = m_masterPrompt(this, /*change=*/false);
    if (!answer) {
        return;
    }
    QByteArray chosen = PasswordVault::passwordBytes(answer->chosen);
    m_busy = true;
    updatePasswordPage();
    const auto finished = [this, self = QPointer<SettingsDialog>(this)](bool ok) {
        if (!self) {
            return;
        }
        m_busy = false;
        updatePasswordPage();
        if (ok) {
            m_inform(this, tr("Master password set. Copies marked by password managers are kept, encrypted, "
                              "from now on."));
        } else {
            m_notify(this, tr("Could not set the master password."));
        }
    };
    if (fromOpen) { // the existing password copies move to the new password
        keeper->changeMasterPassword(PasswordKeeper::openPassword(), std::move(chosen), finished);
    } else {
        keeper->setMasterPassword(std::move(chosen), finished);
    }
}

void SettingsDialog::changeMasterPassword()
{
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (!keeper || !keeper->isSetUp() || m_busy) {
        return;
    }
    std::optional<MasterPasswordAnswer> answer = m_masterPrompt(this, /*change=*/true);
    if (!answer) {
        return;
    }
    QByteArray current = PasswordVault::passwordBytes(answer->current);
    QByteArray chosen = PasswordVault::passwordBytes(answer->chosen);
    m_busy = true;
    updatePasswordPage();
    keeper->changeMasterPassword(std::move(current), std::move(chosen), [this, self = QPointer<SettingsDialog>(this)](bool ok) {
        if (!self) {
            return;
        }
        m_busy = false;
        updatePasswordPage();
        if (ok) {
            m_inform(this, tr("Master password changed. Every password copy now uses a new key%1.")
                               .arg(m_passwordSupport.helloAvailable ? tr("; turn %1 on again to use it").arg(helloLabel())
                                                                     : QString()));
        } else {
            m_notify(this, tr("The current master password is not right."));
        }
    });
}

void SettingsDialog::removeMasterPassword()
{
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (!keeper || !keeper->isSetUp() || m_busy) {
        return;
    }
    qint64 count = 0;
    try {
        count = m_repo.countSecrets();
    } catch (const db::DbError&) {
    }
    const QString question = keeper->isOpen()
        ? tr("Stop keeping password copies and delete all %n of them? This can't be undone.", nullptr, int(count))
        : tr("Remove the master password and delete all %n password copies? This can't be undone.", nullptr, int(count));
    if (!m_confirm(this, question)) {
        return;
    }
    if (keeper->helloEnabled() && m_passwordSupport.setHello) {
        m_passwordSupport.setHello(false, [](const QString&) {}); // its Windows Hello key goes too
    }
    keeper->reset();
    updatePasswordPage();
}

void SettingsDialog::onHelloToggled(bool on)
{
    PasswordKeeper* keeper = m_passwordSupport.keeper;
    if (!keeper || !m_passwordSupport.setHello || m_busy) {
        return;
    }
    const auto apply = [this, on, self = QPointer<SettingsDialog>(this)] {
        if (!self) {
            return;
        }
        m_busy = true;
        updatePasswordPage();
        m_passwordSupport.setHello(on, [this, self](const QString& error) {
            if (!self) {
                return;
            }
            m_busy = false;
            updatePasswordPage();
            if (!error.isEmpty()) {
                m_notify(this, tr("%1: %2").arg(helloLabel(), error));
            }
        });
    };
    if (!on || keeper->isUnlocked()) {
        apply();
        return;
    }
    // Turning it on wraps the unlocked key: unlock first.
    std::optional<QString> password = m_passwordPrompt(this, tr("Master password:"));
    if (!password) {
        updatePasswordPage(); // unchecks it again
        return;
    }
    QByteArray bytes = PasswordVault::passwordBytes(*password);
    m_busy = true;
    updatePasswordPage();
    keeper->unlock(std::move(bytes), [this, apply, self = QPointer<SettingsDialog>(this)](bool ok) {
        if (!self) {
            return;
        }
        m_busy = false;
        if (ok) {
            apply();
        } else {
            updatePasswordPage();
            m_notify(this, tr("Wrong master password."));
        }
    });
}

void SettingsDialog::onShortcutEdited()
{
    const QKeySequence sequence = m_shortcut->keySequence();
    if (sequence.isEmpty()) {
        return;
    }
    // One key combination is a shortcut; QKeySequenceEdit would record up to four.
    const QKeySequence first(sequence[0]);
    if (sequence.count() > 1) {
        QSignalBlocker block(m_shortcut);
        m_shortcut->setKeySequence(first);
    }
    const auto parsed = parseHotkey(recordedShortcut(first, m_shortcutWin));
    const auto keepWinButton = qScopeGuard([this] { syncWinKeyButton(m_shortcutWin, m_shortcut, m_hotkey); });
    if (parsed && !m_panicHotkey.isEmpty() && parsed->canonical == m_panicHotkey) {
        QSignalBlocker block(m_shortcut);
        m_shortcut->setKeySequence(sequenceFor(m_hotkey));
        setNote(m_shortcutStatus, tr("%1 is the panic shortcut: choose another one. Keeping %2.")
                                      .arg(parsed->canonical, m_hotkey));
    } else if (const QString problem = parsed ? shortcutProblem(parsed->canonical, m_hotkey) : QString(); !problem.isEmpty()) {
        QSignalBlocker block(m_shortcut);
        m_shortcut->setKeySequence(sequenceFor(m_hotkey));
        setNote(m_shortcutStatus, tr("%1 Keeping %2.").arg(problem, m_hotkey));
        if (m_canTakeWinV && parsed->canonical == QLatin1String("Win+V")) {
            QTimer::singleShot(0, this, [this] { askForWinV(); }); // not from inside the key press
        }
    } else if (parsed) {
        m_hotkey = parsed->canonical;
        const bool givesWinVBack = m_canTakeWinV && m_hotkeyAtOpen == QLatin1String("Win+V") && m_hotkey != m_hotkeyAtOpen;
        setNote(m_shortcutStatus, tr("Opens the popup: %1").arg(m_hotkey)
                                      + (givesWinVBack ? QLatin1Char(' ') + tr("Windows gets its own Win+V back after you press OK, "
                                                                              "sign out and sign in again.")
                                                       : QString()));
    } else {
#ifdef Q_OS_MACOS
        const QString modifiers = tr("Control, Option, Shift or Command");
#elif defined(Q_OS_WIN)
        const QString modifiers = tr("Ctrl, Alt, Shift or Win");
#else
        const QString modifiers = tr("Ctrl, Alt, Shift or Super");
#endif
        setNote(m_shortcutStatus, tr("%1 can't be used: use %2 with a letter, digit, "
                                     "F-key or ` - = [ ] ; ' , . /. Keeping %3.")
                                      .arg(shownSequence(first), modifiers, m_hotkey));
    }
}

#ifdef Q_OS_WIN
QToolButton* SettingsDialog::makeWinKeyButton(const QString& current)
{
    auto* button = new QToolButton(this);
    button->setText(tr("+ Win"));
    button->setCheckable(true);
    button->setChecked(hasWinKey(current));
    button->setToolTip(QStringLiteral("<p>%1</p>")
                           .arg(tr("Adds the Windows key to the shortcut. Windows keeps most Win key presses for itself, "
                                   "so the box may not see it: turn this on and press the rest (for example Shift+V, or "
                                   "just V). Some Win shortcuts belong to Windows, such as Win+E, and can't be used; for Win+V "
                                   "ClipItTo can turn Windows' own off.")));
    return button;
}
#endif

// Win+V was chosen while Windows holds it. Nothing changes in Windows before OK saves the settings.
void SettingsDialog::askForWinV()
{
    if (!m_confirm(this, tr("Use Win+V for ClipItTo?\n\nWindows uses Win+V for its own clipboard history. ClipItTo can turn "
                            "that shortcut off for your Windows user. It comes back when you choose another shortcut here, or "
                            "uninstall ClipItTo.\n\nAfter you press OK in Settings, sign out of Windows and in again. Until "
                            "then, %1 keeps opening ClipItTo.").arg(m_untilWinV))) {
        return;
    }
    m_hotkey = QStringLiteral("Win+V");
    {
        QSignalBlocker block(m_shortcut);
        m_shortcut->setKeySequence(sequenceFor(m_hotkey));
    }
    syncWinKeyButton(m_shortcutWin, m_shortcut, m_hotkey);
    showWinVSignOutNote(false);
}

// Under the shortcut box, from choosing Win+V until it works (also when Settings is opened again meanwhile).
void SettingsDialog::showWinVSignOutNote(bool saved)
{
    const QString text = saved ? tr("<b>One sign-out needed:</b> Windows lets go of Win+V after you sign out and sign in again. "
                                    "Until then, %1 opens ClipItTo.")
                               : tr("<b>One sign-out needed:</b> press OK, then sign out of Windows and sign in again. Windows "
                                    "lets go of Win+V only then. Until then, %1 opens ClipItTo.");
    setNote(m_shortcutStatus, text.arg(m_untilWinV.toHtmlEscaped()));
}

// Why the system won't give ClipItTo this shortcut, or empty. The one already kept is not asked about.
QString SettingsDialog::shortcutProblem(const QString& shortcut, const QString& kept) const
{
    return m_shortcutProblem && shortcut != kept ? m_shortcutProblem(shortcut) : QString();
}

QString SettingsDialog::recordedShortcut(const QKeySequence& pressed, const QToolButton* winButton) const
{
    QString text = swapMacModifiers(pressed.toString(QKeySequence::PortableText), /*toQt=*/false);
    if (winButton && winButton->isChecked()) {
        const QString withWin = withWinKey(text, true);
        if (!withWin.isEmpty()) {
            text = withWin;
        }
    }
    return text;
}

// After a key was recorded (or refused): the box shows the shortcut kept, and the Win button says whether it has Win.
void SettingsDialog::syncWinKeyButton(QToolButton* winButton, QKeySequenceEdit* edit, const QString& kept)
{
    if (!winButton) {
        return;
    }
    if (!kept.isEmpty()) {
        QSignalBlocker block(winButton);
        winButton->setChecked(hasWinKey(kept));
    }
    if (!kept.isEmpty() && edit->keySequence() != sequenceFor(kept)) {
        QSignalBlocker block(edit);
        edit->setKeySequence(sequenceFor(kept));
    }
}

// Translate selection: the shortcut that copies the selected text in any program and shows it translated. Windows and
// macOS register it, GNOME keeps it as a custom keyboard shortcut (Daemon::applyTranslateShortcut); on other Linux desktops
// the user binds the command, which the help text says.
void SettingsDialog::addTranslateSelectionRow(QWidget* page, QVBoxLayout* box)
{
    auto* title = new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Translate selected text in any program")), page);
    box->addWidget(title);
    auto* help = new QLabel(page);
    help->setWordWrap(true);
    box->addWidget(help);
    m_translateStatus = new QLabel(page);
    m_translateStatus->setWordWrap(true);
    m_translateStatus->setEnabled(false); // dim
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    help->setText(tr("Select text in any program and press this shortcut: ClipItTo copies it (so it is also added to the "
                     "history), translates it with the first language pack that fits it, and shows the result. Paste "
                     "there puts the translation into that program."));
#else
    help->setText(tr("Select text in any program and press this shortcut: ClipItTo shows the selected text translated "
                     "(on Wayland, where a program may not share its selection, copy the text first: the latest copy is "
                     "used). On GNOME ClipItTo adds it to your keyboard shortcuts. On other desktops bind the command "
                     "<code>clipitto --translate-selection</code> in your keyboard settings yourself; a mouse button or a "
                     "file manager's right-click menu can run it too: see \"Translate from anywhere\" in the translation "
                     "guide."));
    help->setTextFormat(Qt::RichText);
    help->setTextInteractionFlags(Qt::TextSelectableByMouse);
#endif
    auto* row = new QHBoxLayout;
    m_translateShortcut = new ShortcutEdit(page);
    m_translateShortcut->setObjectName(QStringLiteral("translateShortcut"));
    m_translateShortcut->setKeySequence(sequenceFor(m_translateHotkey));
    row->addWidget(new QLabel(tr("Shortcut:"), page));
    row->addWidget(m_translateShortcut, 1);
#ifdef Q_OS_WIN
    m_translateWin = makeWinKeyButton(m_translateHotkey);
    m_translateWin->setObjectName(QStringLiteral("translateWinKey"));
    row->addWidget(m_translateWin);
#endif
    auto* none = new QPushButton(tr("None"), page);
    none->setAutoDefault(false);
    none->setToolTip(tr("Remove the shortcut"));
    row->addWidget(none);
    box->addLayout(row);
    connect(m_translateShortcut, &QKeySequenceEdit::keySequenceChanged, this, [this] { onTranslateShortcutEdited(); });
    connect(none, &QPushButton::clicked, this, [this] {
        m_translateHotkey.clear();
        QSignalBlocker block(m_translateShortcut);
        m_translateShortcut->clear();
        if (m_translateWin) {
            QSignalBlocker blockWin(m_translateWin);
            m_translateWin->setChecked(false);
        }
        setNote(m_translateStatus, tr("No shortcut."));
    });
    if (m_translateWin) {
        connect(m_translateWin, &QToolButton::toggled, this, [this](bool on) {
            const QString next = withWinKey(m_translateHotkey, on);
            if (next.isEmpty()) {
                if (m_translateHotkey.isEmpty() && on) {
                    return; // stays on: added to the next key pressed in the box
                }
                if (m_translateHotkey.isEmpty()) {
                    return;
                }
                if (!on) {
                    // Win+V without Win is a bare key: the button stays off, so the next shortcut pressed is recorded without Win.
                    setNote(m_translateStatus, tr("Now press the new shortcut in the box. Keeping %1 until then.").arg(m_translateHotkey));
                    return;
                }
                QSignalBlocker block(m_translateWin);
                m_translateWin->setChecked(!on);
                return;
            }
            m_translateShortcut->setKeySequence(sequenceFor(next));
        });
    }
    setNote(m_translateStatus, m_translateHotkey.isEmpty() ? QString() : tr("Translates the selection: %1").arg(m_translateHotkey));
    box->addWidget(m_translateStatus);
}

void SettingsDialog::onTranslateShortcutEdited()
{
    const QKeySequence sequence = m_translateShortcut->keySequence();
    if (sequence.isEmpty()) {
        return;
    }
    const QKeySequence first(sequence[0]);
    if (sequence.count() > 1) {
        QSignalBlocker block(m_translateShortcut);
        m_translateShortcut->setKeySequence(first);
    }
    const auto parsed = parseHotkey(recordedShortcut(first, m_translateWin));
    const auto keepWinButton =
        qScopeGuard([this] { syncWinKeyButton(m_translateWin, m_translateShortcut, m_translateHotkey); });
    const auto popup = parseHotkey(m_hotkey);
    const auto panic = parseHotkey(m_panicHotkey);
    const QString keeping = m_translateHotkey.isEmpty() ? tr("none") : m_translateHotkey;
    QString note;
    if (!parsed) {
        note = tr("%1 can't be used as a shortcut. Keeping %2.").arg(shownSequence(first), keeping);
    } else if (popup && popup->canonical == parsed->canonical) {
        note = tr("%1 already opens the popup. Keeping %2.").arg(parsed->canonical, keeping);
    } else if (panic && panic->canonical == parsed->canonical) {
        note = tr("%1 is the panic shortcut. Keeping %2.").arg(parsed->canonical, keeping);
    } else if (const QString problem = shortcutProblem(parsed->canonical, m_translateHotkey); !problem.isEmpty()) {
        note = tr("%1 Keeping %2.").arg(problem, keeping);
    }
    if (!note.isEmpty()) {
        QSignalBlocker block(m_translateShortcut);
        if (m_translateHotkey.isEmpty()) {
            m_translateShortcut->clear();
        } else {
            m_translateShortcut->setKeySequence(sequenceFor(m_translateHotkey));
        }
        setNote(m_translateStatus, note);
        return;
    }
    m_translateHotkey = parsed->canonical;
    setNote(m_translateStatus, tr("Translates the selection: %1").arg(m_translateHotkey));
}

QUrl SettingsDialog::supportMailUrl()
{
    QUrl url;
    url.setScheme(QStringLiteral("mailto"));
    url.setPath(QString::fromLatin1(kSupportEmail));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("subject"),
                       QStringLiteral("ClipItTo %1 (%2)").arg(QCoreApplication::applicationVersion(), systemName()));
    url.setQuery(query);
    return url;
}

void SettingsDialog::onPanicShortcutEdited()
{
    const QKeySequence sequence = m_panicShortcut->keySequence();
    if (sequence.isEmpty()) {
        return;
    }
    const QKeySequence first(sequence[0]);
    if (sequence.count() > 1) {
        QSignalBlocker block(m_panicShortcut);
        m_panicShortcut->setKeySequence(first);
    }
    const auto parsed = parseHotkey(recordedShortcut(first, m_panicWin));
    const auto keepWinButton = qScopeGuard([this] { syncWinKeyButton(m_panicWin, m_panicShortcut, m_panicHotkey); });
    const auto popup = parseHotkey(m_hotkey);
    QString note;
    if (!parsed) {
        note = tr("%1 can't be used as a shortcut. Keeping %2.").arg(shownSequence(first),
                                                                    m_panicHotkey.isEmpty() ? tr("none") : m_panicHotkey);
    } else if (popup && popup->canonical == parsed->canonical) {
        note = tr("%1 already opens the popup: choose another shortcut for the panic key. Keeping %2.")
                   .arg(parsed->canonical, m_panicHotkey.isEmpty() ? tr("none") : m_panicHotkey);
    } else if (const QString problem = shortcutProblem(parsed->canonical, m_panicHotkey); !problem.isEmpty()) {
        note = tr("%1 Keeping %2.").arg(problem, m_panicHotkey.isEmpty() ? tr("none") : m_panicHotkey);
    }
    if (!note.isEmpty()) {
        QSignalBlocker block(m_panicShortcut);
        m_panicShortcut->setKeySequence(sequenceFor(m_panicHotkey));
        setNote(m_panicStatus, note);
        return;
    }
    m_panicHotkey = parsed->canonical;
    setNote(m_panicStatus, m_panicKey->isChecked() ? tr("Wipes everything without asking: %1").arg(m_panicHotkey)
                                                   : tr("Saved, but the panic key is off."));
}

QString SettingsDialog::selectedGroup() const
{
    const QList<QTreeWidgetItem*> items = m_groups->selectedItems();
    return items.isEmpty() ? QString() : items.first()->data(0, Qt::UserRole).toString();
}

void SettingsDialog::selectGroup(const QString& path)
{
    for (QTreeWidgetItemIterator it(m_groups); *it; ++it) {
        if ((*it)->data(0, Qt::UserRole).toString() == path) {
            m_groups->setCurrentItem(*it);
            return;
        }
    }
}

void SettingsDialog::reloadGroups(const QString& select)
{
    m_groups->clear();
    QHash<QString, QTreeWidgetItem*> byPath;
    try {
        QHash<QString, int> examples;
        for (const auto& e : m_repo.autoExamples()) {
            examples.insert(e.group, e.examples);
        }
        for (const auto& g : m_repo.groupTree()) {
            QTreeWidgetItem* parent = byPath.value(groups::parent(g.path));
            auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_groups);
            item->setText(0, groups::leaf(g.path));
            item->setText(1, g.clipCount ? QString::number(g.clipCount) : QString());
            item->setText(2, examples.value(g.path) ? QString::number(examples.value(g.path)) : QString());
            item->setData(0, Qt::UserRole, g.path);
            byPath.insert(g.path, item);
        }
    } catch (const db::DbError& e) {
        m_notify(this, QString::fromUtf8(e.what()));
    }
    m_groups->expandAll();
    // Always select something real: otherwise Qt shows a focus frame on the first row
    // while nothing is selected and the buttons are disabled.
    if (!select.isEmpty()) {
        selectGroup(select);
    }
    if (m_groups->selectedItems().isEmpty() && m_groups->topLevelItemCount() > 0) {
        m_groups->setCurrentItem(m_groups->topLevelItem(0));
    }
    emit m_groups->itemSelectionChanged(); // refresh button states
}

void SettingsDialog::createGroup(const QString& parentPath)
{
    const auto name = m_textPrompt(this, parentPath.isEmpty() ? tr("New group") : tr("New sub-group"),
                                   parentPath.isEmpty()
                                       ? tr("Name (use / for sub-groups, e.g. Work/Servers):")
                                       : tr("Name of the new group inside %1:").arg(groups::display(parentPath)),
                                   QString());
    if (!name || groups::normalize(*name).isEmpty()) {
        return;
    }
    try {
        const QString path = m_repo.createGroup(parentPath.isEmpty() ? *name : parentPath + groups::kSeparator + *name);
        m_groupsChanged = true;
        reloadGroups(path);
    } catch (const db::DbError& e) {
        m_notify(this, QString::fromUtf8(e.what()));
    }
}

void SettingsDialog::newGroup()
{
    createGroup(QString());
}

void SettingsDialog::newSubGroup()
{
    const QString parent = selectedGroup();
    if (!parent.isEmpty()) {
        createGroup(parent);
    }
}

void SettingsDialog::renameSelectedGroup()
{
    const QString path = selectedGroup();
    if (path.isEmpty()) {
        return;
    }
    const auto target = m_textPrompt(this, tr("Rename group"),
                                     tr("New name, or a full path to move it (e.g. Work/Servers):"), path);
    if (!target) {
        return;
    }
    QString error;
    bool ok = false;
    try {
        ok = m_repo.renameGroup(path, *target, &error);
    } catch (const db::DbError& e) {
        error = QString::fromUtf8(e.what());
    }
    if (!ok) {
        m_notify(this, tr("Could not rename the group: %1").arg(error));
        return;
    }
    m_groupsChanged = true;
    reloadGroups(groups::normalize(*target));
}

void SettingsDialog::moveSelectedGroup(int delta)
{
    const QString path = selectedGroup();
    if (path.isEmpty()) {
        return;
    }
    try {
        if (m_repo.moveGroup(path, delta)) {
            m_groupsChanged = true;
            reloadGroups(path);
        }
    } catch (const db::DbError& e) {
        m_notify(this, QString::fromUtf8(e.what()));
    }
}

void SettingsDialog::deleteSelectedGroup()
{
    const QString path = selectedGroup();
    if (path.isEmpty()
        || !m_confirm(this, groups::parent(path).isEmpty()
                ? tr("Delete the group %1 and its sub-groups?\nTheir copies go back to the top of Recent.").arg(groups::display(path))
                : tr("Delete the group %1 and its sub-groups?\nTheir copies move to %2.")
                      .arg(groups::display(path), groups::display(groups::parent(path))))) {
        return;
    }
    try {
        m_repo.deleteGroup(path);
        m_groupsChanged = true;
        reloadGroups(groups::parent(path));
    } catch (const db::DbError& e) {
        m_notify(this, QString::fromUtf8(e.what()));
    }
}

SettingsDialog::PasteAsEditor SettingsDialog::createPasteAsEditor(QWidget* page, QLayout* into, const QString& title,
                                                                  const QList<pasteas::Item>& items, const QString& setting)
{
    PasteAsEditor e;
    e.items = items;
    auto* column = new QVBoxLayout;
    column->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(title.toHtmlEscaped()), page));
    auto* row = new QHBoxLayout;
    e.list = new QListWidget(page);
    e.list->setDragDropMode(QAbstractItemView::InternalMove);
    e.list->setDefaultDropAction(Qt::MoveAction);
    row->addWidget(e.list, 1);
    auto* buttons = new QVBoxLayout;
    e.up = new QPushButton(tr("Move up"), page);
    e.down = new QPushButton(tr("Move down"), page);
    e.reset = new QPushButton(tr("Reset to default"), page);
    for (QPushButton* b : {e.up, e.down, e.reset}) {
        b->setAutoDefault(false);
        buttons->addWidget(b);
    }
    buttons->addStretch(1);
    row->addLayout(buttons);
    column->addLayout(row, 1);
    into->addItem(column);

    QListWidget* list = e.list;
    const auto fill = [list, items](const QString& value) {
        list->clear();
        QHash<QString, QString> labels;
        for (const pasteas::Item& item : items) {
            labels.insert(item.id, pasteas::plain(item.label));
        }
        for (const pasteas::Choice& c : pasteas::resolve(value, items)) {
            auto* item = new QListWidgetItem(labels.value(c.id), list);
            item->setData(Qt::UserRole, c.id);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(c.shown ? Qt::Checked : Qt::Unchecked);
        }
        list->setCurrentRow(0);
    };
    fill(setting);
    QPushButton* up = e.up;
    QPushButton* down = e.down;
    const auto refresh = [list, up, down] {
        up->setEnabled(list->currentRow() > 0);
        down->setEnabled(list->currentRow() >= 0 && list->currentRow() < list->count() - 1);
    };
    const auto move = [list, refresh](int by) {
        const int row = list->currentRow();
        const int to = row + by;
        if (row < 0 || to < 0 || to >= list->count()) {
            return;
        }
        QListWidgetItem* item = list->takeItem(row);
        list->insertItem(to, item);
        list->setCurrentRow(to);
        refresh();
    };
    connect(e.up, &QPushButton::clicked, this, [move] { move(-1); });
    connect(e.down, &QPushButton::clicked, this, [move] { move(1); });
    connect(e.reset, &QPushButton::clicked, this, [fill, refresh] {
        fill(QString());
        refresh();
    });
    connect(list, &QListWidget::currentRowChanged, this, refresh);
    connect(list->model(), &QAbstractItemModel::rowsMoved, this, refresh);
    refresh();
    return e;
}

QString SettingsDialog::pasteAsSetting(const PasteAsEditor& editor, const QString& loaded) const
{
    QList<pasteas::Choice> now;
    for (int i = 0; i < editor.list->count(); ++i) {
        const QListWidgetItem* item = editor.list->item(i);
        now.append({item->data(Qt::UserRole).toString(), item->checkState() == Qt::Checked});
    }
    // Unchanged from what the setting meant: keep it as it was.
    return now == pasteas::resolve(loaded, editor.items) ? loaded : pasteas::serialize(now, editor.items);
}

QCheckBox* SettingsDialog::layoutBox(const QString& id) const
{
    for (QCheckBox* box : m_layoutBoxes) {
        if (box->property("layout").toString() == id) {
            return box;
        }
    }
    return nullptr;
}

void SettingsDialog::reloadPacks()
{
    if (!m_packList) {
        return;
    }
    m_packList->clear();
    if (m_translation.packsFor) {
        for (const TranslationPackInfo& pack : m_translation.packsFor(QString())) {
            auto* item = new QListWidgetItem(pack.label, m_packList);
            item->setData(Qt::UserRole, pack.id);
        }
    }
    m_removePack->setEnabled(m_packList->currentRow() >= 0);
}

} // namespace clipitto::ui

