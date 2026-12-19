#include "SmartActions.h"

#include "Previews.h"

#include <QRegularExpression>
#include <QUrl>

#include <cmath>

namespace clipitto::smart {

namespace {

// A recursive-descent reader for + - * / and parentheses. `pos` moves over what was read; `ok` goes false on anything
// that is not part of a sum.
struct Sum {
    QStringView s;
    qsizetype pos = 0;
    bool ok = true;
    int operators = 0;
    int depth = 0;

    void skipSpaces()
    {
        while (pos < s.size() && s[pos].isSpace()) {
            ++pos;
        }
    }

    double number()
    {
        const qsizetype start = pos;
        while (pos < s.size() && (s[pos].isDigit() || s[pos] == QLatin1Char('.'))) {
            ++pos;
        }
        bool parsed = false;
        const double value = s.mid(start, pos - start).toDouble(&parsed);
        ok = ok && parsed;
        return value;
    }

    double factor()
    {
        skipSpaces();
        if (pos >= s.size() || ++depth > 50) {
            ok = false;
            return 0;
        }
        double value = 0;
        if (s[pos] == QLatin1Char('-') || s[pos] == QLatin1Char('+')) {
            const bool minus = s[pos] == QLatin1Char('-');
            ++pos;
            value = factor();
            value = minus ? -value : value;
        } else if (s[pos] == QLatin1Char('(')) {
            ++pos;
            value = expression();
            skipSpaces();
            if (pos < s.size() && s[pos] == QLatin1Char(')')) {
                ++pos;
            } else {
                ok = false;
            }
        } else {
            value = number();
        }
        --depth;
        return value;
    }

    double term()
    {
        double value = factor();
        for (skipSpaces(); ok && pos < s.size() && (s[pos] == QLatin1Char('*') || s[pos] == QLatin1Char('/')); skipSpaces()) {
            const bool divide = s[pos] == QLatin1Char('/');
            ++pos;
            ++operators;
            const double right = factor();
            if (divide && right == 0) {
                ok = false;
            } else {
                value = divide ? value / right : value * right;
            }
        }
        return value;
    }

    double expression()
    {
        double value = term();
        for (skipSpaces(); ok && pos < s.size() && (s[pos] == QLatin1Char('+') || s[pos] == QLatin1Char('-')); skipSpaces()) {
            const bool minus = s[pos] == QLatin1Char('-');
            ++pos;
            ++operators;
            const double right = term();
            value = minus ? value - right : value + right;
        }
        return value;
    }
};

QString otherColorForm(const QString& text, const preview::Rgba& c)
{
    if (c.a != 255) {
        return {}; // a colour with transparency has more than one other spelling: not guessed
    }
    if (text.startsWith(QLatin1Char('#'))) {
        return QStringLiteral("rgb(%1, %2, %3)").arg(c.r).arg(c.g).arg(c.b);
    }
    if (text.startsWith(QLatin1String("rgb"), Qt::CaseInsensitive)) {
        return QStringLiteral("#%1%2%3").arg(c.r, 2, 16, QLatin1Char('0')).arg(c.g, 2, 16, QLatin1Char('0')).arg(c.b, 2, 16, QLatin1Char('0'));
    }
    return {};
}

// A sum, not a date (19/12/2026, 2026-12-19) or a phone number or range (03-555-1234, 5-3): without spaces, one that
// uses only - or only / more than once, or only -, is taken for one of those.
bool looksLikeADateOrRange(const QString& text)
{
    if (text.contains(QLatin1Char(' ')) || text.contains(QLatin1Char('+')) || text.contains(QLatin1Char('*'))
        || text.contains(QLatin1Char('('))) {
        return false;
    }
    const qsizetype minus = text.count(QLatin1Char('-'));
    const qsizetype slash = text.count(QLatin1Char('/'));
    return (minus > 0 && slash == 0) || (slash > 1 && minus == 0);
}

} // namespace

std::optional<double> calculate(const QString& text)
{
    if (text.size() > 200 || looksLikeADateOrRange(text.trimmed())) {
        return std::nullopt;
    }
    Sum sum{QStringView(text)};
    const double value = sum.expression();
    sum.skipSpaces();
    if (!sum.ok || sum.pos != text.size() || sum.operators == 0 || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

QString formatNumber(double value)
{
    if (value == 0) {
        return QStringLiteral("0"); // also for -0
    }
    QString out = QString::number(value, 'g', 10);
    if (out.contains(QLatin1Char('e')) && std::fabs(value) < 1e15 && std::fabs(value) >= 1e-6) {
        out = QString::number(value, 'f', 10);
        while (out.contains(QLatin1Char('.')) && (out.endsWith(QLatin1Char('0')) || out.endsWith(QLatin1Char('.')))) {
            const bool point = out.endsWith(QLatin1Char('.'));
            out.chop(1);
            if (point) {
                break;
            }
        }
    }
    return out;
}

QList<Action> actionsFor(const QString& raw)
{
    QList<Action> actions;
    if (raw.size() > kMaxChars) {
        return actions;
    }
    const QString text = raw.trimmed();
    if (text.isEmpty() || text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'))) {
        return actions; // one line: a link among other text is not "the copy is a link"
    }
    static const QRegularExpression mail(QStringLiteral(R"(^[A-Za-z0-9._+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+$)"));
    if (!text.contains(QLatin1Char(' '))) {
        const QUrl url(text, QUrl::StrictMode);
        const QString scheme = url.scheme().toLower();
        // Only the web: never file:, javascript: or a program's own scheme, which could start something on this computer.
        if (url.isValid() && (scheme == QLatin1String("http") || scheme == QLatin1String("https")) && !url.host().isEmpty()) {
            actions.append({Action::Kind::OpenLink, url.toString(QUrl::FullyEncoded)});
        } else if (mail.match(text).hasMatch()) {
            actions.append({Action::Kind::WriteMail, text});
        }
    }
    // One file or folder, as the file list preview reads it (a lone "/help" is not a path).
    // Not a path on another computer (\\server\share): looking at it would sign in to whatever server the text names.
    if (const QStringList paths = preview::filePaths(text);
        paths.size() == 1 && !paths.constFirst().startsWith(QLatin1String("\\")) && !paths.constFirst().startsWith(QLatin1String("//"))) {
        actions.append({Action::Kind::OpenFolder, paths.constFirst()});
    }
    if (const std::optional<preview::Rgba> color = preview::colorOf(text)) {
        if (const QString other = otherColorForm(text, *color); !other.isEmpty()) {
            actions.append({Action::Kind::PasteColor, other});
        }
    }
    if (const std::optional<double> value = calculate(text)) {
        actions.append({Action::Kind::PasteResult, formatNumber(*value)});
    }
    return actions;
}

} // namespace clipitto::smart
