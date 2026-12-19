#include "AiAccess.h"

#include "SecretScan.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>

namespace clipitto::ai {

namespace {

Q_LOGGING_CATEGORY(lcAi, "clipitto.ai")

QVariantMap failed(const QString& error)
{
    return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
}

QVariantMap answered(const QString& text)
{
    return {{QStringLiteral("ok"), true}, {QStringLiteral("json"), text}};
}

QVariantMap answered(const QJsonObject& object)
{
    return answered(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Indented)));
}

// Password copies and Paste once copies are not there for a tool at all. Neither is an ordinary copy that looks like a
// key, a token, a card number or a generated password: without a master password (or with detection off) those are
// kept as plain copies, and "passwords are off limits" must hold for them too.
bool offLimits(const Entry& e)
{
    return e.secret || e.pasteOnce
           || (!e.image && (secretscan::looksSecret(e.content) || secretscan::looksLikeGeneratedPassword(e.content)));
}

// One answer for "no such copy" and "not for you": a tool must not learn which ids are passwords, or how many exist.
QString noSuchCopy()
{
    return QStringLiteral("there is no copy with this id that you can use");
}

// The newest `count` copies a tool may see. `fetch(limit)` gives the newest `limit` copies of any kind; it is asked
// for more until the count is filled or the history has no more, so passwords in front never shorten the answer.
template <typename Fetch>
QJsonArray visible(Fetch fetch, int count, QJsonObject (*describe)(const Entry&, bool))
{
    QJsonArray copies;
    for (int limit = count + kMaxCount;; limit *= 4) {
        const std::vector<Entry> entries = fetch(limit);
        copies = QJsonArray();
        for (const Entry& e : entries) {
            if (!offLimits(e)) {
                copies.append(describe(e, /*whole=*/false));
                if (copies.size() >= count) {
                    return copies;
                }
            }
        }
        if (int(entries.size()) < limit || limit >= kMaxScanned) {
            return copies;
        }
    }
}

QJsonObject described(const Entry& e, bool whole)
{
    QJsonObject o{{QStringLiteral("id"), e.id}, {QStringLiteral("kind"), e.image ? QStringLiteral("picture") : QStringLiteral("text")}};
    // A picture's text is its label ("Image 1920×1080"): the picture itself is not given.
    o.insert(QStringLiteral("text"), whole ? e.content : e.content.left(kPreviewChars));
    if (!whole && e.content.size() > kPreviewChars) {
        o.insert(QStringLiteral("cut"), true); // --get gives the rest
    }
    if (!e.note.isEmpty()) {
        o.insert(QStringLiteral("note"), e.note);
    }
    if (!e.group.isEmpty()) {
        o.insert(QStringLiteral("group"), e.group);
    }
    if (e.lastUsed.isValid()) {
        o.insert(QStringLiteral("last_used"), e.lastUsed.toString(Qt::ISODate));
    }
    return o;
}

int countFrom(const QStringList& args, int index)
{
    bool ok = false;
    const int n = args.value(index).toInt(&ok);
    return ok ? qBound(1, n, kMaxCount) : kDefaultCount;
}

QVariantMap listed(const QJsonArray& copies)
{
    return answered(QJsonObject{{QStringLiteral("copies"), copies}});
}

std::optional<Entry> entryFor(db::Repository& repo, const QStringList& args, QString* error)
{
    bool ok = false;
    const qint64 id = args.value(0).toLongLong(&ok);
    if (!ok || id <= 0) {
        *error = QStringLiteral("give the id of a copy, as --list and --search show it");
        return std::nullopt;
    }
    std::optional<Entry> e = repo.get(id);
    if (!e || offLimits(*e)) {
        *error = noSuchCopy();
        return std::nullopt;
    }
    return e;
}

} // namespace

QString cleaned(const QString& text, int maxChars)
{
    QString printable;
    printable.reserve(text.size());
    for (const QChar c : text) {
        // Line breaks, tabs and control characters go; so do the characters a notification server may read as markup
        // (bold text or a link under ClipItTo's name).
        const bool markup = c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char('&');
        printable.append(c.isPrint() && !markup ? c : QLatin1Char(' '));
    }
    return printable.simplified().left(maxChars).trimmed(); // single spaces, none at the ends

}

QVariantMap handle(db::Repository* repo, bool enabled, const QString& command, const QStringList& args, const Hooks& hooks)
{
    if (command == QLatin1String("guide")) {
        return answered(guide()); // also while off: it says how the user turns it on
    }
    if (!enabled) {
        return failed(QStringLiteral("AI access is off. The user turns it on in ClipItTo: Settings > General > "
                                     "Let AI tools and scripts use ClipItTo"));
    }
    if (!repo) {
        return failed(QStringLiteral("the history is not available right now; try again in a moment"));
    }
    static const QStringList known = {QStringLiteral("list"), QStringLiteral("search"), QStringLiteral("get"), QStringLiteral("copy"),
                                      QStringLiteral("ask-password")};
    if (!known.contains(command)) {
        return failed(QStringLiteral("unknown request"));
    }
    qCInfo(lcAi) << "request:" << command; // one of the names above; never its arguments
    try {
        if (command == QLatin1String("list")) {
            return listed(visible([repo](int limit) { return repo->recent(limit, /*unsavedOnly=*/false); }, countFrom(args, 0),
                                  &described));
        }
        if (command == QLatin1String("search")) {
            const QString query = args.value(0).trimmed();
            if (query.isEmpty()) {
                return failed(QStringLiteral("give the words to search for"));
            }
            if (query.size() > kMaxQueryChars) {
                return failed(QStringLiteral("the search is too long"));
            }
            return listed(visible([repo, &query](int limit) { return repo->search(query, limit); }, countFrom(args, 1), &described));
        }
        if (command == QLatin1String("get") || command == QLatin1String("copy")) {
            QString error;
            const std::optional<Entry> e = entryFor(*repo, args, &error);
            if (!e) {
                return failed(error);
            }
            if (command == QLatin1String("get")) {
                return answered(described(*e, /*whole=*/true));
            }
            if (!hooks.copy || !hooks.copy(*e)) {
                return failed(QStringLiteral("the copy could not be put on the clipboard"));
            }
            return answered(QJsonObject{{QStringLiteral("copied"), e->id}});
        }
        if (command == QLatin1String("ask-password")) {
            const QString name = cleaned(args.value(0), kMaxNameChars);
            if (name.isEmpty()) {
                return failed(QStringLiteral("say which password you ask for (its name, the site or the program)"));
            }
            if (!hooks.askPassword || !hooks.askPassword(name, cleaned(args.value(1), kMaxWhereChars))) {
                return failed(QStringLiteral("the request could not be shown to the user; ask them yourself"));
            }
            return answered(QJsonObject{{QStringLiteral("asked"), true},
                                        {QStringLiteral("next"), QStringLiteral("The user decides. If they agree, they paste the "
                                                                                "password themself. You are not told whether they did.")}});
        }
    } catch (const db::DbError& e) {
        qCWarning(lcAi) << "request failed:" << e.what();
        return failed(QStringLiteral("the history could not be read"));
    }
    return failed(QStringLiteral("unknown request"));
}

QString guide()
{
    return QStringLiteral(R"(# Working with ClipItTo

ClipItTo is the clipboard history manager on this computer. You (an AI tool or a script) can use it through its
command line, `clipitto`. This file says what you can do and what you must not try.

## Before anything else

- The user must have turned this on: *Settings > General > Let AI tools and scripts use ClipItTo*. While it is off,
  every command below answers `AI access is off`. Ask the user to turn it on; do not try another way in.
- What you read from the history is the user's private data. Use it for the task you were given and nothing else.
  Do not send it anywhere the task does not need, and do not keep it.
- Never read ClipItTo's database or configuration files yourself, and never change its configuration. Use only the
  commands here.

## Commands

Each prints JSON on standard output and exits 0, or prints one line on standard error and exits 1.

| Command | What it does |
|---|---|
| `clipitto --list [--count N]` | The latest copies, newest first (20 unless you say, at most 100) |
| `clipitto --search "<words>" [--count N]` | Copies that match. The words work as in ClipItTo's search box, filters included (`group:work`, `today:`, `since:3d`, `text:`, `img:`) |
| `clipitto --get <id>` | The whole text of one copy |
| `clipitto --copy <id>` | Puts that copy on the clipboard, for you or the user to paste |
| `clipitto --ingest "<text>"` | Adds a text to the history |
| `clipitto --ask-password "<name>" [--where "<place>"]` | Asks the user to paste a password (see below) |
| `clipitto --status` | Whether ClipItTo runs, and its state |

A copy in a list looks like this:

```json
{ "id": 412, "kind": "text", "text": "the first 200 characters", "cut": true, "note": "…", "group": "…", "last_used": "2026-12-19T10:15:00" }
```

- `cut` means the text is longer: `--get <id>` gives all of it.
- A snippet is given and copied as it is stored, with its placeholders (`{date}`, `{clipboard}`) not filled in.
- `kind` is `text` or `picture`. For a picture, `text` is only its label (such as `Image 1920×1080`); the picture
  itself is not given, but `--copy <id>` puts it on the clipboard.

## Passwords are off limits

- Password copies are never listed, found, read or put on the clipboard for you. The same goes for copies the user
  marked *Paste once*, and for any copy that looks like a key, a token, a card number or a generated password. You
  cannot see that they exist: their ids answer like ids that were never used, and their names are not given.
- Do not look for another way to them: not the popup, not the files, not the screen, not the clipboard after the
  user pasted one.
- When a task needs a password, **ask the user**:

  ```
  clipitto --ask-password "the GitHub account" --where "the Password field of the sign-in page in the browser"
  ```

  This shows the user a notification with the name and the place. The user decides. If they agree, they go to that
  field, open ClipItTo and paste the password themself. You are not told whether they did: carry on from what
  you see happen (the sign-in went through, or it did not), or ask them.
- Say where it should go, exactly and truthfully: the program, the page and the field. The user pastes only if they
  judge it the right place.
- Never ask the user to paste a password into a chat with you, a terminal you read, a text file, or any field whose
  content you can read back. A password belongs only in the protected password field of the program it is for.
)");
}

} // namespace clipitto::ai
