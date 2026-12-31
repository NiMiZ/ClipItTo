// The 1.7.0 additions end to end, in the popup and the daemon (offscreen): what fits a copy, Edit then paste, the big
// preview, Compare, Type it out, the typing-mistake search and the latest copy back on an empty clipboard.
#include "ControlChannel.h"
#include "Daemon.h"
#include "HistoryModel.h"
#include "HistoryView.h"
#include "PasteAs.h"
#include "PopupWindow.h"
#include "Prompts.h"
#include "SearchBar.h"
#include "SearchController.h"
#include "TestDb.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>

using namespace clipitto;
using clipitto::ui::PopupWindow;

namespace {

class FakeControl : public ControlChannel {
public:
    StartResult start(QString*) override { return StartResult::Ok; }
};

struct Fixture {
    TestDb t;
    std::unique_ptr<PopupWindow> popup;

    Fixture()
    {
        Config cfg;
        cfg.hideOnFocusLoss = false;
        popup = std::make_unique<PopupWindow>(*t.repo, cfg);
    }

    qint64 add(const QString& text) { return t.repo->ingest(text).id; }

    // The action of the Paste as menu (Shift+Enter) of copy `id` whose text starts with `label` (& ignored), in the
    // menu or its "Others" submenu. `owner` keeps the menu alive.
    QAction* pasteAs(qint64 id, const QString& label, std::unique_ptr<QMenu>& owner)
    {
        owner.reset(popup->createPasteAsMenu(*t.repo->get(id), popup.get()));
        return find(owner.get(), label);
    }

    QAction* context(qint64 id, const QString& label, std::unique_ptr<QMenu>& owner)
    {
        owner.reset(popup->createContextMenu(*t.repo->get(id), popup.get()));
        return find(owner.get(), label);
    }

    static QAction* find(const QMenu* menu, const QString& label)
    {
        for (QAction* a : menu->actions()) {
            if (QString(a->text()).remove(QLatin1Char('&')).startsWith(label)) {
                return a;
            }
            if (a->menu()) {
                if (QAction* inside = find(a->menu(), label)) {
                    return inside;
                }
            }
        }
        return nullptr;
    }
};

// Runs `open` (which shows a modal dialog) and hands the dialog to `look` once it is up; the dialog is closed after.
template <typename Open, typename Look>
bool withDialog(Open open, Look look)
{
    bool seen = false;
    QTimer::singleShot(0, qApp, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog) {
            seen = true;
            look(dialog);
            if (dialog->isVisible()) {
                dialog->reject();
            }
        }
    });
    open();
    return seen;
}

} // namespace

class TestCopyActions : public QObject {
    Q_OBJECT

private:
    DaemonOptions options() const
    {
        DaemonOptions o;
        o.configPath = m_dir.filePath(QStringLiteral("config.toml"));
        o.databasePath = m_dir.filePath(QStringLiteral("data/history.db"));
        o.syntheticPaste = [](PasteKeys) { return false; }; // never press real keys on the test machine
        o.restoreClipboardDelayMs = 0;
        return o;
    }

    void writeConfig(const QByteArray& text) const
    {
        QFile file(options().configPath);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(text);
    }

    QTemporaryDir m_dir;

private slots:
    void init()
    {
        QFile::remove(options().configPath);
        QFile::remove(options().databasePath);
        QGuiApplication::clipboard()->clear();
    }

    // --- What fits the copy ---

    void aLinkIsOpenedInTheBrowserAndNothingIsPasted()
    {
        Fixture f;
        QList<QUrl> opened;
        f.popup->setOpenUrl([&](const QUrl& url) {
            opened << url;
            return true;
        });
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        std::unique_ptr<QMenu> menu;
        QAction* open = f.pasteAs(f.add(QStringLiteral("https://example.org/page?x=1")), QStringLiteral("Open the link"), menu);
        QVERIFY(open);
        open->trigger();
        QCOMPARE(opened, QList<QUrl>{QUrl(QStringLiteral("https://example.org/page?x=1"))});
        QCOMPARE(pasted.count(), 0);

        QAction* mail = f.pasteAs(f.add(QStringLiteral("someone@example.org")), QStringLiteral("Write to this address"), menu);
        QVERIFY(mail);
        mail->trigger();
        QCOMPARE(opened.last().scheme(), QStringLiteral("mailto"));
        QCOMPARE(opened.last().path(), QStringLiteral("someone@example.org"));
    }

    void ordinaryTextAndScriptAddressesGetNoSuchItems()
    {
        Fixture f;
        std::unique_ptr<QMenu> menu;
        for (const char* text : {"just some words", "javascript:alert(1)", "file:///C:/Windows/notepad.exe"}) {
            const qint64 id = f.add(QString::fromLatin1(text));
            for (const char* label : {"Open the link", "Write to this address", "Result:", "As rgb", "As #"}) {
                QVERIFY2(!f.pasteAs(id, QString::fromLatin1(label), menu), text);
            }
        }
    }

    void aFolderIsOpenedOnlyWhenItIsThere()
    {
        Fixture f;
        QList<QUrl> opened;
        QStringList said;
        f.popup->setOpenUrl([&](const QUrl& url) {
            opened << url;
            return true;
        });
        f.popup->setNotify([&](QWidget*, const QString& message) { said << message; });
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("note.txt"));
        {
            QFile out(file);
            QVERIFY(out.open(QIODevice::WriteOnly));
        }
        std::unique_ptr<QMenu> menu;
        QAction* open = f.pasteAs(f.add(QDir::toNativeSeparators(file)), QStringLiteral("Open its folder"), menu);
        QVERIFY(open);
        open->trigger();
        QCOMPARE(opened.size(), 1);
        QCOMPARE(QDir(opened[0].toLocalFile()).canonicalPath(), QDir(dir.path()).canonicalPath()); // the folder, not the file

        QAction* gone = f.pasteAs(f.add(QDir::toNativeSeparators(dir.filePath(QStringLiteral("gone.txt")))),
                                  QStringLiteral("Open its folder"), menu);
        QVERIFY(gone);
        gone->trigger();
        QCOMPARE(opened.size(), 1);
        QCOMPARE(said.size(), 1);
    }

    void aSumAndAColourArePasted()
    {
        Fixture f;
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        std::unique_ptr<QMenu> menu;
        QAction* sum = f.pasteAs(f.add(QStringLiteral("12*1.17")), QStringLiteral("Result: 14.04"), menu);
        QVERIFY(sum);
        sum->trigger();
        QCOMPARE(pasted.takeFirst().at(0).toString(), QStringLiteral("14.04"));
        QAction* colour = f.pasteAs(f.add(QStringLiteral("#ff8800")), QStringLiteral("As rgb(255, 136, 0)"), menu);
        QVERIFY(colour);
        colour->trigger();
        QCOMPARE(pasted.takeFirst().at(0).toString(), QStringLiteral("rgb(255, 136, 0)"));
    }

    // --- Edit, then paste ---

    void editThenPasteLeavesTheCopyAsItWas()
    {
        Fixture f;
        const qint64 id = f.add(QStringLiteral("helo world"));
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        QSignalSpy kept(f.popup.get(), &PopupWindow::keepEditedRequested);
        QString offered;
        f.popup->setPasteEditPrompt([&](QWidget*, const QString& text) {
            offered = text;
            return std::optional(ui::PasteEdit{QStringLiteral("hello world"), false});
        });
        std::unique_ptr<QMenu> menu;
        QAction* edit = f.pasteAs(id, QStringLiteral("Edit, then paste"), menu);
        QVERIFY(edit);
        edit->trigger();
        QCOMPARE(offered, QStringLiteral("helo world"));
        QCOMPARE(pasted.takeFirst().at(0).toString(), QStringLiteral("hello world"));
        QCOMPARE(kept.count(), 0);
        QCOMPARE(f.t.repo->get(id)->content, QStringLiteral("helo world"));

        // Kept as a new copy when asked; not when nothing was changed.
        f.popup->setPasteEditPrompt([](QWidget*, const QString&) { return std::optional(ui::PasteEdit{QStringLiteral("hello world"), true}); });
        edit->trigger();
        QCOMPARE(kept.takeFirst().at(0).toString(), QStringLiteral("hello world"));
        QCOMPARE(pasted.count(), 1);
        pasted.clear();
        f.popup->setPasteEditPrompt([](QWidget*, const QString& text) { return std::optional(ui::PasteEdit{text, true}); });
        edit->trigger();
        QCOMPARE(kept.count(), 0);
        QCOMPARE(pasted.count(), 1);
        pasted.clear();

        // Cancelled, or emptied: nothing is pasted.
        f.popup->setPasteEditPrompt([](QWidget*, const QString&) { return std::optional<ui::PasteEdit>(); });
        edit->trigger();
        f.popup->setPasteEditPrompt([](QWidget*, const QString&) { return std::optional(ui::PasteEdit{QString(), true}); });
        edit->trigger();
        QCOMPARE(pasted.count(), 0);
        QCOMPARE(kept.count(), 0);
    }

    void theEditBoxShowsTheTextAndAnswersWithTheChange()
    {
        std::optional<ui::PasteEdit> answer;
        QVERIFY(withDialog([&] { answer = ui::defaultPasteEditPrompt()(nullptr, QStringLiteral("first\nsecond")); },
                           [](QDialog* dialog) {
                               auto* box = dialog->findChild<QPlainTextEdit*>(QStringLiteral("pasteEditBox"));
                               auto* keep = dialog->findChild<QCheckBox*>(QStringLiteral("pasteEditKeepBox"));
                               QVERIFY(box && keep);
                               QCOMPARE(box->toPlainText(), QStringLiteral("first\nsecond"));
                               QVERIFY(!keep->isChecked()); // off: this paste only
                               box->setPlainText(QStringLiteral("changed"));
                               keep->setChecked(true);
                               dialog->accept();
                           }));
        QVERIFY(answer.has_value());
        QCOMPARE(answer->text, QStringLiteral("changed"));
        QVERIFY(answer->keep);
        QVERIFY(withDialog([&] { answer = ui::defaultPasteEditPrompt()(nullptr, QStringLiteral("x")); }, [](QDialog*) {}));
        QVERIFY(!answer.has_value()); // closed without Paste
    }

    // --- The big preview ---

    void spaceShowsTheWholeCopyButNeverAPassword()
    {
        Fixture f;
        const QString longText = QStringLiteral("line\n").repeated(400);
        const qint64 id = f.add(longText);
        QStringList shown;
        f.popup->setPreviewView([&](QWidget*, const QString& text, const QImage& picture) {
            QVERIFY(picture.isNull());
            shown << text;
        });
        f.popup->showPopup();
        QVERIFY(QTest::qWaitForWindowActive(f.popup.get()));
        f.popup->view()->selectIndex(f.popup->model()->findEntry(id));
        f.popup->view()->setFocus();
        QTest::keyClick(f.popup->view(), Qt::Key_Space);
        QCOMPARE(shown, QStringList{longText});
        QVERIFY(f.popup->isVisible()); // nothing was pasted, the popup stays

        // While searching, Space belongs to the search box.
        f.popup->searchBar()->setText(QStringLiteral("line"));
        f.popup->refresh();
        f.popup->view()->selectIndex(f.popup->model()->findEntry(id));
        f.popup->view()->setFocus();
        QTest::keyClick(f.popup->view(), Qt::Key_Space);
        QCOMPARE(shown.size(), 1);
        QCOMPARE(f.popup->searchBar()->text(), QStringLiteral("line "));

        // A password row: nothing is shown, and its menu has no Preview.
        f.popup->searchBar()->clear();
        const qint64 secret = f.t.repo->ingestSecret(QByteArray("sealed"), QStringLiteral("m1"), QString(), QString()).id;
        f.popup->refresh();
        f.popup->previewIndex(f.popup->model()->findEntry(secret));
        QCOMPARE(shown.size(), 1);
        std::unique_ptr<QMenu> menu;
        QVERIFY(!f.context(secret, QStringLiteral("Preview"), menu));
        QVERIFY(f.context(id, QStringLiteral("Preview"), menu));
    }

    void thePreviewWindowHoldsTheTextAndSpaceClosesIt()
    {
        const QString text = QStringLiteral("<b>not bold</b>\nsecond line");
        bool closedBySpace = false;
        QVERIFY(withDialog([&] { ui::defaultPreviewView()(nullptr, text, QImage()); }, [&](QDialog* dialog) {
            auto* view = dialog->findChild<QPlainTextEdit*>(QStringLiteral("previewText"));
            QVERIFY(view);
            QCOMPARE(view->toPlainText(), text); // plain: markup in a copy is shown, not rendered
            QVERIFY(view->isReadOnly());
            QTest::keyClick(view, Qt::Key_Space);
            closedBySpace = !dialog->isVisible();
        }));
        QVERIFY(closedBySpace);

        QImage picture(40, 30, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(withDialog([&] { ui::defaultPreviewView()(nullptr, QString(), picture); }, [](QDialog* dialog) {
            auto* label = dialog->findChild<QLabel*>(QStringLiteral("previewPicture"));
            QVERIFY(label);
            QCOMPARE(label->pixmap().size(), QSize(40, 30)); // a small picture is not blown up
        }));
    }

    // --- Compare ---

    void twoCopiesAreComparedAndPasswordsStayOut()
    {
        Fixture f;
        const qint64 first = f.add(QStringLiteral("a\nb\nc"));
        const qint64 second = f.add(QStringLiteral("a\nx\nc"));
        QList<QPair<QString, QString>> compared;
        f.popup->setCompareView([&](QWidget*, const QString& left, const QString& right) { compared.append({left, right}); });
        std::unique_ptr<QMenu> menu;
        QVERIFY(!f.context(second, QStringLiteral("Compare with the remembered copy"), menu)); // nothing remembered yet
        QAction* remember = f.context(first, QStringLiteral("Compare: remember this copy"), menu);
        QVERIFY(remember);
        remember->trigger();
        QCOMPARE(f.popup->rememberedForCompare(), first);
        QVERIFY(!f.context(first, QStringLiteral("Compare with the remembered copy"), menu)); // not with itself
        QAction* compare = f.context(second, QStringLiteral("Compare with the remembered copy"), menu);
        QVERIFY(compare);
        compare->trigger();
        QCOMPARE(compared.size(), 1);
        QCOMPARE(compared[0].first, QStringLiteral("a\nb\nc"));
        QCOMPARE(compared[0].second, QStringLiteral("a\nx\nc"));

        // A password copy offers neither item.
        const qint64 secret = f.t.repo->ingestSecret(QByteArray("sealed"), QStringLiteral("m2"), QString(), QString()).id;
        QVERIFY(!f.context(secret, QStringLiteral("Compare"), menu));

        // The remembered copy was deleted meanwhile: said, and forgotten.
        QStringList said;
        f.popup->setNotify([&](QWidget*, const QString& message) { said << message; });
        f.t.repo->remove(first);
        f.popup->compareWithRemembered(second);
        QCOMPARE(compared.size(), 1);
        QCOMPARE(said.size(), 1);
        QCOMPARE(f.popup->rememberedForCompare(), qint64(0));
    }

    void theCompareWindowMarksWhatDiffers()
    {
        QVERIFY(withDialog([] { ui::defaultCompareView()(nullptr, QStringLiteral("a\nb\nc"), QStringLiteral("a\nx\nc\nd")); },
                           [](QDialog* dialog) {
                               auto* summary = dialog->findChild<QLabel*>(QStringLiteral("compareSummary"));
                               auto* left = dialog->findChild<QPlainTextEdit*>(QStringLiteral("compareLeft"));
                               auto* right = dialog->findChild<QPlainTextEdit*>(QStringLiteral("compareRight"));
                               QVERIFY(summary && left && right);
                               QVERIFY2(summary->text().startsWith(QLatin1String("1 lines only in the first (left), 2 only")),
                                        qPrintable(summary->text()));
                               // The same line stands at the same height on both sides: a missing line is an empty one.
                               QCOMPARE(left->toPlainText(), QStringLiteral("a\nb\n\nc\n"));
                               QCOMPARE(right->toPlainText(), QStringLiteral("a\n\nx\nc\nd"));
                           }));
        QVERIFY(withDialog([] { ui::defaultCompareView()(nullptr, QStringLiteral("same\r\n"), QStringLiteral("same")); },
                           [](QDialog* dialog) {
                               QCOMPARE(dialog->findChild<QLabel*>(QStringLiteral("compareSummary"))->text(),
                                        QStringLiteral("The two copies are the same."));
                           }));
    }

    // --- Search that forgives a typing mistake ---

    void aMistypedWordFindsTheCopyUnderAHeadingThatSaysSo()
    {
        Fixture f;
        const qint64 id = f.add(QStringLiteral("please receive the parcel on Tuesday"));
        f.add(QStringLiteral("something else entirely"));
        f.popup->showPopup();
        f.popup->searchBar()->setText(QStringLiteral("recieve"));
        f.popup->refresh();
        const QModelIndex row = f.popup->model()->findEntry(id);
        QVERIFY(row.isValid());
        QCOMPARE(f.popup->model()->index(0, 0).data(Qt::DisplayRole).toString(), QStringLiteral("Nothing matches exactly. Close matches:"));

        // An exact match is listed as always, with no heading and no close matches next to it.
        f.popup->searchBar()->setText(QStringLiteral("receive"));
        f.popup->refresh();
        QCOMPARE(f.popup->model()->entryAt(f.popup->model()->index(0, 0))->id, id);
        QCOMPARE(f.popup->model()->rowCount(), 1);

        f.popup->searchBar()->setText(QStringLiteral("zzqqxxyy"));
        f.popup->refresh();
        QVERIFY(!f.popup->model()->findEntry(id).isValid());
    }

    // search_all: on, a search finds copies too old to be listed; off, it stays in what the list shows without a search.
    void searchLooksThroughAllCopiesOrOnlyTheListedOnes()
    {
        Fixture f;
        const qint64 pinned = f.add(QStringLiteral("needle pinned receive"));
        f.t.repo->setPinned(pinned, true);
        const qint64 old = f.add(QStringLiteral("needle old receive"));
        for (int i = 0; i < 40; ++i) {
            f.add(QStringLiteral("filler %1").arg(i));
        }
        const qint64 fresh = f.add(QStringLiteral("needle fresh receive"));
        Config config;
        config.hideOnFocusLoss = false;
        config.recentCount = 5;
        config.scrollCount = 5;
        f.popup->applyConfig(config);
        f.popup->showPopup();
        const auto found = [&](const QString& query) {
            f.popup->searchBar()->setText(query);
            f.popup->refresh();
            QSet<qint64> ids;
            for (const qint64 id : {pinned, old, fresh}) {
                if (f.popup->model()->findEntry(id).isValid()) {
                    ids << id;
                }
            }
            return ids;
        };
        const QStringList queries = {QStringLiteral("needle"), QStringLiteral("text: needle"), QStringLiteral("re:need.e"),
                                     QStringLiteral("ne"), QStringLiteral("recieve")}; // word, filter, pattern, short, mistyped
        QVERIFY(!found(QString()).contains(old)); // not in the list, but
        for (const QString& query : queries) {
            QVERIFY2(found(query) == (QSet<qint64>{pinned, old, fresh}), qPrintable(query));
        }
        config.searchAll = false;
        f.popup->applyConfig(config);
        for (const QString& query : queries) {
            QVERIFY2(found(query) == (QSet<qint64>{pinned, fresh}), qPrintable(query));
        }
        QVERIFY(found(QStringLiteral("old")).isEmpty());

        config.showSavedOnTop = false; // one list by age: the old pinned copy is not in it
        f.popup->applyConfig(config);
        QCOMPARE(found(QStringLiteral("needle")), QSet<qint64>{fresh});
    }

    // Scrolling to the end loads older copies, up to scroll_count; a refresh keeps them, opening the popup again does not.
    void scrollingDownLoadsOlderCopies()
    {
        Fixture f;
        const qint64 pinned = f.add(QStringLiteral("pinned"));
        f.t.repo->setPinned(pinned, true);
        for (int i = 0; i < 300; ++i) {
            f.add(QStringLiteral("copy %1").arg(i));
        }
        f.popup->showPopup();
        const auto* model = f.popup->model();
        QTest::qWait(50); // the view must not read on by itself
        const int around = 3; // the Pinned header, the pinned copy, the Recent header
        QCOMPARE(model->rowCount(), around + 50);
        QScrollBar* bar = f.popup->view()->verticalScrollBar();
        const auto toTheEnd = [&] {
            bar->setValue(bar->maximum());
            QTest::qWait(30);
        };
        toTheEnd();
        QCOMPARE(model->rowCount(), around + 100);
        const QModelIndex last = model->index(model->rowCount() - 1, 0);
        QCOMPARE(model->entryAt(last)->content, QStringLiteral("copy 200")); // in order, none twice, none left out
        QVERIFY(model->isRecent(last));
        f.popup->refresh(); // a star, a new copy...
        QCOMPARE(model->rowCount(), around + 100);
        toTheEnd();
        toTheEnd();
        toTheEnd();
        toTheEnd();
        QCOMPARE(model->rowCount(), around + 200); // scroll_count
        QCOMPARE(model->entryAt(model->index(model->rowCount() - 1, 0))->content, QStringLiteral("copy 100"));

        f.popup->searchBar()->setText(QStringLiteral("copy"));
        f.popup->refresh();
        QTest::qWait(30); // the shorter list pulls the scroll bar back to its end: not the user, so nothing is added
        QCOMPARE(model->rowCount(), 100); // search_results
        f.popup->hidePopup();
        f.popup->showPopup();
        QCOMPARE(model->rowCount(), around + 50);
    }

    // The same for a search: every kind goes on where it stopped, in order, with none twice and none left out.
    void scrollingDownASearchLoadsOlderMatches_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<bool>("all");
        for (const bool all : {true, false}) {
            for (const char* query : {"copy", "copy co", "co", "text: copy", "re:cop.", "group:g"}) {
                QTest::addRow("%s, %s", query, all ? "whole history" : "listed copies") << QString::fromLatin1(query) << all;
            }
        }
    }
    void scrollingDownASearchLoadsOlderMatches()
    {
        QFETCH(QString, query);
        QFETCH(bool, all);
        Fixture f;
        QStringList expected; // newest first
        {
            clipitto::db::Transaction tx(f.t.db);
            for (int i = 0; i < 230; ++i) {
                const QString text = QStringLiteral("copy %1").arg(i);
                f.t.repo->setGroup(f.add(text), QStringLiteral("g"));
                f.add(QStringLiteral("other %1").arg(i));
                expected.prepend(text);
            }
            f.t.db.exec("UPDATE clips SET last_used = '2026-01-01T00:00:00.000Z' WHERE id % 7 = 0"); // many of the same age
            tx.commit();
        }
        Config config;
        config.hideOnFocusLoss = false;
        config.searchAll = all;
        config.scrollCount = 2000;
        config.searchResults = 60;
        f.popup->applyConfig(config);
        f.popup->showPopup();
        f.popup->searchBar()->setText(query);
        f.popup->refresh();
        const auto* model = f.popup->model();
        QCOMPARE(model->rowCount(), 60);
        QVERIFY(!model->isRecent(model->index(59, 0)));
        QScrollBar* bar = f.popup->view()->verticalScrollBar();
        const auto toTheEnd = [&](int rows) {
            QTest::qWait(10); // laid out
            bar->setValue(bar->maximum());
            const bool loaded = QTest::qWaitFor([&] { return model->rowCount() >= rows; }, 3000);
            QTest::qWait(10);
            return loaded && model->rowCount() == rows; // one step, not two
        };
        QVERIFY(toTheEnd(110));
        QVERIFY(!f.popup->controller()->isPending()); // Enter or Delete now must not start the search again
        QVERIFY(!model->isRecent(model->index(109, 0))); // Delete there deletes, as in any search result
        f.popup->refresh(); // a star, a new copy: what was loaded stays
        QCOMPARE(model->rowCount(), 110);
        QVERIFY(toTheEnd(160));
        QVERIFY(toTheEnd(210));
        QVERIFY(toTheEnd(230));
        bar->setValue(bar->maximum());
        QTest::qWait(30);
        QCOMPARE(model->rowCount(), 230);
        QStringList shown;
        for (int row = 0; row < model->rowCount(); ++row) {
            shown << model->entryAt(model->index(row, 0))->content;
            if (row > 0) {
                QVERIFY(model->entryAt(model->index(row - 1, 0))->lastUsed >= model->entryAt(model->index(row, 0))->lastUsed);
            }
        }
        shown.sort();
        expected.sort();
        QCOMPARE(shown, expected);

        f.popup->searchBar()->setText(query + QLatin1Char(' ')); // another search starts at the top again
        f.popup->refresh();
        QCOMPARE(model->rowCount(), 60);
    }

    // The last match listed may be copied again (it moves to the top) or deleted by a sync before the user scrolls on: the
    // search goes on from the place it had, with none twice and none left out.
    void aSearchGoesOnFromItsPlace_data()
    {
        QTest::addColumn<bool>("deleted");
        QTest::newRow("copied again") << false;
        QTest::newRow("deleted") << true;
    }
    void aSearchGoesOnFromItsPlace()
    {
        QFETCH(bool, deleted);
        Fixture f;
        for (int i = 0; i < 170; ++i) {
            f.add(QStringLiteral("copy %1").arg(i));
        }
        f.popup->showPopup();
        f.popup->searchBar()->setText(QStringLiteral("copy"));
        f.popup->refresh();
        auto* model = f.popup->model();
        QCOMPARE(model->rowCount(), 100);
        const auto last = *model->entryAt(model->index(99, 0));
        if (deleted) {
            f.t.repo->remove(last.id);
        } else {
            f.add(last.content);
        }
        model->loadMore();
        model->loadMore();
        QCOMPARE(model->rowCount(), 170);
        QSet<qint64> ids;
        for (int row = 0; row < model->rowCount(); ++row) {
            ids.insert(model->entryAt(model->index(row, 0))->id);
        }
        QCOMPARE(ids.size(), 170);
    }

    // Reading more matches of a pattern fails: nothing else may be added below them.
    void aPatternThatCannotGoOnAddsNothing()
    {
        Fixture f;
        for (int i = 0; i < 170; ++i) {
            f.add(QStringLiteral("copy %1").arg(i));
            f.add(QStringLiteral("other %1").arg(i));
        }
        f.popup->showPopup();
        f.popup->searchBar()->setText(QStringLiteral("re:cop."));
        f.popup->refresh();
        auto* model = f.popup->model();
        QCOMPARE(model->rowCount(), 100);
        f.t.db.exec("ALTER TABLE clips RENAME TO away");
        model->loadMore();
        QTRY_VERIFY(!f.popup->controller()->isRegexRunning());
        f.t.db.exec("ALTER TABLE away RENAME TO clips");
        model->loadMore();
        QTest::qWait(30);
        QCOMPARE(model->rowCount(), 100);
    }

    void closeMatchesNeedEveryWordAndSkipFilters()
    {
        TestDb t;
        const qint64 parcel = t.repo->ingest(QStringLiteral("please receive the parcel on Tuesday")).id;
        t.repo->ingest(QStringLiteral("please receive the letter"));
        const qint64 noted = t.repo->ingest(QStringLiteral("no such word here")).id;
        t.repo->setNote(noted, QStringLiteral("invoice december"));
        const auto ids = [&](const QString& query) {
            QList<qint64> out;
            for (const Entry& e : t.repo->searchNear(query)) {
                out << e.id;
            }
            return out;
        };
        QCOMPARE(ids(QStringLiteral("recieve")).size(), 2);
        QCOMPARE(ids(QStringLiteral("recieve parcle")), QList<qint64>{parcel});
        QCOMPARE(ids(QStringLiteral("recieve on")), QList<qint64>{parcel}); // a short word must be there as typed
        QVERIFY(ids(QStringLiteral("recieve of")).isEmpty());
        QCOMPARE(ids(QStringLiteral("invioce")), QList<qint64>{noted}); // notes are searched too
        QVERIFY(ids(QStringLiteral("is:text recieve")).isEmpty()); // filters are exact
        QVERIFY(ids(QStringLiteral("recv")).isEmpty()); // too short to forgive
        QVERIFY(ids(QStringLiteral("\"")).isEmpty());
        QVERIFY(ids(QStringLiteral("rec\"ieve")).size() <= 2); // a quote in the word does not break the query

        // close_matches_newest_only: copies older than the newest 5,000 are not looked at.
        {
            clipitto::db::Transaction tx(t.db);
            for (int i = 0; i < clipitto::db::Repository::kNearNewest; ++i) {
                t.repo->ingest(QStringLiteral("filler %1").arg(i));
            }
            tx.commit();
        }
        const qint64 fresh = t.repo->ingest(QStringLiteral("we did receive it today")).id;
        QCOMPARE(t.repo->searchNear(QStringLiteral("recieve")).size(), size_t(3));
        const auto newest = t.repo->searchNear(QStringLiteral("recieve"), 100, true);
        QCOMPARE(newest.size(), size_t(1));
        QCOMPARE(newest.front().id, fresh);
    }

    // --- Type it out ---

    void typeItOutIsOfferedOnlyWhereKeysCanBeSent()
    {
        Fixture f;
        const qint64 id = f.add(QStringLiteral("type me"));
        const qint64 tooLong = f.add(QString(pasteas::kMaxTypedChars + 1, QLatin1Char('x')));
        std::unique_ptr<QMenu> menu;
        QVERIFY(!f.pasteAs(id, QStringLiteral("Type it out"), menu));
        f.popup->setCanTypeOut(true);
        QVERIFY(!f.pasteAs(tooLong, QStringLiteral("Type it out"), menu));
        QAction* type = f.pasteAs(id, QStringLiteral("Type it out"), menu);
        QVERIFY(type);
        QSignalSpy asked(f.popup.get(), &PopupWindow::typeOutRequested);
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        type->trigger();
        QCOMPARE(asked.takeFirst().at(0).toString(), QStringLiteral("type me"));
        QCOMPARE(pasted.count(), 0); // typed, not pasted: the clipboard is not touched
    }

    void theDaemonTypesInPiecesAndStopsWhenTheWindowIsGone()
    {
        QString typed;
        int calls = 0;
        int failAt = -1;
        DaemonOptions o = options();
        o.syntheticType = [&](const QString& piece) {
            if (calls++ == failAt) {
                return false;
            }
            typed += piece;
            return true;
        };
        Daemon d(o, std::make_unique<FakeControl>());
        QVERIFY(d.start() == Daemon::StartResult::Ok);
        QGuiApplication::clipboard()->setText(QStringLiteral("on the clipboard"));
        const QString text = QStringLiteral("0123456789").repeated(5) + QStringLiteral("\nend");
        emit d.popup()->typeOutRequested(text);
        QTRY_COMPARE(typed, text);
        QVERIFY(calls > 1); // in pieces
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("on the clipboard"));

        // The window went away after the first piece: the rest is not typed.
        typed.clear();
        calls = 0;
        failAt = 1;
        emit d.popup()->typeOutRequested(text);
        QTest::qWait(400);
        QCOMPARE(typed, text.left(16));
        QCOMPARE(calls, 2);

        // A panic while typing: nothing more goes out.
        typed.clear();
        calls = 0;
        failAt = -1;
        emit d.popup()->typeOutRequested(QStringLiteral("x").repeated(2000));
        QTRY_VERIFY(!typed.isEmpty());
        d.panic();
        const qsizetype atPanic = typed.size();
        QTest::qWait(200);
        QCOMPARE(typed.size(), atPanic);
        QVERIFY(atPanic < 2000);
    }

    void anEditedCopyIsKeptThroughTheSameChecksAsAnyCopy()
    {
        writeConfig("max_item_bytes = 64\n");
        Daemon d(options(), std::make_unique<FakeControl>());
        QVERIFY(d.start() == Daemon::StartResult::Ok);
        emit d.popup()->keepEditedRequested(QStringLiteral("kept after an edit"));
        QTRY_COMPARE(d.repository()->recent(5, false).size(), size_t(1));
        QCOMPARE(d.repository()->recent(5, false).front().content, QStringLiteral("kept after an edit"));
        emit d.popup()->keepEditedRequested(QString(500, QLatin1Char('x'))); // over the size limit: not kept
        QTest::qWait(100);
        QCOMPARE(d.repository()->recent(5, false).size(), size_t(1));
    }

    // --- The latest copy back on an empty clipboard ---

    void theLatestCopyGoesBackOnAnEmptyClipboardOnlyWhenAsked()
    {
        {
            Daemon d(options(), std::make_unique<FakeControl>());
            QVERIFY(d.start() == Daemon::StartResult::Ok);
            emit d.control()->ingestRequested(QStringLiteral("older"), {QStringLiteral("text/plain")});
            emit d.control()->ingestRequested(QStringLiteral("the latest copy"), {QStringLiteral("text/plain")});
            QTRY_COMPARE(d.repository()->recent(5, false).size(), size_t(2));
        }
        QGuiApplication::clipboard()->clear();
        {
            Daemon off(options(), std::make_unique<FakeControl>()); // the setting is off by default
            QVERIFY(off.start() == Daemon::StartResult::Ok);
            QTest::qWait(150);
            QVERIFY(QGuiApplication::clipboard()->text().isEmpty());
        }
        writeConfig("restore_clipboard = true\n");
        {
            DaemonOptions o = options();
            o.clipboardEmpty = [] { return false; }; // something is on it: left alone
            Daemon full(o, std::make_unique<FakeControl>());
            QVERIFY(full.start() == Daemon::StartResult::Ok);
            QTest::qWait(150);
            QVERIFY(QGuiApplication::clipboard()->text().isEmpty());
        }
        {
            DaemonOptions o = options();
            o.clipboardEmpty = [] { return true; };
            Daemon on(o, std::make_unique<FakeControl>());
            QVERIFY(on.start() == Daemon::StartResult::Ok);
            QTRY_COMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("the latest copy"));
            QTest::qWait(150);
            const auto recent = on.repository()->recent(5, false);
            QCOMPARE(recent.size(), size_t(2)); // our own write is not taken for a new copy
            QCOMPARE(recent.front().content, QStringLiteral("the latest copy"));
        }
    }

    void aPasteOnceCopyIsNotPutBack()
    {
        {
            Daemon d(options(), std::make_unique<FakeControl>());
            QVERIFY(d.start() == Daemon::StartResult::Ok);
            emit d.control()->ingestRequested(QStringLiteral("older"), {QStringLiteral("text/plain")});
            emit d.control()->ingestRequested(QStringLiteral("only once"), {QStringLiteral("text/plain")});
            QTRY_COMPARE(d.repository()->recent(5, false).size(), size_t(2));
            d.repository()->setPasteOnce(d.repository()->recent(1, false).front().id, true);
        }
        QGuiApplication::clipboard()->clear();
        writeConfig("restore_clipboard = true\n");
        DaemonOptions o = options();
        o.clipboardEmpty = [] { return true; };
        Daemon d(o, std::make_unique<FakeControl>());
        QVERIFY(d.start() == Daemon::StartResult::Ok);
        QTest::qWait(200);
        QVERIFY(QGuiApplication::clipboard()->text().isEmpty()); // not that one, and not an older one in its place
    }

    // Ctrl or Alt still down when the wait runs out: the text would come out as shortcuts, so nothing is typed.
    void nothingIsTypedWhileModifierKeysStayDown()
    {
        int calls = 0;
        DaemonOptions o = options();
        o.modifiersHeld = [] { return true; };
        o.syntheticType = [&calls](const QString&) {
            ++calls;
            return true;
        };
        Daemon d(o, std::make_unique<FakeControl>());
        QVERIFY(d.start() == Daemon::StartResult::Ok);
        emit d.popup()->typeOutRequested(QStringLiteral("line one\nline two"));
        QTest::qWait(2200);
        QCOMPARE(calls, 0);
    }
};

QTEST_MAIN(TestCopyActions)
#include "tst_copyactions.moc"
