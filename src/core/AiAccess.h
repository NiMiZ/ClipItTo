#pragma once

#include "Entry.h"

#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <functional>

namespace clipitto::db {
class Repository;
}

namespace clipitto::ai {

// What an AI tool or a script may do with the history through the command line (clipitto --list, --search, --get,
// --copy, --ask-password, --ai-guide), and the rules it works under:
//   - nothing but the guide is answered while the setting (ai_access) is off;
//   - a password copy is never listed, found, read or put on the clipboard, and neither is a Paste once copy (it is
//     handled like a password everywhere else) or an ordinary copy that looks like a key, token or password. Their notes
//     are not given either (a note names an account), and their ids answer like ids that do not exist;
//   - the one thing a tool can do about a password is ask the user for it (askPassword): a notification on this
//     computer. The user pastes it themself, from the popup, where they see fit.
// Nothing here logs a copy's text, a query or the words of a request.

constexpr int kDefaultCount = 20;
constexpr int kMaxCount = 100;
constexpr int kPreviewChars = 200; // of each copy in a list; --get gives the whole text
constexpr int kMaxScanned = 20000; // copies looked through for one list, when most of the newest are off limits
constexpr int kMaxQueryChars = 500; // of a search
// Short, so that ClipItTo's own words in the notification are never pushed out of it (a Windows tray message holds
// 255 characters), in any language.
constexpr int kMaxNameChars = 40; // of the password asked for
constexpr int kMaxWhereChars = 90; // of where the tool wants it pasted

struct Hooks {
    // Puts this copy on the clipboard (never called for a password or Paste once copy); false when it could not.
    std::function<bool(const Entry&)> copy;
    // Shows the user that a tool asks for the password called `name`, to be pasted `where` (both cleaned and cut
    // already; `where` may be empty); false when it could not be shown.
    std::function<bool(const QString& name, const QString& where)> askPassword;
};

// One request. The answer holds "ok" (bool) and either "json" (the result as JSON text; plain text for "guide") or
// "error" (one line for the caller). Database errors are caught and answered as an error.
QVariantMap handle(db::Repository* repo, bool enabled, const QString& command, const QStringList& args, const Hooks& hooks);

// The guide for an AI tool, as Markdown: the commands and the rules above.
// Password copies and Paste once copies are not there for a tool at all. Neither is an ordinary copy that looks like a
// key, a token, a card number or a generated password: without a master password (or with detection off) those are
// kept as plain copies, and "passwords are off limits" must hold for them too. The same copies are never put on the
// clipboard unasked (restore_clipboard).
bool offLimits(const Entry& e);

QString guide();

// A request's free text as it is shown to the user: one line, no control characters, at most `maxChars`.
QString cleaned(const QString& text, int maxChars);

} // namespace clipitto::ai
