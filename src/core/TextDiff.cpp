#include "TextDiff.h"

#include <QStringList>

#include <vector>

namespace clipitto::textdiff {

namespace {

QStringList linesOf(const QString& text)
{
    QString normal = text;
    normal.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    normal.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList lines = normal.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.constLast().isEmpty()) {
        lines.removeLast(); // a final line end is not one more (empty) line
    }
    return lines;
}

} // namespace

std::optional<QList<Row>> compare(const QString& left, const QString& right)
{
    if (left.size() > kMaxChars || right.size() > kMaxChars) {
        return std::nullopt;
    }
    const QStringList a = linesOf(left);
    const QStringList b = linesOf(right);
    if (a.size() > kMaxLines || b.size() > kMaxLines) {
        return std::nullopt;
    }
    // What both begin and end with is the same without any work: the table is only for the middle.
    qsizetype head = 0;
    while (head < a.size() && head < b.size() && a[head] == b[head]) {
        ++head;
    }
    qsizetype tail = 0;
    while (tail < a.size() - head && tail < b.size() - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) {
        ++tail;
    }
    const qsizetype n = a.size() - head - tail;
    const qsizetype m = b.size() - head - tail;
    // lcs[i][j]: the longest common run of lines of a[head+i..] and b[head+j..], in one flat table.
    std::vector<int> lcs(size_t((n + 1) * (m + 1)), 0);
    const auto at = [&lcs, m](qsizetype i, qsizetype j) -> int& { return lcs[size_t(i * (m + 1) + j)]; };
    for (qsizetype i = n - 1; i >= 0; --i) {
        for (qsizetype j = m - 1; j >= 0; --j) {
            at(i, j) = a[head + i] == b[head + j] ? at(i + 1, j + 1) + 1 : qMax(at(i + 1, j), at(i, j + 1));
        }
    }
    QList<Row> rows;
    rows.reserve(a.size() + b.size());
    for (qsizetype i = 0; i < head; ++i) {
        rows.append({Row::Kind::Same, a[i]});
    }
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && a[head + i] == b[head + j]) {
            rows.append({Row::Kind::Same, a[head + i]});
            ++i;
            ++j;
        } else if (i < n && (j == m || at(i + 1, j) >= at(i, j + 1))) {
            rows.append({Row::Kind::Left, a[head + i]});
            ++i;
        } else {
            rows.append({Row::Kind::Right, b[head + j]});
            ++j;
        }
    }
    for (qsizetype k = a.size() - tail; k < a.size(); ++k) {
        rows.append({Row::Kind::Same, a[k]});
    }
    return rows;
}

Counts count(const QList<Row>& rows)
{
    Counts c;
    for (const Row& row : rows) {
        (row.kind == Row::Kind::Same ? c.same : row.kind == Row::Kind::Left ? c.left : c.right) += 1;
    }
    return c;
}

} // namespace clipitto::textdiff
