#include "Snippet.h"

#include <QRegularExpression>

namespace clipitto::snippet {

namespace {

const QRegularExpression& pattern()
{
    static const QRegularExpression re(QStringLiteral(R"(\{(?:(clipboard)|(date|time|ask)(?::([^{}\r\n]*))?)\})"));
    return re;
}

} // namespace

bool hasPlaceholders(const QString& text)
{
    return text.contains(pattern());
}

Needs needs(const QString& text)
{
    Needs out;
    auto it = pattern().globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (m.hasCaptured(1)) {
            out.clipboard = true;
        } else if (m.capturedView(2) == QLatin1String("ask")) {
            const QString name = m.captured(3).trimmed();
            if (out.questions.size() < kMaxQuestions && !out.questions.contains(name)) {
                out.questions << name;
            }
        }
    }
    return out;
}

std::optional<QString> fill(const QString& text, const Values& values)
{
    const QStringList questions = needs(text).questions;
    QString out;
    out.reserve(text.size());
    qsizetype from = 0;
    auto it = pattern().globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (out.size() > kMaxLength) {
            return std::nullopt;
        }
        out += QStringView(text).mid(from, m.capturedStart() - from);
        from = m.capturedEnd();
        if (m.hasCaptured(1)) {
            out += values.clipboard;
            continue;
        }
        const QString what = m.captured(2);
        const QString argument = m.captured(3).trimmed();
        if (what == QLatin1String("date")) {
            out += argument.isEmpty() ? values.locale.toString(values.now.date(), QLocale::ShortFormat)
                                      : values.locale.toString(values.now.date(), argument);
        } else if (what == QLatin1String("time")) {
            out += argument.isEmpty() ? values.locale.toString(values.now.time(), QLocale::ShortFormat)
                                      : values.locale.toString(values.now.time(), argument);
        } else if (questions.contains(argument)) {
            out += values.answers.value(argument);
        } else {
            out += m.capturedView(); // more names than are asked for
        }
    }
    out += QStringView(text).mid(from);
    if (out.size() > kMaxLength) {
        return std::nullopt;
    }
    return out;
}

} // namespace clipitto::snippet
