#include "Prompts.h"

#include "MacApp.h"

#include "PasswordPolicy.h"
#include "QrImage.h"

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QLoggingCategory>
#include <QTimer>
#include <QVBoxLayout>

#include <utility>

namespace clipitto::ui {

TextPrompt defaultTextPrompt()
{
    return [](QWidget* parent, const QString& title, const QString& label, const QString& current) {
        bool ok = false;
        const QString text = QInputDialog::getText(parent, title, label, QLineEdit::Normal, current, &ok);
        return ok ? std::optional<QString>(text) : std::nullopt;
    };
}

std::optional<QString> askGroup(QWidget* parent, const QString& current, const QStringList& choices)
{
    QInputDialog dialog(parent);
    // Translated as part of the popup, where this prompt used to live.
    dialog.setWindowTitle(QCoreApplication::translate("clipitto::ui::PopupWindow", "Assign group"));
    dialog.setLabelText(QCoreApplication::translate(
        "clipitto::ui::PopupWindow", "Group (use / for sub-groups, e.g. Work/Servers; empty to remove):"));
    dialog.setComboBoxItems(choices);
    dialog.setComboBoxEditable(true);
    dialog.setTextValue(current);
    if (!choices.contains(current)) {
        // The combo box selects the first choice by itself while showing other text, so Down
        // would skip that choice (and do nothing with a single group): select none instead.
        auto* combo = dialog.findChild<QComboBox*>();
        Q_ASSERT(combo); // QInputDialog's own; tst_popup notices if Qt ever changes this
        if (combo) {
            combo->setCurrentIndex(-1);
            combo->setEditText(current);
        }
    }
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    return dialog.textValue();
}

namespace {

// Ctrl+Enter saves from the text box (plain Enter adds a line).
class SaveTextEdit : public QPlainTextEdit {
public:
    std::function<void()> save;

protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
            (event->modifiers() & Qt::ControlModifier)) {
            if (save) {
                save();
            }
            return;
        }
        QPlainTextEdit::keyPressEvent(event);
    }
};

} // namespace

EditPrompt defaultEditPrompt()
{
    return [](QWidget* parent, const QString& note, const std::optional<QString>& text, const EditApply& apply) {
        #define EDIT_TR(s) QCoreApplication::translate("clipitto::ui::PopupWindow", s)
        QDialog dialog(parent);
        dialog.setWindowTitle(EDIT_TR("Edit copy"));
        auto* layout = new QVBoxLayout(&dialog);
        auto* form = new QFormLayout;
        layout->addLayout(form);

        auto* noteBox = new QLineEdit(note, &dialog);
        noteBox->setObjectName(QStringLiteral("editNoteBox"));
        form->addRow(EDIT_TR("Note (shown instead of the text):"), noteBox);

        SaveTextEdit* textBox = nullptr;
        if (text) {
            textBox = new SaveTextEdit;
            textBox->setObjectName(QStringLiteral("editTextBox"));
            textBox->setPlainText(*text);
            textBox->setMinimumSize(420, 160);
            form->addRow(EDIT_TR("Text (Ctrl+Enter saves):"), textBox);
        }

        auto* error = new QLabel(&dialog);
        error->setObjectName(QStringLiteral("editError"));
        error->setWordWrap(true);
        error->setStyleSheet(QStringLiteral("color: #c0392b;"));
        error->hide();
        layout->addWidget(error);

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(buttons);

        bool saved = false;
        auto save = [&] {
            CopyEdit edit;
            edit.note = noteBox->text();
            if (textBox) {
                edit.text = textBox->toPlainText();
            }
            const QString problem = apply(edit);
            if (!problem.isEmpty()) {
                error->setText(problem);
                error->show();
                return;
            }
            saved = true;
            dialog.accept();
        };
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, save);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        // Enter in the Note box presses the default Save button.
        if (textBox) {
            textBox->save = save;
        }
        noteBox->setFocus();
        dialog.exec();
        return saved;
    };
#undef EDIT_TR
}

ConfirmPrompt defaultConfirmPrompt()
{
    return [](QWidget* parent, const QString& question) {
        return QMessageBox::question(parent, QStringLiteral("ClipItTo"), question) == QMessageBox::Yes;
    };
}

ConfirmPrompt defaultDeletePasswordPrompt()
{
    return [](QWidget* parent, const QString& question) {
        QMessageBox box(QMessageBox::Question, QStringLiteral("ClipItTo"), question,
                        QMessageBox::Yes | QMessageBox::No, parent);
        box.setDefaultButton(QMessageBox::No);
        box.setEscapeButton(QMessageBox::No);
        return box.exec() == QMessageBox::Yes;
    };
}

SnippetPrompt defaultSnippetPrompt()
{
    return [](QWidget* parent, const QStringList& names) -> std::optional<QStringList> {
        const auto tr = [](const char* s) { return QCoreApplication::translate("clipitto::ui::PopupWindow", s); };
        QDialog dialog(parent);
        dialog.setWindowTitle(tr("Fill in the snippet"));
        auto* layout = new QVBoxLayout(&dialog);
        auto* form = new QFormLayout;
        layout->addLayout(form);
        QList<QLineEdit*> fields;
        for (const QString& name : names) {
            auto* label = new QLabel(name.isEmpty() ? tr("Value") : name.left(80), &dialog);
            label->setTextFormat(Qt::PlainText); // it comes from a copy: never rendered as HTML
            auto* field = new QLineEdit(&dialog);
            field->setObjectName(QStringLiteral("snippetField%1").arg(fields.size()));
            field->setMinimumWidth(280);
            form->addRow(label, field);
            fields << field;
        }
        auto* buttons = new QDialogButtonBox(&dialog);
        buttons->addButton(tr("Paste"), QDialogButtonBox::AcceptRole)->setDefault(true);
        buttons->addButton(QDialogButtonBox::Cancel);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        if (!fields.isEmpty()) {
            fields.front()->setFocus();
        }
        if (dialog.exec() != QDialog::Accepted) {
            return std::nullopt;
        }
        QStringList answers;
        for (const QLineEdit* field : std::as_const(fields)) {
            answers << field->text();
        }
        return answers;
    };
}

QrView defaultQrView()
{
    return [](QWidget* parent, const QString& text) {
        const auto tr = [](const char* s) { return QCoreApplication::translate("clipitto::ui::PopupWindow", s); };
        QDialog dialog(parent);
        dialog.setWindowTitle(tr("QR code"));
        auto* layout = new QVBoxLayout(&dialog);
        QString error;
        const QImage image = qrImage(text, 360, &error);
        auto* picture = new QLabel(&dialog);
        picture->setObjectName(QStringLiteral("qrPicture"));
        picture->setAlignment(Qt::AlignCenter);
        if (image.isNull()) {
            picture->setText(error);
            picture->setWordWrap(true);
        } else {
            picture->setPixmap(QPixmap::fromImage(image));
        }
        layout->addWidget(picture);
        if (!image.isNull()) {
            auto* hint = new QLabel(tr("Point your phone's camera at the code. It shows this copy; "
                                       "nothing leaves this computer."),
                                    &dialog);
            hint->setWordWrap(true);
            hint->setAlignment(Qt::AlignCenter);
            layout->addWidget(hint);
        }
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        dialog.exec();
    };
}

PasswordPrompt defaultPasswordPrompt()
{
    return [](QWidget* parent, const QString& label) -> std::optional<QString> {
        QInputDialog dialog(parent);
        dialog.setWindowTitle(QCoreApplication::translate("clipitto::ui::PopupWindow", "Unlock passwords"));
        dialog.setLabelText(label);
        dialog.setTextEchoMode(QLineEdit::Password);
        dialog.setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhHiddenText);
        if (dialog.exec() != QDialog::Accepted) {
            dialog.setTextValue(QString());
            return std::nullopt;
        }
        std::optional<QString> password = dialog.textValue();
        dialog.setTextValue(QString()); // the dialog's own copy
        return password;
    };
}

Q_LOGGING_CATEGORY(lcPrompts, "clipitto.popup")

static bool g_lastNameTimedOut = false;

bool lastNamePromptTimedOut()
{
    return std::exchange(g_lastNameTimedOut, false); // read once per prompt, so a custom prompt never sees a stale value
}

NamePrompt defaultNamePrompt()
{
    return [](QWidget* parent, const QString& suggestion) -> std::optional<QString> {
        const auto tr = [](const char* text) { return QCoreApplication::translate("clipitto::ui::PopupWindow", text); };
        QDialog dialog(parent);
        dialog.setWindowTitle(tr("Name this password"));
        auto* label = new QLabel(tr("A new password was copied. Name it so you can find it:"), &dialog);
        label->setWordWrap(true);
        auto* edit = new QLineEdit(&dialog);
        edit->setPlaceholderText(suggestion); // grey; gone as soon as something is typed
        edit->setInputMethodHints(Qt::ImhNoPredictiveText);
        // Says how it ends by itself: a box nobody answers must not look like it waits forever.
        auto* hint = new QLabel(suggestion.isEmpty()
                                    ? tr("This box closes by itself after a minute.")
                                    : tr("Left empty, it is named after the app it came from. This box closes by "
                                         "itself after a minute."),
                                &dialog);
        hint->setWordWrap(true);
        hint->setEnabled(false); // dim
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        auto* layout = new QVBoxLayout(&dialog);
        layout->addWidget(label);
        layout->addWidget(edit);
        layout->addWidget(hint);
        layout->addWidget(buttons);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        dialog.setMinimumWidth(380);
        // This box opens on its own after a copy, often while the user is in another (maybe
        // full-screen) app. It must be on top and take the keyboard, or it sits there unreachable
        // while it blocks the popup; and it must not hold the app hostage if nobody answers.
        // It is not modal: an application-modal box blocks the tray / menu-bar menu (Quit included), and on macOS,
        // where a menu-bar app has no Dock icon and no Cmd+Q, a box the user cannot reach left only Force Quit.
        // The popup stays usable meanwhile; naming a copy deleted in the meantime fails quietly in the caller.
        dialog.setWindowModality(Qt::NonModal);
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint, true);
        QTimer giveUp;
        giveUp.setSingleShot(true);
        g_lastNameTimedOut = false;
        QObject::connect(&giveUp, &QTimer::timeout, &dialog, [&dialog] {
            g_lastNameTimedOut = true;
            dialog.reject();
        });
        giveUp.start(60 * 1000); // the copy keeps its default note
        showOverFullScreen(&dialog); // macOS: in the user's Space, also over a full-screen app
        dialog.show();
        dialog.raise(); // above the popup, which is on top too
        dialog.activateWindow();
        bringAppToFront(); // macOS: a menu-bar app must activate itself, now that the box exists
        makeKeyWindow(&dialog);
        edit->setFocus();
        // Some window managers (Wayland/GNOME focus-stealing prevention, Windows foreground lock, macOS cooperative
        // activation) refuse to bring it forward: try once more, then ask for attention (taskbar flash, urgency hint;
        // nothing on macOS, where the menu-bar app has no Dock icon) and say so in the log.
        QTimer::singleShot(700, &dialog, [&dialog] {
            if (dialog.isActiveWindow()) {
                return;
            }
            bringAppToFront();
            makeKeyWindow(&dialog);
            dialog.activateWindow();
            qCDebug(lcPrompts) << "name box: could not be brought to the front, asking for attention";
            QApplication::alert(&dialog, 0);
        });
        // Wait for an answer here, but without a modal session: a local loop, ended by the box (or by quitting,
        // which ends every loop: then it counts as cancelled).
        QEventLoop wait;
        QObject::connect(&dialog, &QDialog::finished, &wait, &QEventLoop::quit);
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, &wait, &QEventLoop::quit);
        if (dialog.isVisible()) {
            wait.exec();
        }
        if (dialog.result() != QDialog::Accepted) {
            return std::nullopt;
        }
        return edit->text();
    };
}

MasterPasswordPrompt defaultMasterPasswordPrompt()
{
    return [](QWidget* parent, bool change) -> std::optional<MasterPasswordAnswer> {
        const auto tr = [](const char* text) { return QCoreApplication::translate("clipitto::ui::SettingsDialog", text); };
        QDialog dialog(parent);
        dialog.setWindowTitle(change ? tr("Change the master password") : tr("Set a master password"));
        auto* form = new QFormLayout;
        const auto field = [&dialog] {
            auto* edit = new QLineEdit(&dialog);
            edit->setEchoMode(QLineEdit::Password);
            edit->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhHiddenText);
            return edit;
        };
        QLineEdit* current = change ? field() : nullptr;
        QLineEdit* chosen = field();
        QLineEdit* repeat = field();
        if (current) {
            form->addRow(tr("Current master password:"), current);
        }
        form->addRow(tr("New master password:"), chosen);
        form->addRow(tr("Repeat it:"), repeat);
        auto* rules = new QLabel(&dialog);
        rules->setTextFormat(Qt::RichText);
        auto* note = new QLabel(tr("It is never stored or shown. If you forget it, your password copies can't "
                                   "be recovered. A few unrelated words make a strong one."),
                                &dialog);
        note->setWordWrap(true);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        auto* layout = new QVBoxLayout(&dialog);
        layout->addLayout(form);
        layout->addWidget(rules);
        layout->addWidget(note);
        layout->addWidget(buttons);
        QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
        const auto update = [=] {
            const QString user = passwordpolicy::currentUserName();
            QList<passwordpolicy::Rule> list = passwordpolicy::check(chosen->text(), user);
            list.append({tr("Both fields are the same"), !chosen->text().isEmpty() && chosen->text() == repeat->text()});
            bool all = true;
            QStringList lines;
            for (const passwordpolicy::Rule& rule : list) {
                all = all && rule.met;
                lines << QStringLiteral("<span style=\"color:%1\">%2 %3</span>")
                             .arg(rule.met ? QStringLiteral("#2e9d4f") : QStringLiteral("#d03b3b"),
                                  rule.met ? QStringLiteral("✓") : QStringLiteral("✗"), rule.text.toHtmlEscaped());
            }
            rules->setText(lines.join(QStringLiteral("<br>")));
            ok->setEnabled(all && (!current || !current->text().isEmpty()));
        };
        for (QLineEdit* edit : {current, chosen, repeat}) {
            if (edit) {
                QObject::connect(edit, &QLineEdit::textChanged, &dialog, update);
            }
        }
        update();
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        std::optional<MasterPasswordAnswer> answer;
        if (dialog.exec() == QDialog::Accepted) {
            answer = MasterPasswordAnswer{current ? current->text() : QString(), chosen->text()};
        }
        for (QLineEdit* edit : {current, chosen, repeat}) {
            if (edit) {
                edit->clear(); // the fields' own copies
            }
        }
        return answer;
    };
}

SyncPassphrasePrompt defaultSyncPassphrasePrompt()
{
    return [](QWidget* parent, bool change) -> std::optional<QString> {
        const auto tr = [](const char* text) { return QCoreApplication::translate("clipitto::ui::SettingsDialog", text); };
        QDialog dialog(parent);
        dialog.setWindowTitle(change ? tr("Change the sync passphrase") : tr("Set a sync passphrase"));
        auto* form = new QFormLayout;
        const auto field = [&dialog] {
            auto* edit = new QLineEdit(&dialog);
            edit->setEchoMode(QLineEdit::Password);
            edit->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhHiddenText);
            return edit;
        };
        QLineEdit* chosen = field();
        QLineEdit* repeat = field();
        form->addRow(tr("Sync passphrase:"), chosen);
        form->addRow(tr("Repeat it:"), repeat);
        auto* state = new QLabel(&dialog);
        auto* note = new QLabel(tr("The same passphrase on every PC that shares the folder. It encrypts the sync files and "
                                   "is never stored or shown; the key made from it is kept in the system keyring. It is "
                                   "not your master password. Use at least %1 characters: a few unrelated words make a "
                                   "strong one.").arg(kMinSyncPassphrase),
                                &dialog);
        note->setWordWrap(true);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        auto* layout = new QVBoxLayout(&dialog);
        layout->addLayout(form);
        layout->addWidget(state);
        layout->addWidget(note);
        layout->addWidget(buttons);
        QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
        const auto update = [=] {
            const bool longEnough = chosen->text().size() >= kMinSyncPassphrase;
            const bool same = !chosen->text().isEmpty() && chosen->text() == repeat->text();
            state->setText(!longEnough ? tr("Too short.") : (!same ? tr("The two fields differ.") : QString()));
            ok->setEnabled(longEnough && same);
        };
        QObject::connect(chosen, &QLineEdit::textChanged, &dialog, update);
        QObject::connect(repeat, &QLineEdit::textChanged, &dialog, update);
        update();
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        std::optional<QString> answer;
        if (dialog.exec() == QDialog::Accepted) {
            answer = chosen->text();
        }
        chosen->clear();
        repeat->clear();
        return answer;
    };
}

} // namespace clipitto::ui
