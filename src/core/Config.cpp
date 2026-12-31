#include "Config.h"

#include "Hotkey.h"
#include "PasswordIgnore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include <toml++/toml.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <utility>

namespace clipitto {

namespace {

template <typename Enum, std::size_t N>
using EnumNames = std::array<std::pair<Enum, const char*>, N>;

constexpr EnumNames<PasteKeys, 3> kPasteKeys{
    {{PasteKeys::CtrlV, "ctrl+v"}, {PasteKeys::ShiftInsert, "shift+insert"}, {PasteKeys::CtrlShiftV, "ctrl+shift+v"}}};
constexpr EnumNames<ClickMode, 2> kClickModes{{{ClickMode::Single, "single"}, {ClickMode::Double, "double"}}};
// The first name of a value is the one written back; later ones are accepted aliases.
constexpr EnumNames<PopupPosition, 7> kPopupPositions{{{PopupPosition::Cursor, "cursor"},
                                                       {PopupPosition::Center, "center"},
                                                       {PopupPosition::TopLeft, "top-left"},
                                                       {PopupPosition::TopRight, "top-right"},
                                                       {PopupPosition::BottomLeft, "bottom-left"},
                                                       {PopupPosition::BottomRight, "bottom-right"},
                                                       {PopupPosition::Last, "last"}}};
constexpr EnumNames<StartFocus, 3> kStartFocus{
    {{StartFocus::Pinned, "pinned"}, {StartFocus::Grouped, "grouped"}, {StartFocus::Unsaved, "unsaved"}}};
constexpr EnumNames<QuickPasteKey, 3> kQuickPasteKeys{
    {{QuickPasteKey::Ctrl, "ctrl"}, {QuickPasteKey::Alt, "alt"}, {QuickPasteKey::CtrlAlt, "ctrl+alt"}}};
constexpr EnumNames<QuickPasteFrom, 3> kQuickPasteFrom{
    {{QuickPasteFrom::Latest, "latest"}, {QuickPasteFrom::Pinned, "pinned"}, {QuickPasteFrom::Starred, "starred"}}};
constexpr EnumNames<Theme, 3> kThemes{{{Theme::System, "system"}, {Theme::Light, "light"}, {Theme::Dark, "dark"}}};
constexpr EnumNames<BackendChoice, 5> kBackends{{{BackendChoice::Auto, "auto"},
                                                 {BackendChoice::GnomeExt, "gnome-ext"},
                                                 {BackendChoice::WlPaste, "wl-paste"},
                                                 {BackendChoice::QtClipboard, "qt-clipboard"},
                                                 {BackendChoice::QtClipboard, "x11"}}};

template <typename Enum, std::size_t N>
const char* nameOf(const EnumNames<Enum, N>& names, Enum value)
{
    for (const auto& [v, name] : names) {
        if (v == value) {
            return name;
        }
    }
    return names.front().second;
}

class Reader {
public:
    Reader(const toml::table& table, QStringList* warnings) : m_table(table), m_warnings(warnings) {}

    template <typename T>
    void integer(const char* key, T& out, qint64 min, qint64 max)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const auto value = node->value_exact<int64_t>();
        if (!value) {
            warn(QStringLiteral("%1: expected an integer").arg(QLatin1String(key)));
        } else if (*value < min || *value > max) {
            warn(QStringLiteral("%1: %2 is outside %3..%4").arg(QLatin1String(key)).arg(*value).arg(min).arg(max));
        } else {
            out = T(*value);
        }
    }

    void boolean(const char* key, bool& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        if (const auto value = node->value_exact<bool>()) {
            out = *value;
        } else {
            warn(QStringLiteral("%1: expected true or false").arg(QLatin1String(key)));
        }
    }

    template <typename Enum, std::size_t N>
    void choice(const char* key, Enum& out, const EnumNames<Enum, N>& names)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        if (const auto value = node->value_exact<std::string>()) {
            for (const auto& [v, name] : names) {
                if (*value == name) {
                    out = v;
                    return;
                }
            }
        }
        QStringList allowed;
        for (const auto& entry : names) {
            if (nameOf(names, entry.first) == entry.second) { // skip aliases
                allowed << QString::fromLatin1(entry.second);
            }
        }
        warn(QStringLiteral("%1: expected one of %2").arg(QLatin1String(key), allowed.join(QLatin1String(", "))));
    }

    void hotkey(const char* key, QString& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const auto value = node->value_exact<std::string>();
        const auto parsed = value ? parseHotkey(QString::fromStdString(*value)) : std::nullopt;
        if (parsed) {
            out = parsed->canonical;
        } else {
            warn(QStringLiteral("%1: expected a shortcut like \"Ctrl+Alt+V\"").arg(QLatin1String(key)));
        }
    }

    // Like hotkey(), but empty is allowed and means "none".
    void optionalHotkey(const char* key, QString& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const auto value = node->value_exact<std::string>();
        if (value && QString::fromStdString(*value).trimmed().isEmpty()) {
            out.clear();
            return;
        }
        const auto parsed = value ? parseHotkey(QString::fromStdString(*value)) : std::nullopt;
        if (parsed) {
            out = parsed->canonical;
        } else {
            warn(QStringLiteral("%1: expected a shortcut like \"Ctrl+Alt+Shift+Delete\" (or empty)").arg(QLatin1String(key)));
        }
    }

    // Item ids of a menu: "upper,-lower,pic_text" (see PasteAs.h). Unknown ids are dropped later, not here.
    void idList(const char* key, QString& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const auto value = node->value_exact<std::string>();
        const QString text = value ? QString::fromStdString(*value).trimmed() : QString();
        static const QRegularExpression allowed(QStringLiteral("^[A-Za-z0-9_, -]{0,512}$"));
        if (!value || !allowed.match(text).hasMatch()) {
            warn(QStringLiteral("%1: expected a comma list of item names (or empty)").arg(QLatin1String(key)));
        } else {
            out = text;
        }
    }

    // Language tags separated by commas, spaces or plus signs: "en, he", "eng+heb", "zh-Hans".
    void languages(const char* key, QString& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const auto value = node->value_exact<std::string>();
        const QString text = value ? QString::fromStdString(*value).trimmed() : QString();
        static const QRegularExpression allowed(QStringLiteral("^[A-Za-z0-9_,+ -]{0,64}$"));
        if (!value || !allowed.match(text).hasMatch()) {
            warn(QStringLiteral("%1: expected language codes like \"en, he\" (or empty)").arg(QLatin1String(key)));
        } else {
            out = text;
        }
    }

    // Free text of at most `maxLength` characters without control characters (a folder path, a device name); trimmed.
    void text(const char* key, QString& out, int maxLength)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const auto value = node->value_exact<std::string>();
        const QString word = value ? QString::fromStdString(*value).trimmed() : QString();
        bool clean = value.has_value() && word.size() <= maxLength;
        for (const QChar c : word) {
            clean = clean && !c.isNonCharacter() && c.unicode() >= 0x20 && c.unicode() != 0x7f;
        }
        if (!clean) {
            warn(QStringLiteral("%1: expected text of at most %2 characters without control characters")
                     .arg(QLatin1String(key)).arg(maxLength));
        } else {
            out = word;
        }
    }

    // A short word without spaces (the password search keyword).
    void keyword(const char* key, QString& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const auto value = node->value_exact<std::string>();
        const QString word = value ? QString::fromStdString(*value) : QString();
        if (word.isEmpty() || word.size() > 16 || word.contains(QRegularExpression(QStringLiteral("\\s")))) {
            warn(QStringLiteral("%1: expected a short word without spaces, like \"p[]\"").arg(QLatin1String(key)));
        } else {
            out = word;
        }
    }

    // Up to passwordrules::kMaxRules strings in PasswordRules.h's text form; bad ones are skipped with a warning.
    void passwordRules(const char* key, QList<PasswordRule>& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const toml::array* array = node->as_array();
        if (!array) {
            warn(QStringLiteral("%1: expected a list of rule strings").arg(QLatin1String(key)));
            return;
        }
        QList<PasswordRule> rules;
        for (const toml::node& item : *array) {
            const auto value = item.value_exact<std::string>();
            PasswordRule rule;
            if (!value || !passwordrules::parse(QString::fromStdString(*value), rule)) {
                warn(QStringLiteral("%1: a rule is not like \"8-20 lower=1 upper=1 digits=2 symbols=0 end\"; skipped")
                         .arg(QLatin1String(key)));
            } else if (rules.size() >= passwordrules::kMaxRules) {
                warn(QStringLiteral("%1: only %2 rules are used").arg(QLatin1String(key)).arg(passwordrules::kMaxRules));
            } else {
                rules << rule;
            }
        }
        out = rules;
    }

    // Names of built-in shapes that are switched off; unknown names are skipped with a warning.
    void ignoreShapes(const char* key, QStringList& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const toml::array* array = node->as_array();
        if (!array) {
            warn(QStringLiteral("%1: expected a list of strings").arg(QLatin1String(key)));
            return;
        }
        const QStringList known = passwordignore::shapeNames();
        QStringList names;
        for (const toml::node& item : *array) {
            const auto value = item.value_exact<std::string>();
            const QString name = value ? QString::fromStdString(*value).trimmed() : QString();
            if (!known.contains(name)) {
                warn(QStringLiteral("%1: an unknown shape is skipped").arg(QLatin1String(key)));
            } else if (!names.contains(name)) {
                names << name;
            }
        }
        out = names;
    }

    // Up to passwordignore::kMaxRules strings (texts with * wildcards); bad ones are skipped with a warning that never
    // quotes the rule.
    void ignoreRules(const char* key, QStringList& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const toml::array* array = node->as_array();
        if (!array) {
            warn(QStringLiteral("%1: expected a list of strings").arg(QLatin1String(key)));
            return;
        }
        QStringList rules;
        for (const toml::node& item : *array) {
            const auto value = item.value_exact<std::string>();
            const QString rule = value ? passwordignore::normalize(QString::fromStdString(*value)) : QString();
            const QString why = value ? passwordignore::validate(rule) : QStringLiteral("not a string");
            if (!why.isEmpty()) {
                warn(QStringLiteral("%1: a rule is skipped (%2)").arg(QLatin1String(key), why));
            } else if (rules.size() >= passwordignore::kMaxRules) {
                warn(QStringLiteral("%1: only %2 rules are used").arg(QLatin1String(key)).arg(passwordignore::kMaxRules));
            } else {
                rules << rule;
            }
        }
        out = rules;
    }

    // Up to apprules::kMaxRules strings in AppRules.h's text form; bad ones are skipped with a warning.
    void appRules(const char* key, QList<AppRule>& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const toml::array* array = node->as_array();
        if (!array) {
            warn(QStringLiteral("%1: expected a list of rule strings").arg(QLatin1String(key)));
            return;
        }
        QList<AppRule> rules;
        for (const toml::node& item : *array) {
            const auto value = item.value_exact<std::string>();
            AppRule rule;
            if (!value || !apprules::parse(QString::fromStdString(*value), rule)) {
                warn(QStringLiteral("%1: a rule is not like 'once \"Slack\"', 'forget 10m \"Slack\"' or 'password \"Slack\"'; skipped")
                         .arg(QLatin1String(key)));
            } else if (rules.size() >= apprules::kMaxRules) {
                warn(QStringLiteral("%1: only %2 rules are used").arg(QLatin1String(key)).arg(apprules::kMaxRules));
            } else {
                rules << rule;
            }
        }
        out = rules;
    }

    // Up to autoforget::kMaxRules strings in AutoForget.h's text form; bad ones are skipped with a warning (never
    // quoting the rule: its text may be something the user wants forgotten).
    void autoForget(const char* key, QList<AutoForgetRule>& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const toml::array* array = node->as_array();
        if (!array) {
            warn(QStringLiteral("%1: expected a list of rule strings").arg(QLatin1String(key)));
            return;
        }
        QList<AutoForgetRule> rules;
        for (const toml::node& item : *array) {
            const auto value = item.value_exact<std::string>();
            AutoForgetRule rule;
            if (!value || !autoforget::parse(QString::fromStdString(*value), rule)) {
                warn(QStringLiteral("%1: a rule is not like \"age 30d\" or \"match 5m token\"; skipped")
                         .arg(QLatin1String(key)));
            } else if (rules.size() >= autoforget::kMaxRules) {
                warn(QStringLiteral("%1: only %2 rules are used").arg(QLatin1String(key)).arg(autoforget::kMaxRules));
            } else {
                rules << rule;
            }
        }
        out = rules;
    }

    // Up to pastekeys::kMaxRules strings "program = ctrl+v | shift+insert | ctrl+shift+v"; bad ones are skipped with a warning.
    void pasteKeyRules(const char* key, QList<PasteKeyRule>& out)
    {
        const toml::node* node = find(key);
        if (!node) {
            return;
        }
        const toml::array* array = node->as_array();
        if (!array) {
            warn(QStringLiteral("%1: expected a list of \"program = keys\" strings").arg(QLatin1String(key)));
            return;
        }
        QList<PasteKeyRule> rules;
        for (const toml::node& item : *array) {
            const auto value = item.value_exact<std::string>();
            PasteKeyRule rule;
            if (!value || !pastekeys::parse(QString::fromStdString(*value), rule)) {
                warn(QStringLiteral("%1: a rule is not like \"xterm = ctrl+shift+v\"; skipped").arg(QLatin1String(key)));
            } else if (rules.size() >= pastekeys::kMaxRules) {
                warn(QStringLiteral("%1: only %2 rules are used").arg(QLatin1String(key)).arg(pastekeys::kMaxRules));
            } else {
                rules << rule;
            }
        }
        out = rules;
    }

    void warnUnknownKeys()
    {
        for (const auto& [key, node] : m_table) {
            if (!m_known.count(std::string(key.str()))) {
                warn(QStringLiteral("unknown key '%1'").arg(QString::fromUtf8(key.str().data(), qsizetype(key.str().size()))));
            }
        }
    }

private:
    const toml::node* find(const char* key)
    {
        m_known.insert(key);
        return m_table.get(key);
    }

    void warn(const QString& message)
    {
        if (m_warnings) {
            *m_warnings << message;
        }
    }

    const toml::table& m_table;
    QStringList* m_warnings;
    std::set<std::string> m_known;
};

} // namespace

Config Config::fromToml(std::string_view text, QStringList* warnings)
{
    Config config;
    toml::table table;
    try {
        table = toml::parse(text);
    } catch (const toml::parse_error& e) {
        if (warnings) {
            *warnings << QStringLiteral("parse error at line %1: %2")
                             .arg(e.source().begin.line)
                             .arg(QString::fromUtf8(e.description().data(), qsizetype(e.description().size())));
        }
        return config;
    }

    Reader r(table, warnings);
    r.integer("max_history", config.maxHistory, 10, 1'000'000);
    r.integer("recent_count", config.recentCount, 1, 500);
    r.integer("scroll_count", config.scrollCount, 1, 2000);
    r.integer("search_results", config.searchResults, 10, 1000);
    r.integer("preview_lines", config.previewLines, 1, 10);
    r.boolean("show_saved_on_top", config.showSavedOnTop);
    r.integer("saved_cap", config.savedCap, 0, 500);
    r.integer("favorites_limit", config.favoritesLimit, 1, 20);
    r.integer("max_item_bytes", config.maxItemBytes, 1, 64LL * 1024 * 1024);
    r.integer("max_images", config.maxImages, 0, 100'000);
    r.languages("ocr_languages", config.ocrLanguages);
    r.boolean("index_pictures", config.indexPictures);
    r.boolean("copy_sound", config.copySound);
    r.boolean("ai_access", config.aiAccess);
    r.boolean("search_all", config.searchAll);
    r.boolean("close_matches_newest_only", config.closeMatchesNewestOnly);
    r.boolean("restore_clipboard", config.restoreClipboard);
    r.boolean("auto_group", config.autoGroup);
    r.boolean("keep_formatting", config.keepFormatting);
    r.boolean("debug_log", config.debugLog);
    r.boolean("update_check_auto", config.updateCheckAuto);
    r.languages("keyboard_layouts", config.keyboardLayouts);
    r.idList("paste_as_text", config.pasteAsText);
    r.idList("paste_as_picture", config.pasteAsPicture);
    r.boolean("paste_as_others", config.pasteAsOthers);
    r.integer("translate_timeout", config.translateTimeout, 1, 10);
    r.integer("max_image_bytes", config.maxImageBytes, 1, 512LL * 1024 * 1024);
    r.boolean("capture_primary", config.capturePrimary);
    r.boolean("paste_on_enter", config.pasteOnEnter);
    r.boolean("latest_after_paste", config.latestAfterPaste);
    r.boolean("quick_paste", config.quickPaste);
    r.choice("quick_paste_key", config.quickPasteKey, kQuickPasteKeys);
    r.integer("quick_paste_count", config.quickPasteCount, 1, 9);
    r.choice("quick_paste_from", config.quickPasteFrom, kQuickPasteFrom);
    r.choice("paste_keys", config.pasteKeys, kPasteKeys);
    r.boolean("paste_keys_per_app", config.pasteKeysPerApp);
    r.pasteKeyRules("paste_keys_apps", config.pasteKeysApps);
    r.choice("click_to_copy", config.clickToCopy, kClickModes);
    r.boolean("hide_on_focus_loss", config.hideOnFocusLoss);
    r.integer("search_debounce_ms", config.searchDebounceMs, 0, 2000);
    r.choice("backend", config.backend, kBackends);
    r.hotkey("hotkey", config.hotkey);
    r.choice("theme", config.theme, kThemes);
    r.choice("popup_position", config.popupPosition, kPopupPositions);
    r.choice("start_focus", config.startFocus, kStartFocus);
    r.boolean("ignore_case", config.ignoreCase);
    r.boolean("encrypt_history", config.encryptHistory);
    r.boolean("keep_passwords", config.keepPasswords);
    r.boolean("passwords_in_group", config.passwordsInGroup);
    r.boolean("detect_secrets", config.detectSecrets);
    r.boolean("detect_passwords", config.detectPasswords);
    r.passwordRules("password_rules", config.passwordRules);
    r.boolean("password_ignore_builtin", config.passwordIgnoreBuiltin);
    r.ignoreShapes("password_ignore_off", config.passwordIgnoreOff);
    r.ignoreRules("password_ignore", config.passwordIgnore);
    r.boolean("passwords_per_note", config.passwordsPerNote);
    r.boolean("password_ask_note", config.passwordAskNote);
    r.integer("password_unlock_minutes", config.passwordUnlockMinutes, 1, 240); // up to 1.7.0 it could be 240
    config.passwordUnlockMinutes = std::min(config.passwordUnlockMinutes, 15);
    r.integer("password_clear_seconds", config.passwordClearSeconds, 0, 60);
    r.integer("paste_once_clear_seconds", config.pasteOnceClearSeconds, 0, 60);
    r.boolean("windows_hello", config.windowsHello);
    r.keyword("password_search_keyword", config.passwordSearchKeyword);
    r.boolean("panic_key", config.panicKey);
    r.optionalHotkey("panic_hotkey", config.panicHotkey);
    r.optionalHotkey("translate_hotkey", config.translateHotkey);
    r.appRules("app_rules", config.appRules);
    r.boolean("paste_once_codes", config.pasteOnceCodes);
    r.autoForget("auto_forget", config.autoForget);
    r.boolean("lock_on_screen_lock", config.lockOnScreenLock);
    r.boolean("ignore_while_gaming", config.ignoreWhileGaming);
    r.boolean("sync_enabled", config.syncEnabled);
    r.text("sync_folder", config.syncFolder, 1024);
    r.text("sync_device_name", config.syncDeviceName, 64);
    r.integer("sync_max_copies", config.syncMaxCopies, 100, 20'000);
    r.boolean("sync_pictures", config.syncPictures);
    r.integer("sync_picture_max_kb", config.syncPictureMaxKb, 64, 20'480);
    r.integer("sync_tombstone_days", config.syncTombstoneDays, 1, 365);
    r.warnUnknownKeys();
    return config;
}

Config Config::load(const QString& path, QStringList* warnings)
{
    QFile file(path);
    if (!file.exists()) {
        return {};
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (warnings) {
            *warnings << QStringLiteral("cannot read %1: %2").arg(path, file.errorString());
        }
        return {};
    }
    // Binary read: TOML is UTF-8 by definition, and the parser accepts LF and CRLF files.
    const QByteArray data = file.readAll();
    return fromToml(std::string_view(data.constData(), std::size_t(data.size())), warnings);
}

namespace {

struct Line {
    const char* key;
    std::string value; // already TOML-formatted
    const char* comment; // may be empty
};

std::string tomlString(const std::string& s)
{
    std::string out = "\"";
    for (const char c : s) {
        if (c == '\\' || c == '"') {
            out += '\\';
        }
        out += c;
    }
    return out + '"';
}

std::string tomlBool(bool v)
{
    return v ? "true" : "false";
}

std::string tomlRules(const QList<PasswordRule>& rules)
{
    std::string out = "[";
    for (qsizetype i = 0; i < rules.size(); ++i) {
        out += (i ? ", " : "") + tomlString(passwordrules::format(rules.at(i)).toStdString());
    }
    return out + "]";
}

std::string tomlStrings(const QStringList& values)
{
    std::string out = "[";
    for (qsizetype i = 0; i < values.size(); ++i) {
        out += (i ? ", " : "") + tomlString(values.at(i).toStdString());
    }
    return out + "]";
}

std::string tomlAppRules(const QList<AppRule>& rules)
{
    std::string out = "[";
    for (qsizetype i = 0; i < rules.size(); ++i) {
        out += (i ? ", " : "") + tomlString(apprules::format(rules.at(i)).toStdString());
    }
    return out + "]";
}

std::string tomlAutoForget(const QList<AutoForgetRule>& rules)
{
    std::string out = "[";
    for (qsizetype i = 0; i < rules.size(); ++i) {
        out += (i ? ", " : "") + tomlString(autoforget::format(rules.at(i)).toStdString());
    }
    return out + "]";
}

std::string tomlPasteKeyRules(const QList<PasteKeyRule>& rules)
{
    std::string out = "[";
    for (qsizetype i = 0; i < rules.size(); ++i) {
        out += (i ? ", " : "") + tomlString(pastekeys::format(rules.at(i)).toStdString());
    }
    return out + "]";
}

std::vector<Line> lines(const Config& c)
{
    return {
        {"max_history", std::to_string(c.maxHistory), "unsaved copies kept; pinned, starred and grouped ones are kept"},
        {"recent_count", std::to_string(c.recentCount), "copies listed when the search box is empty"},
        {"scroll_count", std::to_string(c.scrollCount), "scrolling down the list loads older copies, up to this many"},
        {"search_results", std::to_string(c.searchResults), "a search first lists this many matches, the newest; scrolling loads older ones"},
        {"preview_lines", std::to_string(c.previewLines), "text lines shown per copy"},
        {"show_saved_on_top", tomlBool(c.showSavedOnTop), "list pinned copies above recent ones"},
        {"saved_cap", std::to_string(c.savedCap), ""},
        {"favorites_limit", std::to_string(c.favoritesLimit), "starred copies without a group (1-20)"},
        {"max_item_bytes", std::to_string(c.maxItemBytes), ""},
        {"max_images", std::to_string(c.maxImages), "unsaved pictures kept; 0 = don't record pictures"},
        {"ocr_languages", tomlString(c.ocrLanguages.toStdString()), "languages read in pictures, e.g. \"en, he\"; empty = automatic"},
        {"index_pictures", tomlBool(c.indexPictures), "read the text in copied pictures so a search finds them by it"},
        {"debug_log", tomlBool(c.debugLog), "write a diagnostic log file for troubleshooting (what ClipItTo does, never what you copied); off deletes it"},
        {"update_check_auto", tomlBool(c.updateCheckAuto), "true = at start-up, at most once a day, ask cohenzco.com whether a newer version exists (sends only the version and platform); false = only when you click Check for updates"},
        {"ai_access", tomlBool(c.aiAccess),
         "true = AI tools and scripts may list, search, read and copy the history with the clipitto command (never passwords)"},
        {"search_all", tomlBool(c.searchAll),
         "true = a search looks through the whole history; false = only through the copies listed while the search box is empty"},
        {"close_matches_newest_only", tomlBool(c.closeMatchesNewestOnly),
         "true = close matches (when a search finds nothing as typed) look only at the 5,000 newest copies: faster in a very large history"},
        {"restore_clipboard", tomlBool(c.restoreClipboard),
         "true = when ClipItTo starts and the clipboard is empty (after a restart), put the latest copy back on it (never a password)"},
        {"copy_sound", tomlBool(c.copySound), "true = play a short system sound whenever a copy is received; false = silent"},
        {"auto_group", tomlBool(c.autoGroup), "file new copies in the group they match best, learned from the copies you put in groups (never creates a group)"},
        {"keep_formatting", tomlBool(c.keepFormatting), "also keep the formatted (HTML) version of a copy, for Paste with formatting"},
        {"keyboard_layouts", tomlString(c.keyboardLayouts.toStdString()),
         "layouts offered by Paste as… for text typed with the wrong keyboard: \"he, ru, el\"; empty = the system language's; \"none\""},
        {"paste_as_text", tomlString(c.pasteAsText.toStdString()),
         "items of the Paste as… menu for text, in order, \"-\" hides one: \"upper,-lower,title\"; empty = all, built-in order"},
        {"paste_as_picture", tomlString(c.pasteAsPicture.toStdString()), "the same for pictures"},
        {"paste_as_others", tomlBool(c.pasteAsOthers), "the Paste as… menu ends with \"Others\", the items left unticked"},
        {"translate_timeout", std::to_string(c.translateTimeout), "seconds (1-10) a translation may take before it is cancelled"},
        {"max_image_bytes", std::to_string(c.maxImageBytes), "larger pictures are not recorded"},
        {"capture_primary", tomlBool(c.capturePrimary), ""},
        {"paste_on_enter", tomlBool(c.pasteOnEnter), "choosing a copy also pastes it"},
        {"latest_after_paste", tomlBool(c.latestAfterPaste), "a chosen copy becomes the latest"},
        {"quick_paste", tomlBool(c.quickPaste), "Ctrl+1..9 in the popup paste the numbered copies (the history keeps its order)"},
        {"quick_paste_key", tomlString(nameOf(kQuickPasteKeys, c.quickPasteKey)), "ctrl | alt | ctrl+alt; held with 1..9"},
        {"quick_paste_count", std::to_string(c.quickPasteCount), "copies that get a number (1-9)"},
        {"quick_paste_from", tomlString(nameOf(kQuickPasteFrom, c.quickPasteFrom)),
         "latest | pinned | starred: which copies get the numbers (a search numbers its results)"},
        {"paste_keys", tomlString(nameOf(kPasteKeys, c.pasteKeys)), "ctrl+v | shift+insert | ctrl+shift+v; for programs no rule names (all of them where the program is not known)"},
        {"paste_keys_per_app", tomlBool(c.pasteKeysPerApp), "terminals get ctrl+shift+v (shift+insert in Windows consoles); where the program is known"},
        {"paste_keys_apps", tomlPasteKeyRules(c.pasteKeysApps), "your own \"program = ctrl+v | shift+insert | ctrl+shift+v\" rules, up to 16"},
        {"click_to_copy", tomlString(nameOf(kClickModes, c.clickToCopy)), "single | double"},
        {"hide_on_focus_loss", tomlBool(c.hideOnFocusLoss), ""},
        {"search_debounce_ms", std::to_string(c.searchDebounceMs), ""},
        {"backend", tomlString(nameOf(kBackends, c.backend)), "auto | gnome-ext | wl-paste | qt-clipboard"},
        {"hotkey", tomlString(c.hotkey.toStdString()), "global shortcut that opens the popup"},
        {"theme", tomlString(nameOf(kThemes, c.theme)), "system | light | dark"},
        {"popup_position", tomlString(nameOf(kPopupPositions, c.popupPosition)),
         "cursor | center | top-left | top-right | bottom-left | bottom-right | last"},
        {"start_focus", tomlString(nameOf(kStartFocus, c.startFocus)),
         "where the selection starts: pinned | grouped | unsaved"},
        {"ignore_case", tomlBool(c.ignoreCase), "texts differing only in letter case are one copy (the latest is kept)"},
        {"encrypt_history", tomlBool(c.encryptHistory), "encrypt history.db; key kept in the system keyring"},
        {"keep_passwords", tomlBool(c.keepPasswords), "keep copies marked by a password manager, encrypted"},
        {"passwords_in_group", tomlBool(c.passwordsInGroup), "put new password copies in the Passwords group"},
        {"detect_secrets", tomlBool(c.detectSecrets), "copies that look like API keys, tokens or card numbers are kept as password copies"},
        {"detect_passwords", tomlBool(c.detectPasswords), "copies that look like generated passwords are kept as password copies (guesses; may take ordinary text)"},
        {"password_rules", tomlRules(c.passwordRules), "your own rules for what is kept as a password copy (up to 5)"},
        {"password_ignore_builtin", tomlBool(c.passwordIgnoreBuiltin),
         "paths, %VARIABLES%, URLs and the like are never guessed to be passwords (detect_passwords and password_rules)"},
        {"password_ignore_off", tomlStrings(c.passwordIgnoreOff),
         "built-in shapes switched off, e.g. [\"URL\", \"file path\"] (see password_ignore_builtin); empty = all on"},
        {"password_ignore", tomlStrings(c.passwordIgnore),
         "your own texts that are never guessed to be passwords, * = anything, up to 16, e.g. [\"%appdata%*\"]"},
        {"passwords_per_note", tomlBool(c.passwordsPerNote), "the same password under a different note is a separate copy"},
        {"password_ask_note", tomlBool(c.passwordAskNote), "after copying a new password, open ClipItTo to name it"},
        {"password_unlock_minutes", std::to_string(c.passwordUnlockMinutes), "how long the passwords stay open after an unlock, 1-15"},
        {"password_clear_seconds", std::to_string(c.passwordClearSeconds), "a pasted password leaves the clipboard this many seconds after the paste (0-60); 0 = never"},
        {"paste_once_clear_seconds", std::to_string(c.pasteOnceClearSeconds), "a Paste once copy leaves the clipboard this many seconds after its paste (0-60); 0 = never"},
        {"paste_once_codes", tomlBool(c.pasteOnceCodes), "a copied 6-digit code is marked Paste once"},
        {"app_rules", tomlAppRules(c.appRules), "what happens to text copied from a program: once, forget 10m, password"},
        {"auto_forget", tomlAutoForget(c.autoForget), "copies that remove themselves, up to 8 rules; none = nothing is removed"},
        {"sync_enabled", tomlBool(c.syncEnabled), "keep the history of your PCs in step through a folder you sync yourself (needs a sync passphrase)"},
        {"sync_folder", tomlString(c.syncFolder.toStdString()), "the folder (the history file itself is never put there, only small encrypted sync files)"},
        {"sync_device_name", tomlString(c.syncDeviceName.toStdString()), "this PC's name in the other PCs' lists; empty = the computer name"},
        {"sync_max_copies", std::to_string(c.syncMaxCopies), "unsaved copies in this PC's sync file (100-20000); every saved copy is in it besides"},
        {"sync_pictures", tomlBool(c.syncPictures), "sync pictures too"},
        {"sync_picture_max_kb", std::to_string(c.syncPictureMaxKb), "pictures larger than this many KB are not synced (64-20480)"},
        {"sync_tombstone_days", std::to_string(c.syncTombstoneDays), "how long a deletion is announced to the other PCs (1-365 days)"},
        {"windows_hello", tomlBool(c.windowsHello), "Windows / macOS: unlock passwords with Windows Hello / Touch ID too"},
        {"password_search_keyword", tomlString(c.passwordSearchKeyword.toStdString()),
         "typed with a space first, searches passwords"},
        {"lock_on_screen_lock", tomlBool(c.lockOnScreenLock), "lock the passwords when the screen locks or the PC sleeps"},
        {"ignore_while_gaming", tomlBool(c.ignoreWhileGaming), "Windows: do not record copies while a game is running (passwords and pasting keep working)"},
        {"panic_key", tomlBool(c.panicKey), "the panic shortcut below works: wipes the history, locks the passwords, empties the clipboard, no question"},
        {"panic_hotkey", tomlString(c.panicHotkey.toStdString()), "the panic shortcut, e.g. \"Ctrl+Alt+Shift+Delete\"; empty = none"},
        {"translate_hotkey", tomlString(c.translateHotkey.toStdString()), "Windows/macOS: copies the selected text in any program and shows it translated, e.g. \"Ctrl+Alt+T\"; empty = none. Linux: bind \"clipitto --translate-selection\""},
    };
}

constexpr std::size_t kCommentColumn = 32;

std::string render(const Line& line)
{
    std::string text = std::string(line.key) + " = " + line.value;
    if (*line.comment) {
        text.append(text.size() < kCommentColumn ? kCommentColumn - text.size() : 1, ' ');
        text += std::string("# ") + line.comment;
    }
    return text;
}

// End of the value that starts at `from`: a quoted string, or a bare token.
std::size_t valueEnd(const std::string& line, std::size_t from)
{
    if (from < line.size() && (line[from] == '"' || line[from] == '\'')) {
        const char quote = line[from];
        for (std::size_t i = from + 1; i < line.size(); ++i) {
            if (quote == '"' && line[i] == '\\') {
                ++i; // skip the escaped character
            } else if (line[i] == quote) {
                return i + 1;
            }
        }
        return line.size();
    }
    if (from < line.size() && line[from] == '[') { // a list: up to its closing bracket, quotes respected
        bool quoted = false;
        for (std::size_t j = from + 1; j < line.size(); ++j) {
            if (line[j] == '"') {
                quoted = !quoted;
            } else if (line[j] == ']' && !quoted) {
                return j + 1;
            }
        }
        return line.size();
    }
    std::size_t i = from;
    while (i < line.size() && line[i] != '#'&& line[i] != ' ' && line[i] != '\t' && line[i] != '\r') {
        ++i;
    }
    return i;
}

} // namespace

std::string Config::toToml() const
{
    std::string out = "# ClipItTo configuration\n";
    for (const Line& line : lines(*this)) {
        out += render(line) + '\n';
    }
    return out;
}

std::string Config::mergeInto(std::string_view existing) const
{
    const std::vector<Line> wanted = lines(*this);
    std::vector<bool> seen(wanted.size(), false);
    const bool crlf = existing.find("\r\n") != std::string_view::npos;
    std::string out;
    // Notepad saves UTF-8 with a BOM: keep it, but don't let it glue onto the first key.
    constexpr std::string_view kBom = "\xEF\xBB\xBF";
    if (existing.substr(0, kBom.size()) == kBom) {
        out += kBom;
        existing.remove_prefix(kBom.size());
    }
    bool inTable = false; // keys after a [table] header are not ours
    std::size_t pos = 0;
    while (pos < existing.size()) {
        const std::size_t nl = existing.find('\n', pos);
        std::string line(existing.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos));
        pos = nl == std::string_view::npos ? existing.size() : nl + 1;
        const bool hadNewline = nl != std::string_view::npos;

        const std::size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line[first] == '[') {
            inTable = true;
        }
        const std::size_t eq = line.find('=');
        if (!inTable && first != std::string::npos && line[first] != '#' && eq != std::string::npos) {
            std::string key = line.substr(first, eq - first);
            key.erase(key.find_last_not_of(" \t") + 1);
            for (std::size_t i = 0; i < wanted.size(); ++i) {
                if (key == wanted[i].key) {
                    std::size_t start = line.find_first_not_of(" \t", eq + 1);
                    if (start == std::string::npos) {
                        start = line.size();
                    }
                    line.replace(start, valueEnd(line, start) - start, wanted[i].value);
                    seen[i] = true;
                }
            }
        }
        out += line;
        if (hadNewline) {
            out += '\n';
        }
    }
    bool appended = false;
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        if (!seen[i]) {
            if (!appended && !out.empty() && out.back() != '\n') {
                out += crlf ? "\r\n" : "\n";
            }
            out += render(wanted[i]) + (crlf ? "\r\n" : "\n");
            appended = true;
        }
    }
    return out;
}

bool Config::save(const QString& path, QString* error) const
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error) {
            *error = QStringLiteral("cannot create directory for %1").arg(path);
        }
        return false;
    }
    // Keep the user's file (comments, layout, unknown keys); only values change.
    std::string text;
    bool hadFile = false;
    {
        QFile existing(path);
        if (existing.exists() && existing.open(QIODevice::ReadOnly)) {
            const QByteArray old = existing.readAll();
            existing.close();
            hadFile = true;
            const std::string_view current(old.constData(), std::size_t(old.size()));
            // Nothing to change (OK pressed in Settings with nothing touched): leave the file as it is, instead of
            // appending every key the user never set.
            // (A key of a newer version is no problem; a wrong value is: the file gets rewritten.)
            QStringList warnings;
            const Config parsed = fromToml(current, &warnings);
            const bool onlyUnknownKeys = std::all_of(warnings.begin(), warnings.end(), [](const QString& w) {
                return w.startsWith(QLatin1String("unknown key "));
            });
            if (parsed == *this && onlyUnknownKeys) {
                return true;
            }
            text = mergeInto(current);
        }
    }
    if (!hadFile) {
        text = toToml(); // UTF-8, LF line endings on every platform
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    file.write(text.data(), qint64(text.size()));
    if (!file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

QString popupPositionName(PopupPosition position)
{
    return QString::fromLatin1(nameOf(kPopupPositions, position));
}

} // namespace clipitto
