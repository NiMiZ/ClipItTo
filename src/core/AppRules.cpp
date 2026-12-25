#include "AppRules.h"

#include <QRegularExpression>

#include <algorithm>

namespace clipitto::apprules {

QString validate(const AppRule& rule)
{
    if (rule.app.trimmed().isEmpty()) {
        return QStringLiteral("the program's name is missing");
    }
    if (rule.app.size() > kMaxAppLength) {
        return QStringLiteral("the program's name is longer than %1 characters").arg(kMaxAppLength);
    }
    if (std::any_of(rule.app.begin(), rule.app.end(), [](QChar c) { return !c.isPrint() || c == QLatin1Char('"'); })) {
        return QStringLiteral("the program's name may not hold a double quote or a control character");
    }
    if (rule.action == AppRule::Action::Forget && (rule.minutes < 1 || rule.minutes > kMaxMinutes)) {
        return QStringLiteral("minutes must be between 1 and %1").arg(kMaxMinutes);
    }
    return {};
}

QString format(const AppRule& rule)
{
    const QString app = QStringLiteral(" \"%1\"").arg(rule.app.simplified());
    switch (rule.action) {
    case AppRule::Action::Once:
        return QStringLiteral("once") + app;
    case AppRule::Action::Password:
        return QStringLiteral("password") + app;
    case AppRule::Action::Forget:
        break;
    }
    return QStringLiteral("forget %1m").arg(rule.minutes) + app;
}

bool parse(const QString& text, AppRule& out)
{
    static const QRegularExpression form(QStringLiteral("^\\s*(?:(once)|(password)|forget\\s+(\\d{1,6})m)\\s+\"([^\"]*)\"\\s*$"));
    const QRegularExpressionMatch match = form.match(text);
    if (!match.hasMatch()) {
        return false;
    }
    AppRule rule;
    if (match.hasCaptured(3)) {
        rule.action = AppRule::Action::Forget;
        rule.minutes = match.captured(3).toInt();
    } else {
        rule.action = match.hasCaptured(2) ? AppRule::Action::Password : AppRule::Action::Once;
    }
    rule.app = match.captured(4).simplified();
    if (!validate(rule).isEmpty()) {
        return false;
    }
    out = rule;
    return true;
}

Outcome outcomeFor(const QList<AppRule>& rules, const QString& app)
{
    Outcome outcome;
    if (app.isEmpty()) {
        return outcome;
    }
    for (const AppRule& rule : rules) {
        if (rule.app.compare(app, Qt::CaseInsensitive) != 0) {
            continue;
        }
        switch (rule.action) {
        case AppRule::Action::Once:
            outcome.once = true;
            break;
        case AppRule::Action::Password:
            outcome.password = true;
            break;
        case AppRule::Action::Forget:
            outcome.forgetMinutes = outcome.forgetMinutes == 0 ? rule.minutes : std::min(outcome.forgetMinutes, rule.minutes);
            break;
        }
    }
    return outcome;
}

bool isOneTimeCode(const QString& text)
{
    constexpr qsizetype kLongest = 32; // with white space around it; longer text is not looked at
    if (text.size() > kLongest) {
        return false;
    }
    static const QRegularExpression code(QStringLiteral("^\\s*[0-9]{3}[ -]?[0-9]{3}\\s*$"));
    return code.match(text).hasMatch();
}

} // namespace clipitto::apprules
