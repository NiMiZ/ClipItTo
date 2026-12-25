#pragma once

#include <QList>
#include <QString>

namespace clipitto {

// What happens to text copied from one program (Settings > Passwords > Programs, `app_rules`). Applied when the copy
// arrives; the program's name is not stored with the copy.
struct AppRule {
    enum class Action {
        Once, // marked Paste once
        Forget, // removed `minutes` after it was copied, unless it is pinned, starred or put in a group
        Password, // kept as a password copy, as if a password manager had marked it (never in clear)
    };
    Action action = Action::Once;
    int minutes = 10; // Forget
    QString app;

    bool operator==(const AppRule&) const = default;
};

namespace apprules {

constexpr int kMaxRules = 16;
constexpr int kMaxAppLength = 64; // as long as a source name gets (ClipFilter)
constexpr int kMaxMinutes = 10080; // a week

// Everything the rules say about one program; several rules may name it.
struct Outcome {
    bool once = false;
    bool password = false;
    int forgetMinutes = 0; // 0 = not forgotten; else the shortest
};

// Why a rule cannot be used, empty when it is fine.
QString validate(const AppRule& rule);

// Config text form: `once "Slack"`, `forget 10m "Microsoft Teams"`, `password "My Vault"`. parse() returns false (and
// leaves `out` alone) for anything malformed or invalid.
QString format(const AppRule& rule);
bool parse(const QString& text, AppRule& out);

// The whole name counts, in any letter case: "Word" is not "WordPad". An unknown program ("") fits no rule.
Outcome outcomeFor(const QList<AppRule>& rules, const QString& app);

// A one-time code on its own: six digits, also written "123 456" or "123-456" (paste_once_codes).
bool isOneTimeCode(const QString& text);

} // namespace apprules
} // namespace clipitto
