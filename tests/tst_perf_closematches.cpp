// Stalling in the popup and in search: opening with a big history, reopening, scrolling, mixed rows, thumbnails, the
// hover preview, and search over 50k copies. Everything the popup does on the GUI thread is measured with the
// event-loop watchdog (StallWatchdog.h).
#include "CapturePipeline.h"
#include "Config.h"
#include "FakeKeyStore.h"
#include "HistoryModel.h"
#include "HistoryView.h"
#include "PasswordKeeper.h"
#include "PerfData.h"
#include "PopupWindow.h"
#include "RegexSearch.h"
#include "SearchBar.h"
#include "SearchController.h"
#include "SettingsDialog.h"
#include "StallWatchdog.h"
#include "TestDb.h"
#include "db/Migrator.h"

#include <QElapsedTimer>
#include <QHelpEvent>
#include <QLabel>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using clipitto::Config;
using clipitto::ui::HistoryModel;
using clipitto::ui::PopupWindow;
using clipitto::ui::SearchController;

// What close matches (1.7.0) cost on the GUI thread. On their own, not in tst_perf_popup: that one already takes most of
// its time limit in a sanitizer build.
class TestPerfCloseMatches : public QObject {
    Q_OBJECT

    static Config quietConfig()
    {
        Config cfg;
        cfg.hideOnFocusLoss = false;
        return cfg;
    }

    // The large history, built once: 50,000 copies, 10,000 in a sanitizer build (which is several times slower).
    TestDb& big()
    {
        if (!m_big) {
            m_big = std::make_unique<TestDb>();
            const int copies = perf::underSanitizer() ? 10000 : 50000;
            perf::fill(m_big->db, *m_big->repo, 0, copies);
            perf::note("the large history (copies)", QString::number(copies));
        }
        return *m_big;
    }

    std::unique_ptr<TestDb> m_big;

private slots:
    // Close matches (1.7.0) run only when a search found nothing as typed. What that costs on the GUI thread: the exact
    // search that came back empty, and the close-match search after it, in a history of the default size, a very large
    // one whose words are all common (every letter group is in most copies: the worst case for ranking), and one of
    // large copies (the worst case for reading).
    void closeMatchesCost_data()
    {
        QTest::addColumn<QString>("query");
        QTest::newRow("one mistyped common word") << "kubeclt";
        QTest::newRow("two mistyped words") << "invioce deplyo";
        QTest::newRow("three words, one mistyped") << "docker compsoe server";
        QTest::newRow("a long mistyped word") << "kubectldeployserverx";
        QTest::newRow("letters no copy has") << "zqxwvkjp";
        QTest::newRow("too short to forgive") << "zqxw";
    }

    void closeMatchesCost()
    {
        QFETCH(QString, query);
        const auto measure = [&](clipitto::db::Repository& repo, const char* label, bool newestOnly = false) {
            qint64 exact = 0;
            qint64 near = 0;
            std::size_t found = 0;
            for (int round = 0; round < (perf::underSanitizer() ? 1 : 5); ++round) { // the worst of five
                if (newestOnly) { // the setting for a very large history: only the time of the close matches
                    QElapsedTimer t;
                    t.start();
                    found = repo.searchNear(query, 200, true).size();
                    near = std::max(near, t.nsecsElapsed());
                    continue;
                }
                QElapsedTimer t;
                t.start();
                const bool nothing = repo.search(query, 200).empty();
                exact = std::max(exact, t.nsecsElapsed());
                if (!nothing) {
                    perf::note(label, query + QStringLiteral(": matches as typed, close matches never run"));
                    return;
                }
                t.restart();
                found = repo.searchNear(query, 200).size();
                near = std::max(near, t.nsecsElapsed());
            }
            perf::note(label, QStringLiteral("%1: exact %2 ms, close matches %3 ms, %4 found")
                                  .arg(query)
                                  .arg(double(exact) / 1e6, 0, 'f', 2)
                                  .arg(double(near) / 1e6, 0, 'f', 2)
                                  .arg(found));
        };
        if (!perf::underSanitizer()) { // a sanitizer build has no time for three histories per query
            TestDb small;
            perf::fill(small.db, *small.repo, 0, 1000);
            measure(*small.repo, "close matches, 1,000 copies");
            TestDb medium;
            perf::fill(medium.db, *medium.repo, 0, 5000);
            measure(*medium.repo, "close matches, 5,000 copies");
        }
        // Numbers only: the limit is kept by the typing tests below, whose watchdog budget scales with the machine.
        measure(*big().repo, "close matches, the large history");
        measure(*big().repo, "the same, newest 5,000 only (the setting)", true);
    }

    void closeMatchesInLargeCopies()
    {
        TestDb t;
        {
            clipitto::db::Transaction tx(t.db);
            for (int i = 0; i < (perf::underSanitizer() ? 20 : 100); ++i) {
                QString text = QStringLiteral("zebracrossing %1\n").arg(i);
                while (text.size() < 300'000) {
                    text += perf::sampleText(i * 1000 + int(text.size())) + QLatin1Char('\n');
                }
                t.repo->ingest(text);
            }
            tx.commit();
        }
        for (const char* query : {"zebracrosing", "zebracrosing kubeclt invioce", "zebraxrossing reprot"}) {
            QElapsedTimer timer;
            timer.start();
            const std::size_t found = t.repo->searchNear(QString::fromLatin1(query), 100).size();
            perf::note("close matches, 100 copies of 300 KB",
                       QStringLiteral("%1: %2 ms, %3 found").arg(QString::fromLatin1(query)).arg(timer.elapsed()).arg(found));
        }
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QTest::qWait(100);
        StallWatchdog wd(250);
        for (const QChar c : QStringLiteral("zebracrosing kubeclt")) {
            QTest::keyClick(popup.searchBar(), c.toLatin1());
            QTest::qWait(40);
        }
        QTest::qWait(400);
        perf::note("close matches typed over 100 copies of 300 KB: longest stall (ms)", QString::number(wd.maxStallMs()));
        QVERIFY_NO_STALL(wd, "close matches over large copies");
    }

    // Typed key by key, every prefix that matches nothing as typed runs the close-match search too.
    void typingAMistypedPhraseInALargeHistory()
    {
        TestDb& t = big();
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        for (const char* typed : {"docker compose n4999", "dokcer compsoe n4999", "kubeclt deplyo invioce reprot",
                                  "=kubeclt deplyo invioce reprot"}) { // = : with close_matches_newest_only
            popup.searchBar()->clear();
            QTest::qWait(200);
            Config applied = cfg;
            applied.closeMatchesNewestOnly = typed[0] == '=';
            popup.applyConfig(applied);
            StallWatchdog wd;
            for (const QChar c : QString::fromLatin1(typed + (typed[0] == '=' ? 1 : 0))) {
                QTest::keyClick(popup.searchBar(), c.toLatin1());
                QTest::qWait(40);
            }
            QTest::qWait(400);
            perf::note("typing in the large history: longest stall (ms)", QStringLiteral("%1: %2").arg(QString::fromLatin1(typed)).arg(wd.maxStallMs()));
            QVERIFY_NO_STALL(wd, "search: typing a mistyped phrase in a large history");
        }
    }
};

QTEST_MAIN(TestPerfCloseMatches)
#include "tst_perf_closematches.moc"
