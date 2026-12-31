#include "SearchController.h"

#include "Config.h"
#include "HistoryModel.h"
#include "PasswordKeeper.h"
#include "RegexSearch.h"
#include "SearchHelp.h"
#include "db/Repository.h"
#include "db/Sqlite.h"

#include <QLoggingCategory>

#include <algorithm>
#include <utility>

Q_LOGGING_CATEGORY(lcSearch, "clipitto.search")

namespace clipitto::ui {

namespace {

// A buffer of its own: PasswordVault::wipe() on a shared QString detaches first and zeroes only the new copy.
QString ownCopy(const QString& text)
{
    return text.isEmpty() ? QString() : QString(text.constData(), text.size());
}

} // namespace

SearchController::SearchController(db::Repository& repo, HistoryModel& model, QObject* parent)
    : QObject(parent)
    , m_repo(repo)
    , m_model(model)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(100);
    connect(&m_debounce, &QTimer::timeout, this, [this] { run(); });
    m_regexTimer.setSingleShot(true);
    m_regexTimer.setInterval(0); // after the events that are already waiting (a keystroke comes first)
    connect(&m_regexTimer, &QTimer::timeout, this, &SearchController::stepRegex);
}

SearchController::~SearchController() = default;

void SearchController::applyConfig(const Config& config)
{
    m_recentCount = config.recentCount;
    m_scrollCount = config.scrollCount;
    m_searchLimit = config.searchResults;
    resetScroll();
    m_savedCap = config.savedCap;
    m_showSavedOnTop = config.showSavedOnTop;
    m_searchAll = config.searchAll;
    m_debounce.setInterval(config.searchDebounceMs);
    m_model.setPreviewLines(config.previewLines);
}

void SearchController::setQuery(const QString& query)
{
    if (query != m_query) {
        m_results = m_searchLimit;
    }
    m_query = query;
    cancelRegex(); // the next keystroke ends a scan that is still going
    if (m_query.trimmed().isEmpty() || (searchhelp::isHelpQuery(m_query) && !m_passwordSearch)) {
        m_debounce.stop();
        run();
    } else {
        m_debounce.start();
    }
}

void SearchController::setPasswordQuery(const QString& query, bool active)
{
    cancelRegex();
    PasswordVault::wipe(m_passwordQuery);
    m_passwordSearch = active;
    m_passwordQuery = active ? ownCopy(query) : QString();
    if (m_wholeFor != m_passwordQuery) {
        PasswordVault::wipe(m_wholeFor); // the hash was for another text
        m_wholeFor.clear();
        m_wholeMatch.clear();
    }
    if (active && !query.isEmpty()) {
        m_debounce.start();
    } else {
        m_debounce.stop();
        run();
    }
}

void SearchController::startWholeMatch()
{
    if (m_hashRunning) {
        m_hashAgain = true; // one hash at a time (each takes 16 MiB): the newest text follows this one
        return;
    }
    m_hashRunning = true;
    m_passwords->wholePasswordMatch(m_passwordQuery, this, [this, text = ownCopy(m_passwordQuery)](QString match) mutable {
        m_hashRunning = false;
        if (m_passwordSearch && text == m_passwordQuery) {
            PasswordVault::wipe(m_wholeFor);
            m_wholeFor = ownCopy(text);
            m_wholeMatch = std::move(match);
            m_hashAgain = false;
            run(); // the list again, now with the whole-password match
        } else if (std::exchange(m_hashAgain, false) && m_passwordSearch && !m_passwordQuery.isEmpty()) {
            run(); // hashes the newest text
        }
        PasswordVault::wipe(text);
    });
}

std::vector<qint64> SearchController::listedIds(int recentLimit)
{
    return m_repo.listedIds(recentLimit, m_showSavedOnTop ? std::optional(m_savedCap) : std::nullopt);
}

std::vector<Entry> SearchController::moreRecent()
{
    std::vector<Entry> more;
    try {
        while (more.empty() && m_shown < listLimit()) { // a step with nothing: those copies went meanwhile
            m_shown = std::min(m_shown + kScrollStep, listLimit());
            for (const qint64 id : listedIds(m_shown)) {
                if (m_listed.contains(id)) {
                    continue;
                }
                m_listed.insert(id);
                if (auto e = m_repo.get(id)) {
                    more.push_back(std::move(*e));
                }
            }
        }
    } catch (const db::DbError& e) {
        qCWarning(lcSearch) << "reading older copies failed:" << e.what();
    }
    return more;
}

std::vector<Entry> SearchController::searchPage(int limit, qint64 after)
{
    return m_searchAll ? m_repo.search(m_query, limit, db::Repository::SearchMode::Auto, after)
                       : m_repo.searchAmong(listedIds(listLimit()), m_query, limit, after);
}

void SearchController::loadMore()
{
    if (m_scan || m_debounce.isActive()) {
        return; // already on its way, or the list is about to change
    }
    if (m_pausedScan) {
        m_scan = std::move(m_pausedScan);
        m_scan->resume(std::min(kScrollStep, kMaxResults - m_results));
        m_scanAppends = true;
        m_regexTimer.start();
        return;
    }
    std::vector<Entry> more;
    bool complete = true;
    if (m_lastResult == 0) {
        more = moreRecent();
        complete = more.empty();
    } else {
        const int step = std::min(kScrollStep, kMaxResults - m_results);
        try {
            more = searchPage(step, m_lastResult);
        } catch (const db::DbError& e) {
            qCWarning(lcSearch) << "reading older matches failed:" << e.what();
            return; // scrolling again tries again
        }
        m_results += int(more.size());
        complete = int(more.size()) < step || m_results >= kMaxResults;
        if (!more.empty()) {
            m_lastResult = more.back().id;
        }
    }
    if (complete) {
        m_model.setMore({});
    }
    m_model.addEntries(more);
}

// An empty list (one section without a title), and the word that it changed.
void SearchController::showNothing()
{
    std::vector<HistoryModel::Section> none;
    none.push_back({QString(), {}});
    m_model.setContent(std::move(none));
    emit updated();
}

void SearchController::refresh()
{
    m_debounce.stop();
    run(/*synchronous=*/true);
}

void SearchController::setSuspended(bool suspended)
{
    m_suspended = suspended;
    if (suspended) {
        m_debounce.stop();
        cancelRegex();
    }
}

void SearchController::cancelRegex()
{
    m_regexTimer.stop();
    m_scan.reset();
    m_pausedScan.reset();
    m_scanAppends = false;
}

void SearchController::startRegex(const QString& query, bool synchronous)
{
    ++m_regexQueries;
    const RegexQuery rq = RegexQuery::parse(query);
    m_regexNote.clear();
    if (!rq.error.isEmpty()) {
        m_regexState = RegexState::Invalid;
        m_regexNote = tr("not a valid pattern: %1").arg(rq.error);
        qCInfo(lcSearch) << "regex search: invalid"; // never the pattern
        showNothing();
        return;
    }
    m_regexState = RegexState::Ok;
    RegexScan::Options options;
    options.resultLimit = m_results;
    options.budgetMs = m_regexBudgetMs;
    SearchFilter filter = rq.rest.isEmpty() ? SearchFilter() : SearchFilter::parse(rq.rest);
    if (!m_searchAll) {
        filter.among = listedIds(listLimit());
    }
    m_scan = std::make_unique<RegexScan>(m_repo, filter, rq.regex, options);
    if (synchronous) {
        while (!m_scan->step()) {
        }
        finishRegex();
    } else {
        m_regexTimer.start();
    }
}

void SearchController::stepRegex()
{
    if (!m_scan) {
        return;
    }
    try {
        if (m_scan->step()) {
            finishRegex();
        } else {
            m_regexTimer.start();
        }
    } catch (const db::DbError& e) {
        qCWarning(lcSearch) << "query failed:" << e.what();
        const bool appends = m_scanAppends;
        cancelRegex();
        if (!appends) {
            showNothing();
        }
    }
}

void SearchController::finishRegex()
{
    std::unique_ptr<RegexScan> scan = std::move(m_scan);
    if (std::exchange(m_scanAppends, false)) {
        m_results += int(scan->results().size());
        m_model.addEntries(scan->results());
        if (scan->hasMore() && m_results < kMaxResults) {
            m_pausedScan = std::move(scan);
        } else {
            m_model.setMore({});
        }
        return;
    }
    const bool stopped = scan->outcome() == RegexScan::Outcome::Stopped;
    m_regexState = stopped ? RegexState::Stopped : RegexState::Ok;
    if (stopped) {
        const QString seconds = QString::number(scan->budgetMs() / 1000.0, 'f', 1);
        m_regexNote = scan->patternTooHeavy()
            ? tr("stopped after %1 s: simplify the pattern").arg(seconds)
            : tr("stopped after %1 s: only the newest %2 copies were searched").arg(seconds).arg(scan->copiesTried());
    }
    qCInfo(lcSearch) << "regex search:" << (stopped ? "timed out" : "ok"); // never the pattern or what matched
    std::vector<HistoryModel::Section> sections;
    sections.push_back({QString(), std::move(scan->results())});
    m_model.setContent(std::move(sections));
    if (!stopped && scan->hasMore() && m_results < kMaxResults) {
        m_pausedScan = std::move(scan);
        m_model.setMore([this] { loadMore(); });
    }
    emit updated();
}

void SearchController::run(bool synchronous)
{
    if (m_suspended) {
        return;
    }
    cancelRegex();
    m_regexState = RegexState::None;
    m_regexNote.clear();
    m_help = !m_passwordSearch && searchhelp::isHelpQuery(m_query);
    if (m_help) {
        // The help list: nothing to search, nothing read, nothing logged.
        m_needsUnlock = false;
        showNothing();
        return;
    }
    if (!m_passwordSearch && m_query.contains(QLatin1Char(':')) && RegexQuery::parse(m_query).present) {
        ++m_queriesRun;
        m_needsUnlock = false;
        try {
            startRegex(m_query, synchronous);
        } catch (const db::DbError& e) {
            qCWarning(lcSearch) << "query failed:" << e.what();
            m_scan.reset();
        }
        return;
    }
    ++m_queriesRun;
    std::vector<HistoryModel::Section> sections;
    std::vector<HistoryModel::GroupData> groups;
    std::vector<Entry> favorites;
    bool more = false; // the list goes on when it is scrolled down
    m_lastResult = 0;
    m_needsUnlock = false;
    try {
        if (m_passwordSearch) {
            std::vector<qint64> ids;
            bool hashPending = false;
            if (m_passwords && !m_passwordQuery.isEmpty()) {
                bool wholeMatchNeeded = false;
                ids = m_passwords->searchFast(m_passwordQuery, &wholeMatchNeeded);
                if (wholeMatchNeeded && m_wholeFor != m_passwordQuery && synchronous) {
                    // Asked for now (refresh): hash here, once; later refreshes of the same text reuse it.
                    QByteArray plain = m_passwordQuery.toUtf8();
                    QString match = m_passwords->vault().match(plain);
                    PasswordVault::wipe(plain);
                    PasswordVault::wipe(m_wholeFor);
                    m_wholeFor = ownCopy(m_passwordQuery);
                    m_wholeMatch = std::move(match);
                }
                if (wholeMatchNeeded && m_wholeFor == m_passwordQuery) {
                    for (const qint64 id : m_passwords->idsForMatch(m_wholeMatch)) {
                        if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                            ids.push_back(id);
                        }
                    }
                } else if (wholeMatchNeeded) {
                    hashPending = true; // the notes are listed now; the whole-password match follows
                    startWholeMatch();
                }
                m_needsUnlock = ids.empty() && !hashPending && !m_passwords->isUnlocked();
            } else if (m_passwords) {
                ids = m_repo.secretIds(m_searchLimit); // the newest ones are all that is shown
            }
            std::vector<Entry> found;
            for (const qint64 id : ids) {
                if (auto e = m_repo.get(id)) {
                    found.push_back(std::move(*e));
                }
            }
            // Notes and the whole-password match come from two lists: newest first, as everywhere.
            std::stable_sort(found.begin(), found.end(), [](const Entry& a, const Entry& b) {
                return a.lastUsed != b.lastUsed ? a.lastUsed > b.lastUsed : a.id > b.id;
            });
            if (found.size() > std::size_t(m_searchLimit)) {
                found.resize(std::size_t(m_searchLimit));
            }
            sections.push_back({QString(), std::move(found)});
        } else if (m_query.trimmed().isEmpty()) {
            for (const auto& g : m_repo.groupTree()) {
                groups.push_back({g.path, g.clipCount, g.starredCount});
            }
            favorites = m_repo.favorites();
            auto pinned = m_showSavedOnTop ? m_repo.pinned(m_savedCap) : std::vector<Entry>{};
            // Recent is the copy history (starred and grouped copies too, also found in the
            // group tree); pinned copies are listed above it, so it leaves those out.
            auto recent = m_showSavedOnTop ? m_repo.recentUnpinned(m_shown)
                                           : m_repo.recent(m_shown, /*unsavedOnly=*/false);
            more = int(recent.size()) == m_shown && m_shown < listLimit();
            m_listed.clear();
            for (const std::vector<Entry>* list : {&pinned, &recent}) {
                for (const Entry& e : *list) {
                    m_listed.insert(e.id);
                }
            }
            if (!pinned.empty()) {
                sections.push_back({tr("Pinned"), std::move(pinned)});
                // A header only separates something: with nothing pinned, recent stands alone.
                sections.push_back({recent.empty() ? QString() : tr("Recent"), std::move(recent), /*recent=*/true});
            } else {
                sections.push_back({QString(), std::move(recent), /*recent=*/true});
            }
        } else {
            auto found = searchPage(m_results, 0);
            if (found.empty()) {
                // Nothing holds these words as typed: the copies that hold them with a typing mistake, said to be that.
                const std::vector<qint64> listed = m_searchAll ? std::vector<qint64>() : listedIds(listLimit());
                found = m_repo.searchNear(m_query, m_searchLimit, m_closeNewestOnly, m_searchAll ? nullptr : &listed);
                sections.push_back({found.empty() ? QString() : tr("Nothing matches exactly. Close matches:"), std::move(found)});
            } else {
                more = int(found.size()) == m_results && m_results < kMaxResults;
                m_lastResult = found.back().id;
                sections.push_back({QString(), std::move(found)});
            }
        }
    } catch (const db::DbError& e) {
        qCWarning(lcSearch) << "query failed:" << e.what();
    }
    m_model.setContent(std::move(sections), groups, favorites, [this](const QString& path) -> std::optional<std::vector<Entry>> {
        try {
            return m_repo.groupEntries(path);
        } catch (const db::DbError& e) {
            qCWarning(lcSearch) << "reading a group failed:" << e.what();
            return std::nullopt;
        }
    });
    if (more) {
        m_model.setMore([this] { loadMore(); });
    }
    emit updated();
}

} // namespace clipitto::ui
