#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace clipitto::textdiff {

// Two texts compared line by line (the longest common run of lines stays; the rest is "only left" or "only right"),
// for the Compare window. Line ends (\r\n, \n) are not part of a line, so a Windows copy and a Unix copy of the same
// text compare equal.
struct Row {
    enum class Kind { Same, Left, Right };
    Kind kind;
    QString text;
    bool operator==(const Row&) const = default;
};

constexpr int kMaxLines = 3000; // per side: the comparison takes lines × lines steps
constexpr int kMaxChars = 2'000'000; // per side

// The rows top to bottom; nothing when either text is over the limits (the caller says so).
std::optional<QList<Row>> compare(const QString& left, const QString& right);

struct Counts {
    int same = 0, left = 0, right = 0;
};
Counts count(const QList<Row>& rows);

} // namespace clipitto::textdiff
