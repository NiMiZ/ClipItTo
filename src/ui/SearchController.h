#pragma once

#include <QObject>
#include <QTimer>

#include <memory>
#include <vector>

namespace clipitto {
class PasswordKeeper;
class RegexScan;
struct Config;
namespace db {
class Repository;
}
} // namespace clipitto

namespace clipitto::ui {

class HistoryModel;

// Turns the search text into model rows. Non-empty queries are debounced; clearing the
// query switches back to the default view (group tree + saved items + recent copies)
// immediately. Search results are a flat list.
class SearchController : public QObject {
    Q_OBJECT

public:
    SearchController(db::Repository& repo, HistoryModel& model, QObject* parent = nullptr);
    ~SearchController() override;

    void applyConfig(const Config& config);

    void setQuery(const QString& query);
    QString query() const { return m_query; }

    // Password copies (may be null: none). A password search lists only them: those
    // matching `query` (by note; or part of a password when unlocked, the whole one when locked: that slow keyed hash
    // runs off the GUI thread, once per text, and its match joins the list when ready), or
    // all of them while it is empty. Inactive: back to the normal query.
    void setPasswords(const PasswordKeeper* keeper) { m_passwords = keeper; }
    void setPasswordQuery(const QString& query, bool active);
    bool isPasswordSearch() const { return m_passwordSearch; }
    // The last password search found nothing while locked: an unlock may find more.
    bool passwordSearchNeedsUnlock() const { return m_needsUnlock; }
    void refresh(); // re-run the current query now
    bool isPending() const { return m_debounce.isActive() || m_scan != nullptr || m_hashRunning; } // a locked password search waits for its hash
    // Suspended: no queries at all (pending ones are dropped) until resumed.
    void setSuspended(bool suspended);

    // Regex search ("re:<pattern>", see RegexSearch.h). It runs in slices from the event loop, so the popup keeps
    // answering; the next keystroke (setQuery) cancels it. Total budget: regexBudgetMs (300 ms).
    enum class RegexState { None, Ok, Invalid, Stopped };
    RegexState regexState() const { return m_regexState; }
    // Invalid: "not a valid pattern: <reason>"; Stopped: "stopped after 0.3 s: simplify the pattern" (or what was covered).
    // Empty otherwise.
    QString regexNote() const { return m_regexNote; }
    bool isRegexRunning() const { return m_scan != nullptr; }
    void setRegexBudgetMs(int ms) { m_regexBudgetMs = ms; } // for tests
    // close_matches_newest_only: close matches look only at the newest copies (Repository::searchNear).
    void setCloseMatchesNewestOnly(bool on) { m_closeNewestOnly = on; }
    bool searchesAll() const { return m_searchAll; } // search_all: false = only the copies listed without a search
    int regexQueriesRun() const { return m_regexQueries; }

    // "/?" typed: the list is empty and the popup shows the help (core/SearchHelp). No database access, no logging.
    bool isHelp() const { return m_help; }

    int queriesRun() const { return m_queriesRun; } // for tests and diagnostics

    static constexpr int searchLimit = 100;

signals:
    void updated(); // the model was repopulated

private:
    std::vector<qint64> listedIds();
    void showNothing();
    void run(bool synchronous = false);
    void startRegex(const QString& query, bool synchronous);
    void stepRegex();
    void finishRegex();
    void cancelRegex();

    db::Repository& m_repo;
    HistoryModel& m_model;
    QTimer m_debounce;
    QString m_query;
    int m_recentCount = 20;
    int m_savedCap = 15;
    bool m_showSavedOnTop = true;
    bool m_searchAll = true;
    int m_queriesRun = 0;
    bool m_suspended = false;
    bool m_help = false;
    const PasswordKeeper* m_passwords = nullptr;
    bool m_passwordSearch = false;
    QString m_passwordQuery;
    bool m_needsUnlock = false;
    // Locked password search: the keyed hash of the text (a slow, memory-hard hash) is made off the GUI thread, once per
    // text: `m_wholeFor` is the text it was made for (wiped when it changes), `m_wholeMatch` the hash.
    void startWholeMatch();
    QString m_wholeFor;
    QString m_wholeMatch;
    bool m_hashRunning = false;
    bool m_hashAgain = false; // the text changed while hashing: hash the new one when done
    std::unique_ptr<RegexScan> m_scan;
    QTimer m_regexTimer;
    RegexState m_regexState = RegexState::None;
    QString m_regexNote;
    int m_regexBudgetMs = 300;
    bool m_closeNewestOnly = false;
    int m_regexQueries = 0;
};

} // namespace clipitto::ui
