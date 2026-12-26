#pragma once

#include "PasswordMaker.h"

#include <QString>
#include <QStringList>

#include <QImage>

#include <functional>
#include <optional>

class QWidget;

// Small modal questions, injectable so tests never block on a dialog.
namespace clipitto::ui {

// Free text. nullopt = cancelled.
using TextPrompt = std::function<std::optional<QString>(QWidget* parent, const QString& title,
                                                        const QString& label, const QString& current)>;
// Yes/no. true = confirmed.
using ConfirmPrompt = std::function<bool(QWidget* parent, const QString& question)>;

TextPrompt defaultTextPrompt();
// Picks a group from `choices` or takes a typed one ("" removes the group). Arrow keys step
// through the choices from the first one. nullopt = cancelled.
std::optional<QString> askGroup(QWidget* parent, const QString& current, const QStringList& choices);
ConfirmPrompt defaultConfirmPrompt();
// "Delete this password copy?" after a Paste once paste of a password copy: Yes / No, No is the default
// (Enter and Esc keep the copy). Always asked; nothing deletes a password copy without it.
ConfirmPrompt defaultDeletePasswordPrompt();

// "Replace the old password for X?" when a new password copy gets a name that is in use: Replace, or Keep both (the default).
ConfirmPrompt defaultReplacePasswordPrompt();

// Ctrl+E: the note of a copy and, for a plain-text copy, its text. `text` is nullopt for a picture
// or a password copy (the dialog then has only the Note box). `apply` is called when the user
// saves; it returns an error to show in the dialog (which then stays open, nothing changed) or an
// empty string once saved. The prompt returns true when something was saved.
struct CopyEdit {
    QString note;
    std::optional<QString> text; // nullopt: no text box
};
using EditApply = std::function<QString(const CopyEdit&)>;
using EditPrompt = std::function<bool(QWidget* parent, const QString& note, const std::optional<QString>& text,
                                      const EditApply& apply)>;
// Object names the dialog's widgets carry ("editNoteBox", "editTextBox", "editError"), for tests.
EditPrompt defaultEditPrompt();

// A masked password (the master password). nullopt = cancelled. The caller wipes the text.
using PasswordPrompt = std::function<std::optional<QString>(QWidget* parent, const QString& label)>;
PasswordPrompt defaultPasswordPrompt();

// A name for a new password copy. `suggestion` (the app it was copied from) is shown as grey
// placeholder text that goes away when the user types; empty input keeps it as the name.
// nullopt = cancelled.
using NamePrompt = std::function<std::optional<QString>(QWidget* parent, const QString& suggestion)>;
NamePrompt defaultNamePrompt();
// True when the last default name box closed because nobody answered within 60 seconds.
bool lastNamePromptTimedOut();

// "New password": makes one (PasswordMaker.h) to look at, with its options and a name. `keep` is called with it when the user
// chose Keep or Keep and paste; it returns an error to show in the box, which then stays open with the same password, or
// an empty string once it is kept. The password cannot be selected: a copy of it from here would be a plain one.
// Object names: "newPassword", "newPasswordName", "newPasswordLength", "newPasswordError", "newPasswordPaste".
struct NewPassword {
    QString text;
    QString name;
    bool paste = false;
};
using KeepNewPassword = std::function<QString(const NewPassword&)>;
using NewPasswordPrompt = std::function<void(QWidget* parent, passwordmaker::Options& options, const KeepNewPassword& keep)>;
NewPasswordPrompt defaultNewPasswordPrompt();

// Setting or changing the master password: masked fields only, the new one typed twice.
struct MasterPasswordAnswer {
    QString current; // empty when setting a first one
    QString chosen;
};
using MasterPasswordPrompt = std::function<std::optional<MasterPasswordAnswer>(QWidget* parent, bool change)>;
MasterPasswordPrompt defaultMasterPasswordPrompt();

// The sync passphrase (Settings > Sync): two masked fields, OK once they match and it is long enough. It is not the
// master password and is never stored. nullopt = cancelled. The caller wipes the text.
inline constexpr int kMinSyncPassphrase = 10;
using SyncPassphrasePrompt = std::function<std::optional<QString>(QWidget* parent, bool change)>;
SyncPassphrasePrompt defaultSyncPassphrasePrompt();

// The values a snippet asks for ({ask:Name}), one field per name ("" = a plain {ask}), all in one box. One answer per
// name, in their order; nullopt = cancelled. The fields' object names are "snippetField0", "snippetField1"...
using SnippetPrompt = std::function<std::optional<QStringList>(QWidget* parent, const QStringList& names)>;
SnippetPrompt defaultSnippetPrompt();

// Shows a copy's text as a QR code to scan with a phone (modal, closes with Esc). `text` is never logged.
using QrView = std::function<void(QWidget* parent, const QString& text)>;
QrView defaultQrView();

// "Edit, then paste": the copy's text in an edit box, for this one paste (Ctrl+E, above, changes the stored copy
// instead). The answer is the text as it was left and whether it is also kept as a new copy; nullopt = cancelled. The
// box is "pasteEditBox", the tick "pasteEditKeepBox". The text is never logged.
struct PasteEdit {
    QString text;
    bool keep = false;
};
using PasteEditPrompt = std::function<std::optional<PasteEdit>(QWidget* parent, const QString& text)>;
PasteEditPrompt defaultPasteEditPrompt();

// The big preview (Space): the whole text, or the picture at its full size, in a large window that Esc or Space closes.
// Nothing is pasted or changed. `picture` is null for a text copy.
using PreviewView = std::function<void(QWidget* parent, const QString& text, const QImage& picture)>;
PreviewView defaultPreviewView();

// Two copies side by side, the lines that differ marked (TextDiff.h); a text over its limits is said to be too long.
using CompareView = std::function<void(QWidget* parent, const QString& left, const QString& right)>;
CompareView defaultCompareView();

} // namespace clipitto::ui
