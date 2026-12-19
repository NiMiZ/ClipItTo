#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace clipitto::smart {

// What a text copy can do besides being pasted, worked out from the text alone (nothing is opened, read from disk or
// sent anywhere here): the "Paste as" menu offers these first. A copy fits at most a few of them.
struct Action {
    enum class Kind {
        OpenLink, // `value`: an http(s) address, to open in the browser
        WriteMail, // `value`: an e-mail address, to open in the mail program
        OpenFolder, // `value`: an absolute path, to show in the file manager (the caller checks that it exists)
        PasteColor, // `value`: the same colour written the other way ("#ff8800" <-> "rgb(255, 136, 0)")
        PasteResult, // `value`: the result of the sum the text is ("12*1.17" -> "14.04")
    };
    Kind kind;
    QString value;
    bool operator==(const Action&) const = default;
};

constexpr int kMaxChars = 2000; // longer texts are not looked at: none of these is that long

QList<Action> actionsFor(const QString& text);

// The value of an arithmetic expression: numbers, + - * /, parentheses and spaces, with at least one operator.
// Nothing for anything else, for a division by zero, and for a result that is not a finite number.
std::optional<double> calculate(const QString& text);
// A result as a person writes it: up to 10 significant digits, no trailing zeros, no exponent for ordinary sizes.
QString formatNumber(double value);

} // namespace clipitto::smart
