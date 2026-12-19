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

class TestPerfPopup : public QObject {
    Q_OBJECT

    static Config quietConfig()
    {
        Config cfg;
        cfg.hideOnFocusLoss = false;
        return cfg;
    }

    // The 50k history is built once for the read-only search tests (about 5 s).
    TestDb& big()
    {
        if (!m_big) {
            m_big = std::make_unique<TestDb>();
            QElapsedTimer t;
            t.start();
            perf::fill(m_big->db, *m_big->repo, 0, 50000);
            perf::note("fill 50k copies (ms)", QString::number(t.elapsed()));
        }
        return *m_big;
    }

    std::unique_ptr<TestDb> m_big;
    std::unique_ptr<TestDb> m_grow;
    int m_grown = 0;

private slots:
    // ---------------- Popup ----------------

    void openWithManyCopies_data()
    {
        QTest::addColumn<int>("count");
        QTest::newRow("1k") << 1000;
        QTest::newRow("10k") << 10000;
        QTest::newRow("50k") << 50000;
    }

    void openWithManyCopies()
    {
        QFETCH(int, count);
        if (!m_grow) {
            m_grow = std::make_unique<TestDb>();
        }
        perf::fill(m_grow->db, *m_grow->repo, m_grown, count);
        m_grown = count;
        const Config cfg = quietConfig();
        PopupWindow popup(*m_grow->repo, cfg);
        StallWatchdog wd;
        popup.showPopup();
        QTest::qWait(150);
        QVERIFY(popup.isVisible());
        QVERIFY(popup.model()->rowCount() > 0);
        QVERIFY_NO_STALL(wd, qPrintable(QStringLiteral("popup open, %1 copies").arg(count)));
    }

    // Groups, stars and pins load all their copies when the popup refreshes (the group tree): 3k grouped copies.
    void openWithManyGroupedCopies()
    {
        TestDb t;
        perf::fill(t.db, *t.repo, 0, 3000);
        {
            clipitto::db::Transaction tx(t.db);
            const auto recent = t.repo->recent(3000, false);
            int i = 0;
            for (const auto& e : recent) {
                t.repo->setGroup(e.id, QStringLiteral("G%1").arg(i++ % 20));
            }
            tx.commit();
        }
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        StallWatchdog wd(250); // linear in the grouped copies: the group tree loads them all
        popup.showPopup();
        QTest::qWait(150);
        popup.refresh();
        QTest::qWait(50);
        QVERIFY_NO_STALL(wd, "popup open, 3k grouped copies");
    }

    // What one action costs with a big group open: every action reads the list again, the open group with it.
    void deleteAndStarInABigOpenGroup()
    {
        TestDb t;
        perf::fill(t.db, *t.repo, 0, 1500);
        {
            clipitto::db::Transaction tx(t.db);
            for (const auto& e : t.repo->recent(1500, false)) {
                t.repo->setGroup(e.id, QStringLiteral("Big"));
            }
            tx.commit();
        }
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QTest::qWait(100);
        popup.view()->expand(popup.model()->findGroup(QString()));
        const QModelIndex group = popup.model()->findGroup(QStringLiteral("Big"));
        QVERIFY(group.isValid());
        popup.view()->expand(group);
        QTest::qWait(50);
        QVERIFY(popup.model()->rowCount(popup.model()->findGroup(QStringLiteral("Big"))) >= 1500);
        qint64 worst = 0;
        qint64 sum = 0;
        for (int i = 0; i < 20; ++i) {
            const QModelIndex big = popup.model()->findGroup(QStringLiteral("Big"));
            popup.view()->setCurrentIndex(popup.model()->index(5, 0, big));
            QElapsedTimer one;
            one.start();
            QTest::keyClick(popup.view(), Qt::Key_Delete);
            QCoreApplication::processEvents();
            worst = std::max(worst, one.elapsed());
            sum += one.elapsed();
        }
        perf::note("Delete in an open group of 1,500 copies: mean (ms)", QString::number(sum / 20));
        perf::note("Delete in an open group of 1,500 copies: worst (ms)", QString::number(worst));
        QVERIFY(popup.model()->rowCount(popup.model()->findGroup(QStringLiteral("Big"))) < 1500);
        QVERIFY2(worst < StallWatchdog::scaled(250), "one Delete in a big open group stalls the popup");
    }

    // Settings is built anew each time it is opened: all its pages, and what they read from the history.
    void settingsOpen()
    {
        TestDb t;
        perf::fill(t.db, *t.repo, 0, 3000);
        {
            clipitto::db::Transaction tx(t.db);
            int i = 0;
            for (const auto& e : t.repo->recent(3000, false)) {
                t.repo->setGroup(e.id, QStringLiteral("G%1").arg(i++ % 40));
            }
            tx.commit();
        }
        qint64 worst = 0;
        for (int i = 0; i < 3; ++i) {
            QElapsedTimer one;
            one.start();
            clipitto::ui::SettingsDialog dialog(Config{}, *t.repo, {});
            const qint64 built = one.elapsed();
            dialog.show();
            QCoreApplication::processEvents();
            perf::note(i == 0 ? "Settings, first time: built (ms)" : "Settings, again: built (ms)", QString::number(built));
            perf::note(i == 0 ? "Settings, first time: built and shown (ms)" : "Settings, again: built and shown (ms)",
                       QString::number(one.elapsed()));
            worst = std::max(worst, one.elapsed());
        }
        QVERIFY2(worst < StallWatchdog::scaled(1500), "Settings takes seconds to open");
    }

    // A search whose hits are all large copies: the list shows a few hundred characters of each.
    void searchThatFindsManyLargeCopies()
    {
        TestDb t;
        {
            clipitto::db::Transaction tx(t.db);
            for (int i = 0; i < 100; ++i) {
                QString text = QStringLiteral("zebracrossing %1\n").arg(i);
                while (text.size() < 300'000) {
                    text += perf::sampleText(i * 1000 + int(text.size())) + QLatin1Char('\n');
                }
                t.repo->ingest(text);
            }
            tx.commit();
        }
        QElapsedTimer read;
        read.start();
        QCOMPARE(t.repo->search(QStringLiteral("zebracrossing"), 100).size(), std::size_t(100));
        perf::note("search with 100 hits of 300 KB each, read (ms)", QString::number(read.elapsed()));
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QTest::qWait(100);
        StallWatchdog wd(250);
        QTest::keyClicks(popup.searchBar(), QStringLiteral("zebracrossing"));
        QTest::qWait(400);
        perf::note("the same search typed in the popup: longest stall (ms)", QString::number(wd.maxStallMs()));
        QVERIFY_NO_STALL(wd, "a search with 100 large hits");
    }

    // Long texts: what is slow grows with the size of the copies, not with their number (1.4.1). A file database, encrypted
    // where it can be, as the app has it: an in-memory one hides the cost of reading and writing pages.
    // CLIPITTO_PERF_LONG_N=800 is the 80 MB history the numbers in the release were measured with; indexing that much
    // takes minutes on a CI machine, so the default is 8 MB.
    void longTexts()
    {
        QTemporaryDir dir;
        clipitto::db::Db db(dir.filePath(QStringLiteral("long.db")));
        clipitto::db::configureConnection(db);
        clipitto::db::migrate(db);
        if (clipitto::db::encryptionSupported()) {
            db.rekey(QByteArray(32, 'k'));
        }
        clipitto::db::Repository repo(db);
        const auto longText = [](int i, int size) {
            QString text;
            text.reserve(size + 400);
            for (int line = 0; text.size() < size; ++line) {
                text += perf::sampleText(i * 100000 + line) + QLatin1Char('\n');
            }
            return text;
        };
        const auto timed = [](const char* name, const std::function<void()>& work) {
            QElapsedTimer t;
            t.start();
            work();
            const qint64 ms = t.elapsed();
            perf::note(name, QString::number(ms));
            return ms;
        };
        const int fromEnv = qEnvironmentVariableIntValue("CLIPITTO_PERF_LONG_N");
        const int copies = fromEnv > 0 ? fromEnv : 80;
        {
            clipitto::db::Transaction tx(db);
            for (int i = 0; i < copies / 2; ++i) { // half of them in groups nobody opened
                repo.setGroup(repo.ingest(longText(i, 100'000)).id, QStringLiteral("G%1").arg(i % 5));
            }
            repo.ingest(QStringLiteral("zebra qx")); // older than the rest of the history
            for (int i = copies / 2; i < copies; ++i) {
                repo.ingest(longText(i, 100'000));
            }
            tx.commit();
        }
        const QString megabyte = longText(900, 1'000'000);
        const qint64 first = timed("copy a new 1 MB text (ms)", [&] { repo.ingest(megabyte); });
        const qint64 again = timed("copy the same 1 MB text again (ms)", [&] { repo.ingest(megabyte); });
        const qint64 mixed = timed("search 'zebra qx' in long texts (ms)", [&] { QCOMPARE(repo.search(QStringLiteral("zebra qx"), 100).size(), size_t(1)); });
        timed("search 'docker gi' in long texts (ms)", [&] { QCOMPARE(repo.search(QStringLiteral("docker gi"), 100).size(), size_t(std::min(copies + 1, 100))); });
        timed("search 'docker' in long texts (ms)", [&] { QCOMPARE(repo.search(QStringLiteral("docker"), 100).size(), size_t(std::min(copies + 1, 100))); });
        timed("search 'qx' in long texts (ms)", [&] { QCOMPARE(repo.search(QStringLiteral("qx"), 100).size(), size_t(1)); });
        timed("search 'gi' in long texts (ms)", [&] { QCOMPARE(repo.search(QStringLiteral("gi"), 100).size(), size_t(std::min(copies + 1, 100))); });

        const Config cfg = quietConfig();
        PopupWindow popup(repo, cfg);
        const qint64 open = timed("open the popup, long texts in closed groups (ms)", [&] { popup.showPopup(); });
        popup.hidePopup();
        timed("open it again (ms)", [&] { popup.showPopup(); });
        timed("only its Recent copies, read (ms)", [&] { repo.recentUnpinned(cfg.recentCount); });
        timed("only its groups, read (ms)", [&] { QCOMPARE(repo.groupTree().size(), size_t(5)); repo.favorites(); });
        QVERIFY2(again * 2 < first, "copying the same text again indexes it again");
        QVERIFY2(mixed < StallWatchdog::scaled(50), "one short word makes the search read the whole history");
        QVERIFY2(open < StallWatchdog::scaled(75), "opening the popup reads the copies in closed groups");
    }

    void reopenFiftyTimes()
    {
        TestDb t;
        perf::fill(t.db, *t.repo, 0, 5000);
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QTest::qWait(100);
        popup.hidePopup();
        const qint64 rssBefore = perf::residentKb();
        QVector<qint64> times;
        StallWatchdog wd;
        for (int i = 0; i < 50; ++i) {
            QElapsedTimer one;
            one.start();
            popup.showPopup();
            QTest::qWait(10);
            times << one.elapsed();
            popup.hidePopup();
            QTest::qWait(5);
        }
        const qint64 rssGrowth = perf::residentKb() - rssBefore;
        qint64 first = 0;
        qint64 last = 0;
        for (int i = 0; i < 10; ++i) {
            first += times[i];
            last += times[40 + i];
        }
        perf::note("reopen: first 10 / last 10 (ms)", QStringLiteral("%1 / %2").arg(first).arg(last));
        perf::note("reopen: RSS growth (KiB)", QString::number(rssGrowth));
        QVERIFY2(last <= first * 3 + 200, "reopening slows down");
        if (rssBefore > 0 && !perf::underSanitizer()) { // a sanitizer keeps freed memory back, so RSS says nothing
            QVERIFY2(rssGrowth < 30 * 1024, "reopening 50 times grows memory");
        }
        QVERIFY_NO_STALL(wd, "popup reopen x50");
    }

    // The list never holds more than the search limit (100 rows) plus headers, so "50k rows" cannot be scrolled: the
    // longest list is a 100-row search result, scrolled here by keys and by the scroll bar.
    void fastScrollThroughAFullList()
    {
        TestDb& t = big();
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        QTest::keyClicks(popup.searchBar(), QStringLiteral("docker"));
        QTRY_VERIFY_WITH_TIMEOUT(popup.model()->rowCount() >= 100, 3000);
        StallWatchdog wd;
        for (int i = 0; i < 120; ++i) {
            QTest::keyClick(popup.view(), Qt::Key_Down);
        }
        for (int i = 0; i < 10; ++i) {
            QTest::keyClick(popup.view(), Qt::Key_PageDown);
        }
        auto* bar = popup.view()->verticalScrollBar();
        for (int v = bar->minimum(); v <= bar->maximum(); v += qMax(1, bar->pageStep() / 2)) {
            bar->setValue(v);
            QCoreApplication::processEvents();
        }
        QVERIFY_NO_STALL(wd, "popup scroll through 100 rows");
    }

    void mixedRows()
    {
        TestDb t;
        perf::fill(t.db, *t.repo, 0, 200);
        for (int i = 0; i < 10; ++i) {
            t.repo->ingestImage(perf::fakePicture(i, 3840, 2160));
        }
        for (int i = 0; i < 5; ++i) {
            t.repo->ingest(QString(200000, QLatin1Char('a' + i)) + QStringLiteral(" long %1").arg(i)); // 200 KB, no breaks
        }
        for (int i = 0; i < 5; ++i) {
            QStringList files;
            for (int f = 0; f < 3000; ++f) {
                files << QStringLiteral("/home/user/projects/some/deep/folder/file_%1_%2.txt").arg(i).arg(f);
            }
            t.repo->ingest(files.join(QLatin1Char('\n')));
        }
        Config cfg = quietConfig();
        cfg.recentCount = 40;
        PopupWindow popup(*t.repo, cfg);
        StallWatchdog wd;
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        QTest::qWait(100);
        const QPixmap shot = popup.grab(); // paints every visible row
        QVERIFY(!shot.isNull());
        for (int i = 0; i < 30; ++i) {
            QTest::keyClick(popup.view(), Qt::Key_Down);
        }
        QVERIFY_NO_STALL(wd, "popup mixed rows (pictures, 200 KB, 3000 lines)");
    }

    // Thumbnails are decoded when a row is first painted (HistoryModel::ThumbnailRole, then cached): small PNGs, on the
    // GUI thread. With 40 pictures in the list the first paint must stay quick.
    void thumbnailsFirstPaint()
    {
        TestDb t;
        for (int i = 0; i < 40; ++i) {
            t.repo->ingestImage(perf::fakePicture(i));
        }
        Config cfg = quietConfig();
        cfg.recentCount = 40;
        PopupWindow popup(*t.repo, cfg);
        StallWatchdog wd;
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        popup.grab();
        for (int i = 0; i < 40; ++i) {
            QTest::keyClick(popup.view(), Qt::Key_Down);
        }
        popup.grab();
        QVERIFY_NO_STALL(wd, "popup 40 thumbnails first paint");
    }

    void hoverPreviewOfABigPicture()
    {
        TestDb t;
        const auto id = t.repo->ingestImage(perf::fakePicture(1, 7680, 4320)).id;
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        const QModelIndex image = popup.model()->findEntry(id);
        QVERIFY(image.isValid());
        auto* view = popup.view();
        StallWatchdog wd;
        for (int i = 0; i < 20; ++i) {
            QHelpEvent hover(QEvent::ToolTip, view->visualRect(image).center(),
                             view->viewport()->mapToGlobal(view->visualRect(image).center()));
            QCoreApplication::sendEvent(view->viewport(), &hover);
            QTest::qWait(5);
        }
        QVERIFY(view->imagePreview() && view->imagePreview()->isVisible());
        QVERIFY_NO_STALL(wd, "popup hover preview of an 8K picture");
    }

    void hideAndShowDuringASearch()
    {
        TestDb& t = big();
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        StallWatchdog wd;
        for (int round = 0; round < 10; ++round) {
            QTest::keyClicks(popup.searchBar(), QStringLiteral("dep"));
            popup.hidePopup();
            QTest::qWait(30);
            popup.showPopup();
            QTest::qWait(30);
        }
        QTest::qWait(300);
        QVERIFY(popup.isVisible());
        QVERIFY_NO_STALL(wd, "popup hide/show during search x10");
    }

    // ---------------- Regex search (re:) ----------------

    // A pattern that backtracks without end on long texts: typed in the popup, it must neither stall the GUI thread nor
    // run past the 0.3 s budget, and it says so.
    void catastrophicRegexNeitherStallsNorOverruns()
    {
        TestDb t;
        const QString heavy = QStringLiteral("see ") + QString(clipitto::RegexQuery::kMaxScanChars - 20, QLatin1Char('a')) + QLatin1Char('b');
        {
            clipitto::db::Transaction tx(t.db);
            for (int i = 0; i < 300; ++i) {
                t.repo->ingest(heavy + QString::number(i));
            }
            tx.commit();
        }
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        StallWatchdog wd;
        QElapsedTimer timer;
        timer.start();
        QTest::keyClicks(popup.searchBar(), QStringLiteral("re:(a+)+$"));
        QTRY_VERIFY_WITH_TIMEOUT(popup.controller()->regexState() == SearchController::RegexState::Stopped,
                                 StallWatchdog::scaled(2000));
        const qint64 took = timer.elapsed();
        QVERIFY(!popup.controller()->isRegexRunning());
        QCOMPARE(popup.searchNote()->text(), QStringLiteral("stopped after 0.3 s: simplify the pattern"));
        QVERIFY(!popup.searchNote()->isHidden());
        perf::note("re:(a+)+$ typed to stopped (ms)", QString::number(took));
        // typing (about 100 ms debounce) + the 300 ms budget + one slice
        QVERIFY2(took <= StallWatchdog::scaled(900), qPrintable(QStringLiteral("took %1 ms").arg(took)));
        QVERIFY_NO_STALL(wd, "regex: catastrophic pattern typed");
    }

    void aRegexOverFiftyThousandCopiesDoesNotStall()
    {
        TestDb& t = big();
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        StallWatchdog wd;
        QTest::keyClicks(popup.searchBar(), QStringLiteral("re:docker\\s+compose.*n4\\d{3}$"));
        QTRY_VERIFY_WITH_TIMEOUT(popup.controller()->regexState() != SearchController::RegexState::None
                                     && !popup.controller()->isRegexRunning() && !popup.controller()->isPending(),
                                 StallWatchdog::scaled(3000));
        QVERIFY_NO_STALL(wd, "regex: docker.*compose over 50k");
    }

    void typingARegexKeyByKeyNeverStalls()
    {
        TestDb& t = big();
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        StallWatchdog wd;
        for (const QChar c : QStringLiteral("re:(kube|git)\\s+(com|dep)")) { // incomplete patterns on the way
            QTest::keyClick(popup.searchBar(), c.toLatin1());
            QTest::qWait(30);
        }
        QTest::qWait(500);
        QVERIFY_NO_STALL(wd, "regex: typing a pattern in 50k copies");
    }

    // ---------------- Search ----------------

    void typingInFiftyThousandCopies()
    {
        TestDb& t = big();
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        StallWatchdog wd;
        const QString typed = QStringLiteral("docker compose n4999");
        for (const QChar c : typed) {
            QTest::keyClick(popup.searchBar(), c.toLatin1());
            QTest::qWait(40);
        }
        QTest::qWait(400);
        QVERIFY_NO_STALL(wd, "search: typing in 50k copies");
    }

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
        measure(*big().repo, "close matches, 50,000 copies");
        measure(*big().repo, "the same, newest 5,000 only", true);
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
    void typingAMistypedPhraseInFiftyThousandCopies()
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
            perf::note("typing in 50,000 copies: longest stall (ms)", QStringLiteral("%1: %2").arg(QString::fromLatin1(typed)).arg(wd.maxStallMs()));
            QVERIFY_NO_STALL(wd, "search: typing a mistyped phrase in 50k copies");
        }
    }

    void theFilters_data()
    {
        QTest::addColumn<QString>("query");
        QTest::newRow("img") << QStringLiteral("img:");
        QTest::newRow("img word") << QStringLiteral("img: 1920");
        QTest::newRow("group") << QStringLiteral("group:work");
        QTest::newRow("any group") << QStringLiteral("group:");
        QTest::newRow("since") << QStringLiteral("since:3d");
        QTest::newRow("since+word") << QStringLiteral("since:2h docker");
        QTest::newRow("short word (LIKE)") << QStringLiteral("gi");
        QTest::newRow("two letters+number") << QStringLiteral("n4");
        QTest::newRow("text:") << QStringLiteral("text: kubectl");
    }

    void theFilters()
    {
        QFETCH(QString, query);
        TestDb& t = big();
        HistoryModel model;
        SearchController controller(*t.repo, model);
        StallWatchdog wd;
        controller.setQuery(query);
        controller.refresh();
        QTest::qWait(30);
        QVERIFY_NO_STALL(wd, qPrintable(QStringLiteral("search: %1 over 50k").arg(query)));
    }

    // p[] with 5k password copies, unlocked: every password is opened to match.
    void passwordSearchWithFiveThousandUnlocked()
    {
        TestDb t;
        auto keys = std::make_shared<FakeKeyStore>();
        clipitto::PasswordKeeper keeper(*t.repo, keys);
        keeper.setKdfCost({64, 1});
        std::optional<bool> ok;
        keeper.setMasterPassword("master", [&ok](bool r) { ok = r; });
        QTRY_VERIFY(ok.has_value());
        const auto& v = keeper.vault();
        QElapsedTimer seal;
        seal.start();
        // One sealed blob reused (sealing costs ~1.4 ms each); opening each is what a p[] search pays for.
        const QByteArray sealed = v.seal("pw-x-xyz");
        for (int i = 0; i < 5000; ++i) { // ingestSecret opens its own transaction
            t.repo->ingestSecret(sealed, v.match(QByteArray("pw-") + QByteArray::number(i)), QStringLiteral("App%1").arg(i % 50), QString());
        }
        ok.reset();
        keeper.unlock("master", [&ok](bool r) { ok = r; });
        QTRY_VERIFY(ok.has_value());
        QVERIFY(keeper.isUnlocked());
        perf::note("seal 5000 passwords (ms)", QString::number(seal.elapsed()));
        HistoryModel model;
        SearchController controller(*t.repo, model);
        controller.setPasswords(&keeper);
        // One selective query: every sealed password is opened (X25519) to look for it, on the GUI thread.
        StallWatchdog wd;
        controller.setPasswordQuery(QStringLiteral("zzz-not-there"), true);
        controller.refresh();
        QTest::qWait(30);
        const qint64 max = wd.finish();
        const bool within = wd.report("search: p[] with 5k unlocked passwords");
        QVERIFY2(max < StallWatchdog::scaled(3000), "a p[] search over 5k passwords takes seconds");
        // KNOWN STALL (not fixed, needs the search off the GUI thread or an unlocked in-memory index of the
        // passwords, which must not exist): about 80 us per password, so ~400 ms (debug) per keystroke at 5k.
        if (!within) { // a known stall: expected to fail until the search leaves the GUI thread; passing is fine too
            QEXPECT_FAIL("", "p[] opens every sealed password on the GUI thread (linear in the number of passwords)", Continue);
        }
        QVERIFY(within);
    }

    // A burst of copies arrives while the user types: neither blocks the other.
    void searchDuringACopyBurst()
    {
        TestDb t;
        perf::fill(t.db, *t.repo, 0, 20000);
        clipitto::CapturePipeline pipeline(*t.repo, 100000, 1 << 20);
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        connect(&pipeline, &clipitto::CapturePipeline::stored, &popup, [&popup](qint64, bool) { popup.historyChanged(); });
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        int sent = 0;
        QTimer burst;
        burst.setInterval(2);
        connect(&burst, &QTimer::timeout, &burst, [&] {
            pipeline.process(perf::sampleText(100000 + sent), {QStringLiteral("text/plain")});
            if (++sent >= 200) {
                burst.stop();
            }
        });
        StallWatchdog wd;
        burst.start();
        for (const QChar c : QStringLiteral("docker commit")) {
            QTest::keyClick(popup.searchBar(), c.toLatin1());
            QTest::qWait(25);
        }
        QTRY_VERIFY_WITH_TIMEOUT(sent >= 200, 10000);
        QTest::qWait(300);
        QVERIFY_NO_STALL(wd, "search: typing during a 200-copy burst");
    }

    // Typing fast: queries are debounced, so far fewer run than keys were pressed.
    void staleSearchesAreDropped()
    {
        TestDb& t = big();
        const Config cfg = quietConfig();
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowExposed(&popup));
        const int before = popup.controller()->queriesRun();
        // A query that every row matches (the test vocabulary is 18 words): FTS ranks all 50k on the GUI thread.
        StallWatchdog wd(250);
        QTest::keyClicks(popup.searchBar(), QStringLiteral("kubectl deploy server"));
        QTest::qWait(500);
        const int ran = popup.controller()->queriesRun() - before;
        perf::note("queries run for 21 keys typed at once", QString::number(ran));
        QVERIFY2(ran <= 3, "every key started a query");
        QVERIFY_NO_STALL(wd, "search: stale searches dropped");
    }

    // The search index (FTS5) next to the text: a 20k import must not balloon the file.
    void indexSizeAfterALargeImport()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("big.db"));
        qint64 textBytes = 0;
        {
            clipitto::db::Db db(path);
            clipitto::db::configureConnection(db);
            clipitto::db::migrate(db);
            clipitto::db::Repository repo(db);
            for (int i = 0; i < 20000; ++i) {
                textBytes += perf::sampleText(i).toUtf8().size();
            }
            perf::fill(db, repo, 0, 20000);
            repo.optimize();
            db.exec("PRAGMA wal_checkpoint(TRUNCATE)");
        }
        const qint64 size = QFileInfo(path).size();
        perf::note("text bytes / db file bytes", QStringLiteral("%1 / %2").arg(textBytes).arg(size));
        // By design about 7x: the trigram index that makes substring search work.
        QVERIFY2(size < textBytes * 10, "the database is more than ten times the text it holds");
    }
};

QTEST_MAIN(TestPerfPopup)
#include "tst_perf_popup.moc"
