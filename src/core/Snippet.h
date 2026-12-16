#pragma once

#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <QString>
#include <QStringList>

#include <optional>

// Snippets: a text copy marked as one has its placeholders filled in when it is pasted. The stored text never changes,
// and the filled text is not kept. Pure text work: no clipboard, no dialogs, nothing logged.
//
//   {date}  {date:yyyy-MM-dd}   today, in the system's short form or in a Qt date format
//   {time}  {time:HH:mm}        now
//   {clipboard}                 the text on the clipboard
//   {ask}   {ask:Name}          a value typed when pasting; the same name is asked once
//
// Anything else in braces stays as it is written, so code and JSON are safe in a snippet.
namespace clipitto::snippet {

// Different names asked for at most; a further {ask:...} stays as it is written.
inline constexpr int kMaxQuestions = 10;

struct Needs {
    bool clipboard = false;
    QStringList questions; // names of the {ask} values, in the order they come; "" for a plain {ask}
};

bool hasPlaceholders(const QString& text);
Needs needs(const QString& text);

struct Values {
    QDateTime now;
    QLocale locale;
    QString clipboard;
    QHash<QString, QString> answers; // by name; a name without an answer gives nothing
};

// Longest text a snippet may become (a short one can repeat a large clipboard very often).
inline constexpr qsizetype kMaxLength = 10'000'000;

// One pass over the text: what is filled in is never searched for placeholders again. Nothing if it gets longer than
// kMaxLength.
std::optional<QString> fill(const QString& text, const Values& values);

} // namespace clipitto::snippet
