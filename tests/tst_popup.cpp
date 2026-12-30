#include "Config.h"
#include "FakeKeyStore.h"
#include "HistoryModel.h"
#include "PasswordKeeper.h"
#include "db/Repository.h"
#include "HistoryView.h"
#include "PopupWindow.h"
#include "Prompts.h"
#include "SearchBar.h"
#include "SearchController.h"
#include "SearchHelp.h"
#include "TestDb.h"

#include <QAction>
#include <QClipboard>
#include <QApplication>
#include <QBuffer>
#include <QHelpEvent>
#include <QImage>
#include <QPixmap>
#include <QComboBox>
#include <QDialog>
#include <QEnterEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QMenu>
#include <QToolButton>
#include <QScreen>
#include <QSignalSpy>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSpinBox>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <functional>
#include <QToolButton>

using clipitto::Config;
using clipitto::Entry;
using clipitto::ui::HistoryModel;
using clipitto::ui::PopupWindow;

namespace {
QStringList g_popupLog; // every message the Qt logging system saw while a test collected them
void collectPopupLog(QtMsgType, const QMessageLogContext&, const QString& message)
{
    g_popupLog << message;
}
} // namespace

// Keyboard/mouse behavior of the popup on the offscreen platform.
class TestPopup : public QObject {
    Q_OBJECT

private:
    struct Fixture {
        TestDb t;
        std::unique_ptr<PopupWindow> popup;
        qint64 pinnedId = 0;

        explicit Fixture(Config cfg = {})
        {
            pinnedId = t.repo->ingest(QStringLiteral("ssh -J bastion app")).id;
            t.repo->ingest(QStringLiteral("alpha"));
            t.repo->ingest(QStringLiteral("beta"));
            t.repo->ingest(QStringLiteral("gamma ray"));
            t.repo->setPinned(pinnedId, true);
            cfg.hideOnFocusLoss = false; // covered by focusLossHidesWhenEnabled
            popup = std::make_unique<PopupWindow>(*t.repo, cfg);
        }

        bool show()
        {
            popup->showPopup();
            return QTest::qWaitForWindowActive(popup.get());
        }

        // Keyboard focus into the list, the cursor staying where it is (the latest copy).
        void enterList() { popup->view()->setFocus(); }

        HistoryModel* model() const { return popup->model(); }
        QModelIndex current() const { return popup->view()->currentIndex(); }
        int currentRow() const { return current().row(); }
        QString currentContent() const
        {
            const Entry* e = model()->entryAt(current());
            return e ? e->content : QString();
        }
    };

    // Fixture plus groups: beta in Work, alpha in Work/Servers.
    struct GroupFixture : Fixture {
        qint64 alphaId = 0;
        qint64 betaId = 0;
        GroupFixture()
        {
            alphaId = t.repo->search(QStringLiteral("alpha")).front().id;
            betaId = t.repo->search(QStringLiteral("beta")).front().id;
            t.repo->setGroup(alphaId, QStringLiteral("Work/Servers"));
            t.repo->setGroup(betaId, QStringLiteral("Work"));
        }
    };

    struct PasswordFixture : Fixture {
        std::shared_ptr<FakeKeyStore> keys = std::make_shared<FakeKeyStore>();
        clipitto::PasswordKeeper keeper{*t.repo, keys};
        qint64 secretId = 0;
        QStringList messages;
        QStringList prompts;
        std::optional<QString> answer = QStringLiteral("master");

        explicit PasswordFixture(Config cfg = {}) : Fixture(cfg)
        {
            keeper.setKdfCost({64, 1});
            bool set = false;
            keeper.setMasterPassword("master", [&set](bool ok) { set = ok; });
            if (!QTest::qWaitFor([&set] { return set; })) {
                qFatal("the master password was not set");
            }
            const auto& v = keeper.vault();
            secretId = t.repo->ingestSecret(v.seal("hunter2"), v.match("hunter2"), QStringLiteral("KeePassXC"),
                                            QString()).id;
            popup->setPasswords(&keeper);
            popup->setNotify([this](QWidget*, const QString& message) { messages << message; });
            popup->setPasswordPrompt([this](QWidget*, const QString& label) {
                prompts << label;
                return answer;
            });
            popup->refresh();
        }

        QModelIndex secretRow() const { return model()->findEntry(secretId); }
    };

private slots:
    // The name box opens by itself after a copy, maybe where the user can't reach it (a full-screen app on macOS):
    // it must not be modal, or the tray / menu-bar menu (Quit included) is blocked while it waits.
    void defaultNameBoxIsNotModalAndTakesAnAnswer()
    {
        const clipitto::ui::NamePrompt prompt = clipitto::ui::defaultNamePrompt();
        QWidget other; // stands for the tray menu and the popup: it must stay usable
        other.show();
        bool modal = true;
        bool otherBlocked = true;
        QString hint;
        QTimer::singleShot(50, &other, [&] {
            for (QWidget* w : QApplication::topLevelWidgets()) {
                auto* box = qobject_cast<QDialog*>(w);
                if (!box || !box->isVisible()) {
                    continue;
                }
                modal = box->isModal() || QApplication::activeModalWidget() != nullptr;
                otherBlocked = QGuiApplication::modalWindow() != nullptr;
                for (const QLabel* label : box->findChildren<QLabel*>()) {
                    hint += label->text();
                }
                auto* edit = box->findChild<QLineEdit*>();
                QVERIFY(edit);
                edit->setText(QStringLiteral("bank"));
                QTest::keyClick(edit, Qt::Key_Return);
            }
        });
        const std::optional<QString> name = prompt(nullptr, QStringLiteral("Firefox"));
        QVERIFY(!modal);
        QVERIFY(!otherBlocked);
        QVERIFY(hint.contains(QLatin1String("closes by itself")));
        QCOMPARE(name, std::optional<QString>(QStringLiteral("bank")));
        QVERIFY(!clipitto::ui::lastNamePromptTimedOut());
    }

    void defaultNameBoxEscapeCancels()
    {
        const clipitto::ui::NamePrompt prompt = clipitto::ui::defaultNamePrompt();
        QTimer::singleShot(50, qApp, [] {
            for (QWidget* w : QApplication::topLevelWidgets()) {
                if (auto* box = qobject_cast<QDialog*>(w); box && box->isVisible()) {
                    QTest::keyClick(box->findChild<QLineEdit*>(), Qt::Key_Escape);
                }
            }
        });
        QVERIFY(!prompt(nullptr, QString()).has_value());
    }

    void showFocusesSearchAndSelectsFirstEntry()
    {
        Fixture f;
        QVERIFY(f.show());
        QCOMPARE(QApplication::focusWidget(), f.popup->searchBar());
        // Rows: #Pinned, ssh, #Recent, gamma ray, beta, alpha
        QCOMPARE(f.model()->rowCount(), 6);
        QCOMPARE(f.currentRow(), 1);
    }

    void showingStartsAtTheTopEvenWhenTheFirstRecentCopyIsFurtherDown()
    {
        // Pinned copies push the first Recent copy below row 2; the list still opens from its top,
        // so Pinned and the Groups row are not scrolled out of sight.
        TestDb t;
        for (int i = 0; i < 30; ++i) {
            t.repo->ingest(QStringLiteral("copy %1").arg(i));
        }
        for (const Entry& e : t.repo->recentUnpinned(4)) {
            t.repo->setPinned(e.id, true);
        }
        Config cfg;
        cfg.hideOnFocusLoss = false;
        cfg.startFocus = clipitto::StartFocus::Unsaved;
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowActive(&popup));
        auto* view = popup.view();
        QVERIFY(view->currentIndex().row() > 2);
        QVERIFY(view->verticalScrollBar()->maximum() > 0);
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());
        view->keepTopVisible();
        QCOMPARE(view->verticalScrollBar()->value(), 0);
    }

    void arrowsFromSearchStepFromTheLatestCopy()
    {
        // Opened: the cursor is on the latest copy. Down goes to the next copy...
        Fixture f;
        QVERIFY(f.show());
        QCOMPARE(f.currentContent(), QStringLiteral("ssh -J bastion app"));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Down);
        QCOMPARE(QApplication::focusWidget(), f.popup->view());
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray")); // over the Recent header

        // ...and Up goes to what is above it: the Groups row, when there are groups.
        GroupFixture g;
        QVERIFY(g.show());
        QCOMPARE(g.currentContent(), QStringLiteral("ssh -J bastion app"));
        QTest::keyClick(g.popup->searchBar(), Qt::Key_Up);
        QCOMPARE(QApplication::focusWidget(), g.popup->view());
        QCOMPARE(g.current(), g.model()->groupsRoot());

        // With nothing above, Up stays in the search box.
        Fixture h;
        QVERIFY(h.show());
        QTest::keyClick(h.popup->searchBar(), Qt::Key_Up);
        QCOMPARE(QApplication::focusWidget(), h.popup->searchBar());
        QCOMPARE(h.currentContent(), QStringLiteral("ssh -J bastion app"));
    }

    void ctrlEInSearchRequestsNote()
    {
        // On its own: inside a popup the signal opens the (modal) note dialog.
        clipitto::ui::SearchBar bar;
        QSignalSpy spy(&bar, &clipitto::ui::SearchBar::editNoteRequested);
        QTest::keyClick(&bar, Qt::Key_E, Qt::ControlModifier);
        QCOMPARE(spy.count(), 1);
    }

    void groupStarAndPinShortcutsWorkFromTheSearchBox()
    {
        clipitto::ui::SearchBar bar;
        QSignalSpy group(&bar, &clipitto::ui::SearchBar::editGroupRequested);
        QSignalSpy star(&bar, &clipitto::ui::SearchBar::toggleFavoriteRequested);
        QSignalSpy pin(&bar, &clipitto::ui::SearchBar::togglePinRequested);
        QTest::keyClick(&bar, Qt::Key_G, Qt::ControlModifier);
        QTest::keyClick(&bar, Qt::Key_S, Qt::ControlModifier);
        QTest::keyClick(&bar, Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(group.count(), 1);
        QCOMPARE(star.count(), 1);
        QCOMPARE(pin.count(), 1);
        QTest::keyClick(&bar, Qt::Key_G); // a plain g is text
        QCOMPARE(group.count(), 1);
        QCOMPARE(bar.text(), QStringLiteral("g"));
    }

    void ctrlGFromTheSearchBoxOpensTheGroupPrompt()
    {
        Fixture f;
        QVERIFY(f.show());
        f.popup->searchBar()->setFocus();
        int asked = 0;
        f.popup->setGroupPrompt([&](QWidget*, const QString&, const QStringList&) -> std::optional<QString> {
            ++asked;
            return std::nullopt;
        });
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Down); // onto a copy
        QTest::keyClick(f.popup->searchBar(), Qt::Key_G, Qt::ControlModifier);
        QCOMPARE(asked, 1);
    }

    void arrowsTraverseAndSkipHeaders()
    {
        Fixture f;
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_Down); // over "#Recent"
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray"));
        QTest::keyClick(f.popup->view(), Qt::Key_End);
        QCOMPARE(f.currentContent(), QStringLiteral("alpha"));
        QTest::keyClick(f.popup->view(), Qt::Key_Up);
        QCOMPARE(f.currentContent(), QStringLiteral("beta"));
        QTest::keyClick(f.popup->view(), Qt::Key_Home);
        QCOMPARE(f.currentContent(), QStringLiteral("ssh -J bastion app"));
    }

    void upFromFirstEntryReturnsToSearch()
    {
        Fixture f;
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_Up);
        QCOMPARE(QApplication::focusWidget(), f.popup->searchBar());
    }

    void typingInListGoesToSearch()
    {
        Fixture f;
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClicks(f.popup->view(), QStringLiteral("bet"));
        QCOMPARE(QApplication::focusWidget(), f.popup->searchBar());
        QCOMPARE(f.popup->searchBar()->text(), QStringLiteral("bet"));
        QTest::keyClick(f.popup->view(), Qt::Key_Backspace);
        QCOMPARE(f.popup->searchBar()->text(), QStringLiteral("be"));
    }

    void searchFiltersTheList()
    {
        Fixture f;
        QVERIFY(f.show());
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("gamma"));
        QTRY_COMPARE(f.model()->rowCount(), 1);
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray"));
    }

    void escapeHides()
    {
        Fixture f;
        QSignalSpy visibility(f.popup.get(), &PopupWindow::visibilityChanged);
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Escape);
        QVERIFY(!f.popup->isVisible());
        QCOMPARE(visibility.size(), 2);
        QCOMPARE(visibility.last().at(0).toBool(), false);

        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_Escape);
        QVERIFY(!f.popup->isVisible());
    }

    void enterActivatesSelectedEntryAndHides()
    {
        Fixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_Down);
        QTest::keyClick(f.popup->view(), Qt::Key_Down);
        QTest::keyClick(f.popup->view(), Qt::Key_Return);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.at(0).at(0).value<Entry>().content, QStringLiteral("beta"));
        QVERIFY(!f.popup->isVisible());
    }

    void quickPasteByNumber()
    {
        Fixture f;
        QSignalSpy quick(f.popup.get(), &PopupWindow::quickActivated);
        QSignalSpy plain(f.popup.get(), &PopupWindow::entryActivated);
        const auto pasted = [&quick] { return quick.isEmpty() ? QString() : quick.takeLast().at(0).value<Entry>().content; };
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_2, Qt::ControlModifier); // gamma ray, beta, alpha
        QCOMPARE(pasted(), QStringLiteral("beta"));
        QVERIFY(!f.popup->isVisible());
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_3, Qt::ControlModifier); // from the list too
        QCOMPARE(pasted(), QStringLiteral("alpha"));
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_4, Qt::ControlModifier); // no fourth one
        QVERIFY(quick.isEmpty());
        QVERIFY(f.popup->isVisible());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::AltModifier); // not the chosen keys
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(quick.isEmpty());
        // A search numbers its results, also right after typing.
        f.popup->searchBar()->clear();
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("alp"));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(pasted(), QStringLiteral("alpha"));
        // The help list has nothing to paste.
        QVERIFY(f.show());
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("/?"));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        QVERIFY(quick.isEmpty());
        QCOMPARE(plain.size(), 0);
    }

    void quickPasteFollowsItsSettings()
    {
        Config cfg;
        cfg.quickPasteKey = clipitto::QuickPasteKey::Alt;
        cfg.quickPasteCount = 1;
        cfg.quickPasteFrom = clipitto::QuickPasteFrom::Pinned;
        Fixture f(cfg);
        QSignalSpy quick(f.popup.get(), &PopupWindow::quickActivated);
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        QVERIFY(quick.isEmpty());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::AltModifier);
        QCOMPARE(quick.size(), 1);
        QCOMPARE(quick.takeFirst().at(0).value<Entry>().content, QStringLiteral("ssh -J bastion app"));

        // Starred: the group it is in is open, so that its number can be seen.
        const qint64 alpha = f.t.repo->search(QStringLiteral("alpha")).front().id;
        f.t.repo->setGroup(alpha, QStringLiteral("Work/Servers"));
        f.t.repo->setFavorite(alpha, true);
        cfg.hideOnFocusLoss = false;
        cfg.quickPasteFrom = clipitto::QuickPasteFrom::Starred;
        f.popup->applyConfig(cfg);
        QVERIFY(f.show());
        QCOMPARE(f.model()->entryAt(f.model()->quickEntry(1))->id, alpha);
        QVERIFY(f.popup->view()->isExpanded(f.model()->findGroup(QStringLiteral("Work/Servers"))));
        QVERIFY(f.popup->view()->isExpanded(f.model()->groupsRoot()));

        // Off: no numbers, and the keys do nothing.
        cfg.quickPaste = false;
        f.popup->applyConfig(cfg);
        QVERIFY(!f.model()->quickEntry(1).isValid());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::AltModifier);
        QVERIFY(quick.isEmpty());
    }

    void quickPasteOfAPasswordAsksToUnlock()
    {
        PasswordFixture f;
        QSignalSpy quick(f.popup.get(), &PopupWindow::quickActivated);
        QVERIFY(f.show());
        QCOMPARE(f.model()->entryAt(f.model()->quickEntry(1))->id, f.secretId);
        f.answer = std::nullopt; // cancelled
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(f.prompts.size(), 1);
        QVERIFY(quick.isEmpty());
        f.answer = QStringLiteral("master");
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        QTRY_COMPARE(quick.size(), 1);
    }

    void aSnippetIsFilledInWhenPasted()
    {
        using Clip = PopupWindow::ClipboardText;
        Fixture f;
        QStringList messages;
        f.popup->setNotify([&messages](QWidget*, const QString& message) { messages << message; });
        QStringList asked;
        std::optional<QStringList> answer = QStringList{QStringLiteral("Dana")};
        f.popup->setSnippetPrompt([&](QWidget*, const QStringList& names) {
            asked = names;
            return answer;
        });
        Clip clip{Clip::State::Ok, QStringLiteral("{ask:Other}")};
        int reads = 0;
        f.popup->setClipboardText([&] {
            ++reads;
            return clip;
        });
        const QString text = QStringLiteral("Hi {ask:Name}: {clipboard}");
        const qint64 id = f.t.repo->ingest(text).id;
        QSignalSpy plain(f.popup.get(), &PopupWindow::entryActivated);
        QSignalSpy quick(f.popup.get(), &PopupWindow::quickActivated);

        // Not marked: pasted as it is written, and the clipboard is not read.
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(quick.takeFirst().at(0).value<Entry>().content, text);
        QCOMPARE(reads, 0);

        f.popup->toggleSnippet(id);
        QVERIFY(f.t.repo->get(id)->snippet);
        QCOMPARE(f.t.repo->get(id)->group, PopupWindow::snippetsGroup()); // kept: it was in no group
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        QCOMPARE(quick.size(), 1);
        QCOMPARE(quick.takeFirst().at(0).value<Entry>().content, QStringLiteral("Hi Dana: {ask:Other}"));
        QCOMPARE(asked, QStringList{QStringLiteral("Name")});
        QCOMPARE(f.t.repo->get(id)->content, text); // the stored one is untouched
        QVERIFY(f.show());
        QTest::keyClick(f.popup->view(), Qt::Key_Return); // the selection starts on the pinned copy
        plain.clear();
        QVERIFY(f.show());
        f.popup->view()->selectIndex(f.model()->quickEntry(1));
        QTest::keyClick(f.popup->view(), Qt::Key_Return);
        QCOMPARE(plain.takeFirst().at(0).value<Entry>().content, QStringLiteral("Hi Dana: {ask:Other}"));

        // Cancelled, a password on the clipboard, nothing on it: nothing is pasted and the popup stays.
        QVERIFY(f.show());
        answer.reset();
        QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        answer = QStringList{QStringLiteral("Dana")};
        QVERIFY(messages.isEmpty());
        for (const Clip::State state : {Clip::State::Marked, Clip::State::Empty, Clip::State::Busy}) {
            clip = Clip{state};
            QTest::keyClick(f.popup->searchBar(), Qt::Key_1, Qt::ControlModifier);
        }
        QCOMPARE(messages.size(), 3);
        QVERIFY(messages.front().contains(QStringLiteral("password")));
        QVERIFY(quick.isEmpty());
        QVERIFY(f.popup->isVisible());

        f.popup->toggleSnippet(id);
        QVERIFY(!f.t.repo->get(id)->snippet);
        QCOMPARE(f.t.repo->get(id)->group, PopupWindow::snippetsGroup());
    }

    void theSnippetBoxAsksForEachValue()
    {
        const auto prompt = clipitto::ui::defaultSnippetPrompt();
        bool plainText = false;
        QTimer::singleShot(0, this, [&plainText] {
            QWidget* box = QApplication::activeModalWidget();
            plainText = true;
            for (const QLabel* label : box->findChildren<QLabel*>()) {
                plainText = plainText && label->textFormat() == Qt::PlainText;
            }
            box->findChild<QLineEdit*>(QStringLiteral("snippetField0"))->setText(QStringLiteral("one"));
            box->findChild<QLineEdit*>(QStringLiteral("snippetField1"))->setText(QStringLiteral("two"));
            qobject_cast<QDialog*>(box)->accept();
        });
        const auto answers = prompt(nullptr, {QStringLiteral("<img src=x>"), QString()});
        QVERIFY(answers);
        QCOMPARE(*answers, (QStringList{QStringLiteral("one"), QStringLiteral("two")}));
        QVERIFY(plainText);
        QTimer::singleShot(0, this, [] { qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject(); });
        QVERIFY(!prompt(nullptr, {QString()}));
    }

    void theMenuMarksASnippetButNeverAPictureOrPassword()
    {
        PasswordFixture f;
        const auto item = [](QMenu* menu) -> QAction* {
            for (QAction* a : menu->actions()) {
                if (a->text().startsWith(QLatin1String("Snippet"))) {
                    return a;
                }
            }
            return nullptr;
        };
        const Entry alpha = f.t.repo->search(QStringLiteral("alpha")).front();
        std::unique_ptr<QMenu> menu(f.popup->createContextMenu(alpha, nullptr));
        QVERIFY(item(menu.get()));
        QVERIFY(!item(menu.get())->isChecked());
        item(menu.get())->trigger();
        QVERIFY(f.t.repo->get(alpha.id)->snippet);
        menu.reset(f.popup->createContextMenu(*f.t.repo->get(alpha.id), nullptr));
        QVERIFY(item(menu.get())->isChecked());
        menu.reset(f.popup->createContextMenu(*f.t.repo->get(f.secretId), nullptr));
        QVERIFY(!item(menu.get()));
        f.popup->toggleSnippet(f.secretId);
        QVERIFY(!f.t.repo->get(f.secretId)->snippet);
    }

    // The list is read again while the right-click menu is open: Delete still means the copy that was clicked.
    void deleteInTheMenuNeverTakesAnotherCopy()
    {
        Fixture f;
        QVERIFY(f.show());
        const auto deleteItem = [](QMenu* menu) { return menu->actions().last(); };
        const auto copy = [&f](const char* text) { return *f.t.repo->get(f.t.repo->ingest(QString::fromLatin1(text)).id); };

        // Gone meanwhile: nothing else is deleted.
        const Entry gone = copy("gone meanwhile");
        f.popup->refresh();
        std::unique_ptr<QMenu> menu(f.popup->createContextMenu(gone, nullptr));
        f.t.repo->remove(gone.id);
        f.popup->refresh();
        const qint64 before = f.t.repo->count();
        deleteItem(menu.get())->trigger();
        QCOMPARE(f.t.repo->count(), before);

        // Pushed off the list by newer copies: the plain one is deleted, the filed one only leaves Recent.
        const Entry plain = copy("pushed off");
        const Entry filed = copy("filed, in Recent");
        f.t.repo->setGroup(filed.id, QStringLiteral("Work"));
        f.popup->refresh();
        menu.reset(f.popup->createContextMenu(plain, nullptr));
        std::unique_ptr<QMenu> filedMenu(f.popup->createContextMenu(*f.t.repo->get(filed.id), nullptr));
        for (int i = 0; i < 200; ++i) {
            f.t.repo->ingest(QStringLiteral("newer %1").arg(i));
        }
        f.popup->refresh();
        QVERIFY(!f.model()->findEntry(plain.id).isValid());
        const qint64 full = f.t.repo->count();
        deleteItem(menu.get())->trigger();
        QVERIFY(!f.t.repo->get(plain.id));
        QCOMPARE(f.t.repo->count(), full - 1);
        f.model()->fetchMore(f.model()->findGroup(QStringLiteral("Work")));
        deleteItem(filedMenu.get())->trigger();
        QVERIFY(f.t.repo->get(filed.id).has_value()); // still in its group
        QCOMPARE(f.t.repo->count(), full - 1);
    }

    // Shift+Enter on a password opens the menu a right-click gives (a password has no "Paste as" choices).
    void shiftEnterOnAPasswordOpensItsMenu()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        const std::unique_ptr<QMenu> expected(f.popup->createContextMenu(*f.t.repo->get(f.secretId), nullptr));
        QStringList wanted;
        for (const QAction* a : expected->actions()) {
            wanted << a->text();
        }
        QStringList shown;
        QTimer::singleShot(0, f.popup.get(), [&] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for (const QAction* a : menu->actions()) {
                    shown << a->text();
                }
                menu->close();
            }
        });
        f.popup->view()->selectIndex(f.secretRow());
        emit f.popup->view()->pasteAsRequested(f.secretRow()); // Shift+Enter in the list
        QVERIFY(!shown.isEmpty());
        QCOMPARE(shown, wanted);
        QVERIFY(f.t.repo->get(f.secretId).has_value()); // opening it does nothing to the password
    }

    // Shift+Enter on a group, the Groups row and Favorites opens the menu a right-click gives there.
    void shiftEnterOnAGroupRowOpensItsMenu()
    {
        Fixture f;
        QVERIFY(f.show());
        const qint64 filed = f.t.repo->ingest(QStringLiteral("zq filed for the menu")).id;
        f.t.repo->setGroup(filed, QStringLiteral("MenuGroup"));
        const qint64 starred = f.t.repo->ingest(QStringLiteral("zq starred for the menu")).id;
        f.t.repo->setFavorite(starred, true);
        f.popup->refresh();
        const auto texts = [](const QMenu* menu) {
            QStringList out;
            for (const QAction* a : menu->actions()) {
                out << a->text();
            }
            return out;
        };
        const auto opened = [&](const QModelIndex& row) {
            QStringList shown;
            QTimer::singleShot(0, f.popup.get(), [&] {
                if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                    shown = texts(menu);
                    menu->close();
                }
            });
            emit f.popup->view()->pasteAsRequested(row); // Shift+Enter in the list
            QCoreApplication::processEvents();
            return shown;
        };
        const QModelIndex group = f.model()->findGroup(QStringLiteral("MenuGroup"));
        const QModelIndex root = f.model()->groupsRoot();
        const QModelIndex favorites = f.model()->findGroup(HistoryModel::favoritesPath());
        QVERIFY(group.isValid() && root.isValid() && favorites.isValid());
        const std::unique_ptr<QMenu> groupMenu(f.popup->createGroupMenu(QStringLiteral("MenuGroup"), nullptr));
        const std::unique_ptr<QMenu> rootMenu(f.popup->createGroupMenu(QString(), nullptr));
        const std::unique_ptr<QMenu> favoritesMenu(f.popup->createFavoritesMenu(nullptr));
        QVERIFY(!texts(groupMenu.get()).isEmpty());
        QCOMPARE(opened(group), texts(groupMenu.get()));
        QCOMPARE(opened(root), texts(rootMenu.get()));
        QCOMPARE(opened(favorites), texts(favoritesMenu.get()));
        QVERIFY(f.t.repo->get(filed).has_value() && f.t.repo->get(starred).has_value()); // opening changes nothing
    }

    // A filed copy is listed twice: Delete on its row in the group deletes it, on its Recent row it only leaves Recent.
    void deleteInTheMenuActsOnTheClickedRow()
    {
        for (const bool inTheGroup : {true, false}) {
            Fixture f;
            QVERIFY(f.show());
            const qint64 id = f.t.repo->ingest(QStringLiteral("filed, in Recent")).id;
            f.t.repo->setGroup(id, QStringLiteral("Work"));
            f.popup->refresh();
            const QModelIndex row = f.model()->findEntry(id, inTheGroup ? QStringLiteral("Work") : QString());
            QCOMPARE(row.parent().isValid(), inTheGroup);
            bool opened = false;
            QTimer::singleShot(0, f.popup.get(), [&] {
                auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if (!menu) {
                    return;
                }
                opened = true;
                f.popup->refresh(); // the list is read again while the menu is open
                menu->actions().last()->trigger();
                menu->close();
            });
            emit f.popup->view()->contextMenuRequested(row, f.popup->mapToGlobal(QPoint(20, 20))); // a right-click
            QVERIFY(opened);
            QCOMPARE(f.t.repo->get(id).has_value(), !inTheGroup);
        }
    }

    // Auto-grouping or a sync changes the copy while the menu is open: Delete does what it meant when the menu opened.
    void deleteInTheMenuKeepsItsMeaning_data()
    {
        QTest::addColumn<bool>("grouped");
        QTest::addColumn<bool>("starred");
        QTest::addColumn<QString>("change");
        QTest::addColumn<bool>("kept");
        QTest::newRow("plain, then grouped") << false << false << "group" << false;
        QTest::newRow("plain, then starred") << false << false << "star" << false;
        QTest::newRow("plain, then in a group kept out of Recent") << false << false << "hidden group" << false;
        QTest::newRow("grouped, then ungrouped") << true << false << "ungroup" << true;
        QTest::newRow("grouped, then ungrouped and pushed off") << true << false << "pushed off, ungroup" << true;
        QTest::newRow("grouped, then pinned") << true << false << "pin" << true;
        QTest::newRow("starred, then unstarred") << false << true << "unstar" << true;
    }

    void deleteInTheMenuKeepsItsMeaning()
    {
        QFETCH(bool, grouped);
        QFETCH(bool, starred);
        QFETCH(QString, change);
        QFETCH(bool, kept);
        Fixture f;
        QVERIFY(f.show());
        const qint64 id = f.t.repo->ingest(QStringLiteral("changes under the menu")).id;
        f.t.repo->setGroup(id, grouped ? QStringLiteral("Work") : QString());
        f.t.repo->setFavorite(id, starred);
        f.popup->refresh();
        const QModelIndex row = f.model()->findEntry(id);
        QVERIFY(f.model()->isRecent(row));
        const std::unique_ptr<QMenu> menu(f.popup->createContextMenu(*f.model()->entryAt(row), nullptr, row));
        if (change == QLatin1String("pin")) {
            f.t.repo->setPinned(id, true);
        } else if (change.endsWith(QLatin1String("ungroup"))) {
            f.t.repo->setGroup(id, QString());
        } else if (change.endsWith(QLatin1String("group"))) {
            f.t.repo->setGroup(id, QStringLiteral("Work"));
        } else {
            f.t.repo->setFavorite(id, change == QLatin1String("star"));
        }
        if (change.startsWith(QLatin1String("hidden"))) {
            f.t.repo->setGroupHiddenFromRecent(QStringLiteral("Work"), true);
        }
        for (int i = 0; change.startsWith(QLatin1String("pushed off")) && i < 200; ++i) {
            f.t.repo->ingest(QStringLiteral("newer %1").arg(i));
        }
        f.popup->refresh();
        const bool unlisted = change.startsWith(QLatin1String("hidden")) || change.startsWith(QLatin1String("pushed off"));
        QCOMPARE(f.model()->findEntry(id).isValid(), !unlisted); // a closed group's copies are not read
        menu->actions().last()->trigger();
        QCOMPARE(f.t.repo->get(id).has_value(), kept);
    }

    // Search results are not the Recent list: Delete there deletes a filed or starred copy too.
    void deleteInSearchResultsDeletesFiledCopies()
    {
        GroupFixture f;
        f.t.repo->setFavorite(f.betaId, true);
        QVERIFY(f.show());
        for (const auto& [text, id] : {std::pair(QStringLiteral("alpha"), f.alphaId), std::pair(QStringLiteral("re:^bet"), f.betaId)}) {
            f.popup->searchBar()->setText(text);
            f.popup->refresh();
            const QModelIndex row = f.model()->findEntry(id);
            QVERIFY(row.isValid());
            f.popup->view()->selectIndex(row);
            QTest::keyClick(f.popup->view(), Qt::Key_Delete);
            QVERIFY(!f.t.repo->get(id));
            QVERIFY(!f.model()->findEntry(id).isValid());
        }
    }

    void deleteInAPasswordSearchDeletesAFiledPassword()
    {
        PasswordFixture f;
        f.t.repo->setGroup(f.secretId, QStringLiteral("Passwords"));
        QVERIFY(f.show());
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("p[] "));
        QVERIFY(f.popup->searchBar()->isPasswordMode());
        f.popup->refresh();
        const QModelIndex row = f.secretRow();
        QVERIFY(row.isValid());
        const std::unique_ptr<QMenu> menu(f.popup->createContextMenu(*f.model()->entryAt(row), nullptr, row));
        menu->actions().last()->trigger();
        QVERIFY(!f.t.repo->get(f.secretId));
        QVERIFY(!f.secretRow().isValid());
    }

    void enterInSearchUsesFreshResults()
    {
        Fixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("alp"));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Return); // before the debounce fires
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.at(0).at(0).value<Entry>().content, QStringLiteral("alpha"));
    }

    void clickActivates()
    {
        Fixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        const QModelIndex gamma = f.model()->index(3, 0);
        QTest::mouseClick(f.popup->view()->viewport(), Qt::LeftButton, {},
                          f.popup->view()->visualRect(gamma).center());
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.at(0).at(0).value<Entry>().content, QStringLiteral("gamma ray"));
    }

    void doubleClickModeIgnoresSingleClick()
    {
        Config cfg;
        cfg.clickToCopy = clipitto::ClickMode::Double;
        Fixture f(cfg);
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        const QPoint pos = f.popup->view()->visualRect(f.model()->index(3, 0)).center();
        QTest::mouseClick(f.popup->view()->viewport(), Qt::LeftButton, {}, pos);
        QCOMPARE(activated.size(), 0);
        QTest::mouseDClick(f.popup->view()->viewport(), Qt::LeftButton, {}, pos);
        QCOMPARE(activated.size(), 1);
    }

    void draggingTheAppNameMovesThePopupAndItReopensThere()
    {
        Config cfg;
        cfg.popupPosition = clipitto::PopupPosition::Last; // reopen where it was left
        Fixture f(cfg);
        QVERIFY(f.show());
        QWidget* handle = f.popup->dragHandle();
        QCOMPARE(qobject_cast<QLabel*>(handle)->text(), QStringLiteral("ClipItTo"));
        // Small enough for any test screen (the Windows runner's offscreen screen is narrower
        // than the popup), then dragged to the middle: a place it fits, so it reopens there.
        f.popup->resize(200, 150);
        const QRect area = f.popup->screen()->availableGeometry();
        if (f.popup->width() >= area.width() || f.popup->height() >= area.height()) {
            QSKIP(qPrintable(QStringLiteral("the popup (%1x%2 at least) doesn't fit this test screen (%3x%4)")
                                 .arg(f.popup->width()).arg(f.popup->height()).arg(area.width()).arg(area.height())));
        }
        const QPoint before = f.popup->pos();
        const QPoint delta = area.center() - f.popup->frameGeometry().center();
        QVERIFY(!delta.isNull());
        const QPoint grab = handle->rect().center();
        QTest::mousePress(handle, Qt::LeftButton, {}, grab);
        QTest::mouseMove(handle, grab + delta);
        QTest::mouseRelease(handle, Qt::LeftButton, {}, grab + delta);
        QCOMPARE(f.popup->pos(), before + delta);
        QVERIFY(f.popup->isVisible()); // dragging doesn't close it

        QTest::keyClick(f.popup->searchBar(), Qt::Key_Escape);
        QVERIFY(f.show());
        QCOMPARE(f.popup->pos(), before + delta); // same place, not the pointer's
    }

    void popupPositionModes_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<QString>("expected"); // which corner of the work area it hugs
        QTest::newRow("top-left") << int(clipitto::PopupPosition::TopLeft) << QStringLiteral("tl");
        QTest::newRow("top-right") << int(clipitto::PopupPosition::TopRight) << QStringLiteral("tr");
        QTest::newRow("bottom-left") << int(clipitto::PopupPosition::BottomLeft) << QStringLiteral("bl");
        QTest::newRow("bottom-right") << int(clipitto::PopupPosition::BottomRight) << QStringLiteral("br");
        QTest::newRow("center") << int(clipitto::PopupPosition::Center) << QStringLiteral("center");
    }

    void popupPositionModes()
    {
        QFETCH(int, mode);
        QFETCH(QString, expected);
        Config cfg;
        cfg.popupPosition = clipitto::PopupPosition(mode);
        Fixture f(cfg);
        f.popup->resize(200, 150); // fits any test screen
        QVERIFY(f.show());
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        const QRect r(f.popup->pos(), f.popup->size());
        // 5% of the screen's width / height away from the sides it is near.
        const int mx = area.width() * 5 / 100;
        const int my = area.height() * 5 / 100;
        if (expected == QLatin1String("tl")) {
            QCOMPARE(r.topLeft(), area.topLeft() + QPoint(mx, my));
        } else if (expected == QLatin1String("tr")) {
            QCOMPARE(QPoint(r.right(), r.top()), QPoint(area.right() - mx, area.top() + my));
        } else if (expected == QLatin1String("bl")) {
            QCOMPARE(QPoint(r.left(), r.bottom()), QPoint(area.left() + mx, area.bottom() - my));
        } else if (expected == QLatin1String("br")) {
            QCOMPARE(r.bottomRight(), area.bottomRight() - QPoint(mx, my));
        } else {
            QVERIFY(qAbs(r.center().x() - area.center().x()) <= 1);
        }

        // A position left by dragging doesn't override these modes.
        f.popup->move(area.topLeft() + QPoint(3, 3));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Escape);
        QVERIFY(f.show());
        QCOMPARE(QRect(f.popup->pos(), f.popup->size()), r);
    }

    void popupLargerThanTheScreenOpensAtItsCorner()
    {
        Fixture f;
        const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
        f.popup->resize(area.width() + 300, area.height() + 300);
        QVERIFY(f.show());
        QCOMPARE(f.popup->pos(), area.topLeft());
    }

    void pictureRowsShowAThumbnailAndPreviewOnHover()
    {
        Fixture f;
        QImage thumb(160, 90, QImage::Format_RGB32);
        thumb.fill(Qt::darkCyan);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        thumb.save(&buffer, "PNG");
        clipitto::ImageClip clip;
        clip.png = png;
        clip.thumbnail = png;
        clip.width = 1600;
        clip.height = 900;
        clip.pixelHash = QStringLiteral("abc");
        const qint64 id = f.t.repo->ingestImage(clip).id;
        QVERIFY(f.show());

        const QModelIndex image = f.model()->findEntry(id); // first in Recent (newest)
        QVERIFY(f.model()->entryAt(image)->image);
        QCOMPARE(image.data(HistoryModel::TitleRole).toString(), QStringLiteral("Image 1600×900"));
        QVERIFY(!image.data(HistoryModel::ThumbnailRole).value<QPixmap>().isNull());
        // At least two lines tall, even with one preview line per copy.
        auto* view = f.popup->view();
        const QModelIndex text = f.model()->findEntry(f.t.repo->search(QStringLiteral("gamma")).front().id);
        QVERIFY(view->visualRect(image).height() > view->visualRect(text).height());

        // Hovering shows the larger preview; a text row shows none.
        QHelpEvent hover(QEvent::ToolTip, view->visualRect(image).center(),
                         view->viewport()->mapToGlobal(view->visualRect(image).center()));
        QCoreApplication::sendEvent(view->viewport(), &hover);
        QVERIFY(view->imagePreview() && view->imagePreview()->isVisible());
        QHelpEvent elsewhere(QEvent::ToolTip, view->visualRect(text).center(),
                             view->viewport()->mapToGlobal(view->visualRect(text).center()));
        QCoreApplication::sendEvent(view->viewport(), &elsewhere);
        QVERIFY(!view->imagePreview()->isVisible());
    }

    void clearButtonKeepsSavedCopiesAndItsMenuClearsEverything()
    {
        Fixture f; // ssh (pinned), alpha, beta, gamma ray
        f.t.repo->setGroup(f.t.repo->search(QStringLiteral("alpha")).front().id, QStringLiteral("Work"));
        QStringList asked;
        bool answer = false;
        f.popup->setConfirmPrompt([&](QWidget*, const QString& question) {
            asked << question;
            return answer;
        });
        QVERIFY(f.show());
        QToolButton* clear = f.popup->clearButton();
        QVERIFY(clear->isVisible());
        QCOMPARE(clear->popupMode(), QToolButton::MenuButtonPopup);

        // Cancelled: nothing changes.
        clear->click();
        QCOMPARE(asked.size(), 1);
        QVERIFY2(asked.last().contains(QLatin1String("Clear Recent (3 copies)")), qPrintable(asked.last()));
        QCOMPARE(f.t.repo->count(), 4);

        // The button: beta and gamma ray go; the pinned and the grouped copy stay (the grouped
        // one only leaves Recent).
        answer = true;
        clear->click();
        QCOMPARE(f.t.repo->count(), 2);
        QCOMPARE(f.t.repo->search(QStringLiteral("gamma")).size(), 0u);
        QCOMPARE(QApplication::focusWidget(), f.popup->searchBar());
        QVERIFY(f.t.repo->recent(10, /*unsavedOnly=*/false).size() == 1); // just the pinned one is left

        // The menu's second entry: everything, also in groups.
        const QList<QAction*> actions = clear->menu()->actions();
        QCOMPARE(actions.size(), 4); // Clear Recent, Clear everything, a separator, Snapshots…
        actions.at(1)->trigger();
        QVERIFY2(asked.last().contains(QLatin1String("Delete all 2 copies")), qPrintable(asked.last()));
        QCOMPARE(f.t.repo->count(), 0);
        QCOMPARE(f.t.repo->groups(), QStringList{QStringLiteral("Work")});

        // Nothing left: says so instead of asking.
        QStringList messages;
        f.popup->setNotify([&](QWidget*, const QString& message) { messages << message; });
        clear->click();
        QCOMPARE(messages.size(), 1);
        QCOMPARE(asked.size(), 3);
    }

    void deleteInRecentKeepsAGroupedCopyInItsGroup()
    {
        GroupFixture f; // beta in Work, alpha in Work/Servers; gamma ray and ssh are not grouped
        QVERIFY(f.show());
        f.popup->view()->selectIndex(f.model()->findEntry(f.betaId));
        QCOMPARE(f.currentContent(), QStringLiteral("beta"));
        QVERIFY(!f.current().parent().isValid()); // the one in the Recent list
        f.popup->searchBar()->setFocus();
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Delete);

        const auto beta = f.t.repo->get(f.betaId);
        QVERIFY(beta.has_value()); // not deleted
        QCOMPARE(beta->group, QStringLiteral("Work"));
        QVERIFY(!f.model()->findEntry(f.betaId).isValid()); // off the list...
        QVERIFY(f.model()->findEntry(f.betaId, QStringLiteral("Work")).isValid()); // ...and in its group
        QCOMPARE(f.t.repo->recentUnpinned(10).size(), 2u); // alpha is still on Recent

        // An unfiled copy is deleted as before.
        f.popup->view()->selectIndex(f.model()->findEntry(f.t.repo->search(QStringLiteral("gamma")).front().id));
        f.popup->searchBar()->setFocus();
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Delete);
        QVERIFY(f.t.repo->search(QStringLiteral("gamma")).empty());
    }

    void groupAndFavoritesMenusKeepTheirCopiesOutOfRecent()
    {
        GroupFixture f;
        f.t.repo->setFavorite(f.t.repo->search(QStringLiteral("gamma")).front().id, true);
        QVERIFY(f.show());
        const auto recentIds = [&] {
            QList<qint64> out;
            for (const Entry& e : f.t.repo->recentUnpinned(10)) {
                out << e.id;
            }
            return out;
        };
        QCOMPARE(recentIds().size(), 3u);

        QMenu* group = f.popup->createGroupMenu(QStringLiteral("Work"), f.popup.get());
        QAction* keepOut = nullptr;
        for (QAction* a : group->actions()) {
            if (a->isCheckable()) {
                keepOut = a;
            }
        }
        QVERIFY(keepOut);
        QVERIFY(!keepOut->isChecked());
        keepOut->trigger();
        QVERIFY(f.t.repo->groupHiddenFromRecent(QStringLiteral("Work")));
        QCOMPARE(recentIds().size(), 1u); // only the starred gamma ray, in no group
        delete group;

        QMenu* favorites = f.popup->createFavoritesMenu(f.popup.get());
        QCOMPARE(favorites->actions().size(), 1);
        QVERIFY(favorites->actions().first()->isCheckable());
        favorites->actions().first()->trigger();
        QVERIFY(f.t.repo->favoritesHiddenFromRecent());
        QCOMPARE(recentIds().size(), 0u);
        delete favorites;

        // The group's menu shows the rule as it is now.
        QMenu* again = f.popup->createGroupMenu(QStringLiteral("Work"), f.popup.get());
        bool checked = false;
        for (QAction* a : again->actions()) {
            checked = checked || (a->isCheckable() && a->isChecked());
        }
        QVERIFY(checked);
        delete again;
    }

    void deleteInTheSearchBoxRemovesTheSelectedCopy()
    {
        Fixture f;
        QVERIFY(f.show());
        auto* search = f.popup->searchBar();
        QCOMPARE(f.currentContent(), QStringLiteral("ssh -J bastion app")); // selected on opening
        QTest::keyClick(search, Qt::Key_Down); // gamma ray
        QTest::keyClick(f.popup->view(), Qt::Key_Up); // back on ssh... in the list
        f.popup->searchBar()->setFocus();
        QTest::keyClick(search, Qt::Key_Delete); // empty box: deletes the selected copy
        QCOMPARE(f.t.repo->count(), 3);
        QVERIFY(f.t.repo->search(QStringLiteral("bastion")).empty());
        QCOMPARE(QApplication::focusWidget(), search); // still typing in the search box
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray")); // the next copy is selected

        // Right after typing, while the search hasn't run yet, Delete first brings the list
        // up to date instead of deleting what the previous search had selected.
        QTest::keyClicks(search, QStringLiteral("alp"));
        QVERIFY(f.popup->controller()->isPending());
        QTest::keyClick(search, Qt::Key_Delete);
        QCOMPARE(f.t.repo->count(), 3);
        QCOMPARE(f.currentContent(), QStringLiteral("alpha"));
        search->clear();

        // With text: Delete at the end removes the selected match, elsewhere it edits.
        QTest::keyClicks(search, QStringLiteral("beta"));
        f.popup->controller()->refresh();
        QCOMPARE(f.currentContent(), QStringLiteral("beta"));
        search->setCursorPosition(1);
        QTest::keyClick(search, Qt::Key_Delete);
        QCOMPARE(search->text(), QStringLiteral("bta")); // edited, nothing deleted
        QCOMPARE(f.t.repo->count(), 3);
    }

    void startFocusPicksWhereTheSelectionStarts()
    {
        // Fixture: ssh (pinned), then Recent: gamma ray, beta, alpha (alpha put in a group).
        const auto start = [](clipitto::StartFocus focus, const QString& group) {
            Config cfg;
            cfg.startFocus = focus;
            auto f = std::make_unique<Fixture>(cfg);
            if (!group.isEmpty()) {
                f->t.repo->setGroup(f->t.repo->search(QStringLiteral("alpha")).front().id, group);
            }
            return f;
        };
        auto pinned = start(clipitto::StartFocus::Pinned, QStringLiteral("Work"));
        QVERIFY(pinned->show());
        QCOMPARE(pinned->currentContent(), QStringLiteral("ssh -J bastion app"));

        auto grouped = start(clipitto::StartFocus::Grouped, QStringLiteral("Work"));
        QVERIFY(grouped->show());
        QCOMPARE(grouped->currentContent(), QStringLiteral("alpha"));

        auto unsaved = start(clipitto::StartFocus::Unsaved, QStringLiteral("Work"));
        QVERIFY(unsaved->show());
        QCOMPARE(unsaved->currentContent(), QStringLiteral("gamma ray"));
        // After a search too: the top result (all kinds, newest first).
        QTest::keyClicks(unsaved->popup->searchBar(), QStringLiteral("a"));
        unsaved->popup->controller()->refresh();
        QCOMPARE(unsaved->model()->entryAt(unsaved->current())->id,
                 unsaved->model()->entryAt(unsaved->model()->firstEntry())->id);

        // Nothing of that kind: the first copy.
        auto none = start(clipitto::StartFocus::Grouped, QString());
        QVERIFY(none->show());
        QCOMPARE(none->currentContent(), QStringLiteral("ssh -J bastion app"));
    }

    void unsavedStartFocusPicksTheNewestMatchOfASearch()
    {
        Config cfg;
        cfg.startFocus = clipitto::StartFocus::Unsaved;
        Fixture f(cfg);
        // Relevance would rank the older, denser match first; "first recent" is the newest one.
        f.t.repo->ingest(QStringLiteral("needle needle needle"));
        f.t.repo->ingest(QStringLiteral("a needle in a very long line of other words to dilute it"));
        QVERIFY(f.show());
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("needle"));
        f.popup->controller()->refresh();
        QCOMPARE(f.currentContent(), QStringLiteral("a needle in a very long line of other words to dilute it"));
    }

    void unsavedStartFocusStartsOnTopOfRecentEvenWhenSaved()
    {
        Config cfg;
        cfg.startFocus = clipitto::StartFocus::Unsaved;
        Fixture f(cfg);
        f.t.repo->ingest(QStringLiteral("newest saved copy"));
        f.t.repo->setGroup(f.t.repo->search(QStringLiteral("newest saved")).front().id, QStringLiteral("Work"));
        QVERIFY(f.show());
        QCOMPARE(f.currentContent(), QStringLiteral("newest saved copy"));
    }

    void choosingACopyHidesThePopup()
    {
        Fixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("gamma"));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Return);
        QCOMPARE(activated.size(), 1);
        QVERIFY(!f.popup->isVisible());
    }

    void ctrlSStarsIntoFavorites()
    {
        Fixture f;
        QVERIFY(f.show());
        QVERIFY(!f.model()->groupsRoot().isValid()); // no groups, no favorites yet
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_Down); // gamma ray
        QTest::keyClick(f.popup->view(), Qt::Key_S, Qt::ControlModifier);

        const auto gammaId = f.t.repo->search(QStringLiteral("gamma")).front().id;
        QVERIFY(f.t.repo->get(gammaId)->favorite);
        // It is in Favorites, the first group, and stays in Recent with the cursor on it.
        const QModelIndex favorites = f.model()->findGroup(HistoryModel::favoritesPath());
        QVERIFY(favorites.isValid());
        QCOMPARE(favorites.parent(), f.model()->groupsRoot());
        QCOMPARE(favorites.row(), 0);
        QCOMPARE(f.model()->rowCount(favorites), 1);
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray"));
        QVERIFY(!f.current().parent().isValid());
        QCOMPARE(f.model()->entryAt(f.model()->index(0, 0, favorites))->content, QStringLiteral("gamma ray"));

        // Ctrl+S again unstars it: back in Recent, Favorites stays (empty) as the first group.
        QTest::keyClick(f.popup->view(), Qt::Key_S, Qt::ControlModifier);
        QVERIFY(!f.t.repo->get(gammaId)->favorite);
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray"));
        QVERIFY(!f.current().parent().isValid()); // a Recent row
    }

    void fullFavoritesExplainsInsteadOfStarring()
    {
        Config cfg;
        Fixture f(cfg);
        f.t.repo->setLimits({/*favorites=*/1, /*starsPerGroup=*/10, /*pins=*/10});
        f.t.repo->setFavorite(f.t.repo->search(QStringLiteral("beta")).front().id, true);
        QStringList messages;
        f.popup->setNotify([&](QWidget*, const QString& message) { messages << message; });
        QVERIFY(f.show());
        f.enterList(); // the Groups row
        QTest::keyClick(f.popup->view(), Qt::Key_End); // alpha
        QTest::keyClick(f.popup->view(), Qt::Key_S, Qt::ControlModifier);
        QVERIFY(!f.t.repo->search(QStringLiteral("alpha")).front().favorite);
        QCOMPARE(messages.size(), 1);
        QVERIFY2(messages.first().contains(QStringLiteral("Favorites already has 1")), qPrintable(messages.first()));
    }

    void ctrlPPinsAndAltArrowsReorderPins()
    {
        Fixture f;
        QVERIFY(f.show());
        f.enterList(); // ssh (pinned)
        QTest::keyClick(f.popup->view(), Qt::Key_Down); // gamma ray
        QTest::keyClick(f.popup->view(), Qt::Key_P, Qt::ControlModifier);
        // Rows: #Pinned, ssh, gamma ray, #Recent, beta, alpha
        QCOMPARE(f.model()->entryAt(f.model()->index(2, 0))->content, QStringLiteral("gamma ray"));
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray"));

        QTest::keyClick(f.popup->view(), Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(f.model()->entryAt(f.model()->index(1, 0))->content, QStringLiteral("gamma ray"));
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray")); // the cursor moved with it

        QTest::keyClick(f.popup->view(), Qt::Key_P, Qt::ControlModifier); // unpin
        QCOMPARE(f.t.repo->pinned(10).size(), 1u);
        QCOMPARE(f.currentContent(), QStringLiteral("gamma ray"));
    }

    void pinLimitExplains()
    {
        Fixture f;
        for (int i = 0; i < 9; ++i) {
            f.t.repo->setPinned(f.t.repo->ingest(QStringLiteral("pin %1").arg(i)).id, true);
        }
        QStringList messages;
        f.popup->setNotify([&](QWidget*, const QString& message) { messages << message; });
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_End); // alpha, not pinned
        QTest::keyClick(f.popup->view(), Qt::Key_P, Qt::ControlModifier);
        QCOMPARE(f.t.repo->pinned(20).size(), 10u);
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.first().contains(QStringLiteral("up to 10")));
    }

    void ctrlGAndCtrlEUsePrompts()
    {
        Fixture f;
        QStringList offeredGroups;
        f.popup->setGroupPrompt([&](QWidget*, const QString&, const QStringList& choices) {
            offeredGroups = choices;
            return std::optional<QString>(QStringLiteral("Work"));
        });
        f.popup->setEditPrompt([](QWidget*, const QString&, const std::optional<QString>&,
                                  const clipitto::ui::EditApply& apply) {
            return apply({QStringLiteral("my title"), std::nullopt}).isEmpty();
        });
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_End); // alpha
        QTest::keyClick(f.popup->view(), Qt::Key_G, Qt::ControlModifier);
        QTest::keyClick(f.popup->view(), Qt::Key_E, Qt::ControlModifier);

        const auto alpha = f.t.repo->search(QStringLiteral("alpha")).front();
        QCOMPARE(alpha.group, QStringLiteral("Work"));
        QCOMPARE(alpha.note, QStringLiteral("my title"));
        QVERIFY(offeredGroups.isEmpty()); // no groups existed yet
        QCOMPARE(f.currentContent(), QStringLiteral("alpha")); // followed into its group
        QCOMPARE(f.current().data(HistoryModel::TitleRole).toString(), QStringLiteral("my title"));
    }

    void groupPromptArrowKeysReachEveryGroup_data()
    {
        QTest::addColumn<QStringList>("groups");
        QTest::addColumn<QString>("current");
        QTest::addColumn<int>("downs");
        QTest::addColumn<QString>("expected");
        const QStringList two{QStringLiteral("Home"), QStringLiteral("Work")};
        QTest::newRow("one group, none yet") << QStringList{QStringLiteral("Work")} << QString() << 1
                                             << QStringLiteral("Work");
        QTest::newRow("first of two, none yet") << two << QString() << 1 << QStringLiteral("Home");
        QTest::newRow("second of two, none yet") << two << QString() << 2 << QStringLiteral("Work");
        QTest::newRow("next after the current one") << two << QStringLiteral("Home") << 1 << QStringLiteral("Work");
    }

    void groupPromptArrowKeysReachEveryGroup()
    {
        QFETCH(QStringList, groups);
        QFETCH(QString, current);
        QFETCH(int, downs);
        QFETCH(QString, expected);
        bool driven = false;
        // Runs inside the dialog's event loop. Closes the dialog whatever happens (no hang).
        QTimer::singleShot(0, [&] {
            QWidget* modal = QApplication::activeModalWidget();
            if (modal && QTest::qWaitForWindowActive(modal)) {
                if (auto* combo = modal->findChild<QComboBox*>()) {
                    for (int i = 0; i < downs; ++i) {
                        QTest::keyClick(combo, Qt::Key_Down);
                    }
                    QTest::keyClick(combo, Qt::Key_Return);
                    driven = true;
                    return;
                }
            }
            if (modal) {
                modal->close();
            }
        });
        const std::optional<QString> chosen = clipitto::ui::askGroup(nullptr, current, groups);
        QVERIFY(driven);
        QVERIFY(chosen);
        QCOMPARE(*chosen, expected);
    }

    void editPromptGetsTheTextOfPlainText()
    {
        Fixture f;
        std::vector<std::optional<QString>> offered;
        f.popup->setEditPrompt([&](QWidget*, const QString&, const std::optional<QString>& text,
                                   const clipitto::ui::EditApply&) {
            offered.push_back(text);
            return false;
        });
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_End); // alpha
        QTest::keyClick(f.popup->view(), Qt::Key_E, Qt::ControlModifier);
        QCOMPARE(offered.size(), size_t(1));
        QCOMPARE(*offered[0], QStringLiteral("alpha"));
    }

    void editPromptSavesTextAndReportsRefusals()
    {
        Fixture f;
        QSignalSpy spy(f.popup.get(), &PopupWindow::textEdited);
        QStringList problems;
        f.popup->setEditPrompt([&](QWidget*, const QString&, const std::optional<QString>&,
                                   const clipitto::ui::EditApply& apply) {
            problems << apply({QStringLiteral("n"), QStringLiteral("")});
            problems << apply({QStringLiteral("n"), QStringLiteral("beta")}); // another copy's text
            problems << apply({QStringLiteral("n"), QStringLiteral("alpha two")});
            return true;
        });
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_End); // alpha
        QTest::keyClick(f.popup->view(), Qt::Key_E, Qt::ControlModifier);
        QCOMPARE(problems.size(), 3);
        QVERIFY(!problems[0].isEmpty());
        QVERIFY(!problems[1].isEmpty());
        QVERIFY(problems[2].isEmpty());
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(1).toString(), QStringLiteral("alpha two"));
        const auto e = f.t.repo->search(QStringLiteral("alpha")).front();
        QCOMPARE(e.content, QStringLiteral("alpha two"));
        QCOMPARE(e.note, QStringLiteral("n"));
    }

    // Drives the real dialog: types into its boxes, then runs `finish` on it.

    static bool driveEditDialog(const std::optional<QString>& text, const std::function<void(QWidget*)>& finish, QString* savedNote = nullptr,
                                std::optional<QString>* savedText = nullptr, bool* hadTextBox = nullptr)
    {
        QTimer::singleShot(0, [&] {
            QWidget* modal = QApplication::activeModalWidget();
            if (!modal) {
                return;
            }
            if (hadTextBox) {
                *hadTextBox = modal->findChild<QPlainTextEdit*>(QStringLiteral("editTextBox")) != nullptr;
            }
            finish(modal);
            if (QApplication::activeModalWidget() == modal) {
                modal->close(); // never hang
            }
        });
        const auto prompt = clipitto::ui::defaultEditPrompt();
        return prompt(nullptr, QStringLiteral("old"), text, [&](const clipitto::ui::CopyEdit& edit) -> QString {
            if (savedNote) {
                *savedNote = edit.note;
            }
            if (savedText) {
                *savedText = edit.text;
            }
            if (edit.text && edit.text->isEmpty()) {
                return QStringLiteral("empty");
            }
            return {};
        });
    }

    void editDialogFieldsAndKeys()
    {
        bool hadText = true;
        // A picture or password: no text box; Enter in the Note box saves.
        QString note;
        QVERIFY(driveEditDialog(std::nullopt, [](QWidget* d) {
            auto* box = d->findChild<QLineEdit*>(QStringLiteral("editNoteBox"));
            box->setText(QStringLiteral("renamed"));
            QTest::keyClick(box, Qt::Key_Return);
        }, &note, nullptr, &hadText));
        QVERIFY(!hadText);
        QCOMPARE(note, QStringLiteral("renamed"));

        // Plain text: Ctrl+Enter in the Text box saves, Enter there only adds a line.
        std::optional<QString> saved;
        QVERIFY(driveEditDialog(QStringLiteral("abc"), [](QWidget* d) {
            auto* box = d->findChild<QPlainTextEdit*>(QStringLiteral("editTextBox"));
            box->setFocus();
            box->moveCursor(QTextCursor::End);
            QTest::keyClick(box, Qt::Key_Return);
            QTest::keyClicks(box, QStringLiteral("def"));
            QTest::keyClick(box, Qt::Key_Return, Qt::ControlModifier);
        }, nullptr, &saved, &hadText));
        QVERIFY(hadText);
        QCOMPARE(*saved, QStringLiteral("abc\ndef"));

        // Esc cancels without saving.
        saved.reset();
        QVERIFY(!driveEditDialog(QStringLiteral("abc"), [](QWidget* d) { QTest::keyClick(d, Qt::Key_Escape); }, nullptr,
                                 &saved));
        QVERIFY(!saved);

        // A refusal shows in the dialog and keeps it open.
        QString shown;
        QVERIFY(!driveEditDialog(QStringLiteral("abc"), [&](QWidget* d) {
            auto* box = d->findChild<QPlainTextEdit*>(QStringLiteral("editTextBox"));
            box->clear();
            QTest::keyClick(box, Qt::Key_Return, Qt::ControlModifier);
            auto* err = d->findChild<QLabel*>(QStringLiteral("editError"));
            shown = err->isVisibleTo(d) ? err->text() : QString();
        }));
        QCOMPARE(shown, QStringLiteral("empty"));
    }

    void cancelledPromptChangesNothing()
    {
        Fixture f;
        f.popup->setEditPrompt([](QWidget*, const QString&, const std::optional<QString>&,
                                  const clipitto::ui::EditApply&) { return false; });
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_E, Qt::ControlModifier);
        QVERIFY(f.t.repo->get(f.pinnedId)->note.isEmpty());
    }

    void deleteRemovesAndSelectsNeighbor()
    {
        Fixture f;
        QVERIFY(f.show());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_Down); // gamma ray
        QTest::keyClick(f.popup->view(), Qt::Key_Delete);
        QCOMPARE(f.t.repo->count(), 3);
        QCOMPARE(f.currentContent(), QStringLiteral("beta"));
    }

    void contextMenuActions()
    {
        Fixture f;
        QVERIFY(f.show());
        const Entry beta = *f.model()->entryAt(f.model()->index(4, 0));
        std::unique_ptr<QMenu> menu(f.popup->createContextMenu(beta, nullptr));
        QStringList texts;
        QAction* deleteAction = nullptr;
        for (QAction* a : menu->actions()) {
            texts << a->text();
            if (a->text() == QLatin1String("Delete")) {
                deleteAction = a;
            }
        }
        QVERIFY(texts.contains(QStringLiteral("★ Star")));
        QVERIFY(texts.contains(QStringLiteral("Pin to the top")));
        QVERIFY(texts.contains(QStringLiteral("Group")));
        QVERIFY(texts.contains(QStringLiteral("Add note…\tF2")));
        QVERIFY(deleteAction);
        deleteAction->trigger();
        QVERIFY(!f.t.repo->get(beta.id));
    }

    void pasteTextFromPictureReadsAndPastesTheText()
    {
        Fixture f;
        QImage thumb(40, 20, QImage::Format_RGB32);
        thumb.fill(Qt::white);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        thumb.save(&buffer, "PNG");
        clipitto::ImageClip clip;
        clip.png = png;
        clip.thumbnail = png;
        clip.width = 40;
        clip.height = 20;
        clip.pixelHash = QStringLiteral("ocr");
        const qint64 id = f.t.repo->ingestImage(clip).id;
        QVERIFY(f.show());
        const Entry picture = *f.model()->entryAt(f.model()->findEntry(id));
        // The picture's "Paste as" menu (also what Shift+Enter opens): the text first, then it changed, then the picture.
        const auto pasteAs = [&](std::unique_ptr<QMenu>& owner) -> QMenu* {
            owner.reset(f.popup->createContextMenu(picture, f.popup.get()));
            for (QAction* a : owner->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    return a->menu();
                }
            }
            return nullptr;
        };
        // Finds "Paste text from picture" (found, enabled) and clicks it when asked.
        const auto entry = [&](bool click) {
            std::unique_ptr<QMenu> owner;
            QMenu* menu = pasteAs(owner);
            if (!menu || menu->actions().isEmpty()) {
                return std::pair<bool, bool>(false, false);
            }
            QAction* a = menu->actions().first(); // first: the most useful for a picture
            if (a->text().remove(QLatin1Char('&')) != QLatin1String("Paste text from picture")) {
                return std::pair<bool, bool>(false, false);
            }
            const std::pair<bool, bool> state(true, a->isEnabled());
            if (click) {
                a->trigger();
            }
            return state;
        };
        // No text recognition on this computer: the entry is there, disabled.
        QCOMPARE(entry(false), (std::pair<bool, bool>(true, false)));

        qint64 askedFor = 0;
        QString reply = QStringLiteral("hello from a screenshot");
        f.popup->setTextFromPicture(
            [&](qint64 pid, std::function<void(const QString&, const QString&)> done) {
                askedFor = pid;
                done(reply, QString());
            },
            true, QString());
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        QCOMPARE(entry(true), (std::pair<bool, bool>(true, true)));
        QCOMPARE(askedFor, id);
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(pasted.at(0).at(0).toString(), reply);

        // A picture without text: nothing is pasted, and the user is told.
        QStringList messages;
        QStringList hints;
        f.popup->setNotify([&](QWidget*, const QString& message) { messages << message; });
        f.popup->setTextViewer([&](QWidget*, const QString& text, bool) {
            hints << text;
            return false;
        });
        reply = QStringLiteral("  \n ");
        entry(true);
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(hints, QStringList{QStringLiteral("No text found in the picture.")}); // quiet: nothing went wrong
        QVERIFY(messages.isEmpty());

        // The text changed: "one line" turns the lines into one. And the picture itself can be pasted.
        reply = QStringLiteral("line one\nline two");
        std::unique_ptr<QMenu> owner;
        QMenu* menu = pasteAs(owner);
        QVERIFY(menu);
        QMenu* changed = nullptr;
        for (QAction* a : menu->actions()) {
            if (a->menu()) {
                changed = a->menu();
            }
        }
        QVERIFY(changed);
        for (QAction* a : changed->actions()) {
            if (a->text().remove(QLatin1Char('&')) == QLatin1String("One line")) {
                a->trigger();
            }
        }
        QCOMPARE(pasted.size(), 2);
        QCOMPARE(pasted.at(1).at(0).toString(), QStringLiteral("line one line two"));
        QSignalSpy picturePasted(f.popup.get(), &PopupWindow::entryActivated);
        for (QAction* a : menu->actions()) {
            if (a->text().remove(QLatin1Char('&')).startsWith(QLatin1String("Paste the picture"))) {
                a->trigger();
            }
        }
        QCOMPARE(picturePasted.size(), 1);
        QCOMPARE(picturePasted.at(0).at(0).value<Entry>().id, id);
    }

    void pasteAsKeyboardLayoutFollowsTheSetting()
    {
        Fixture f;
        QVERIFY(f.show());
        const Entry beta = *f.model()->entryAt(f.model()->index(4, 0));
        Entry typed = beta;
        typed.content = QStringLiteral("xccv");
        Entry hebrew = beta;
        hebrew.content = QStringLiteral("סבבה");
        const auto texts = [&](const Entry& e) {
            std::unique_ptr<QMenu> menu(f.popup->createContextMenu(e, f.popup.get()));
            QMenu* paste = nullptr;
            for (QAction* a : menu->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    paste = a->menu();
                }
            }
            QStringList out;
            if (paste) {
                for (QAction* a : paste->actions()) {
                    out << a->text().remove(QLatin1Char('&'));
                }
            }
            return out;
        };
        const auto layouts = [&](const char* setting) {
            clipitto::Config c;
            c.keyboardLayouts = QString::fromLatin1(setting);
            f.popup->applyConfig(c);
        };
        const auto hasKeyboard = [](const QStringList& t) {
            return std::any_of(t.begin(), t.end(), [](const QString& s) { return s.contains(QLatin1String("keyboard")); });
        };

        layouts("none");
        QVERIFY(!hasKeyboard(texts(typed)));

        // One layout: a single entry, the opposite of the text's language, with a preview of the result.
        layouts("he");
        QVERIFY(texts(typed).join(QLatin1Char('|')).contains(QStringLiteral("As Hebrew keyboard: סבבה")));
        QVERIFY(texts(hebrew).join(QLatin1Char('|')).contains(QStringLiteral("As English keyboard: xccv")));

        // Several: a submenu of them.
        layouts("he, ru");
        std::unique_ptr<QMenu> menu(f.popup->createContextMenu(typed, f.popup.get()));
        QMenu* paste = nullptr;
        for (QAction* a : menu->actions()) {
            if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                paste = a->menu();
            }
        }
        QVERIFY(paste);
        QMenu* more = nullptr;
        for (QAction* a : paste->actions()) {
            if (a->menu()) {
                more = a->menu();
            }
        }
        QVERIFY(more);
        QCOMPARE(more->actions().size(), 2);
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        more->actions().first()->trigger();
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(pasted.at(0).at(0).toString(), QStringLiteral("סבבה"));
    }

    void pasteAsFollowsTheItemList()
    {
        Fixture f;
        QVERIFY(f.show());
        Entry text = *f.model()->entryAt(f.model()->index(4, 0));
        text.content = QStringLiteral("Hello");
        const auto texts = [&](const Entry& e) {
            std::unique_ptr<QMenu> menu(f.popup->createContextMenu(e, f.popup.get()));
            QStringList out;
            for (QAction* a : menu->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    for (QAction* b : a->menu()->actions()) {
                        out << b->text();
                    }
                }
            }
            return out;
        };
        const auto set = [&](const char* items) {
            clipitto::Config c;
            c.pasteAsText = QString::fromLatin1(items);
            c.pasteAsOthers = false; // the "Others" submenu has its own test
            f.popup->applyConfig(c);
        };
        const int all = int(texts(text).size());
        QVERIFY(all >= 12);

        set("lower,upper,-title");
        QStringList custom = texts(text);
        QCOMPARE(custom.size(), all - 1);
        QVERIFY(custom.at(0).contains(QLatin1String("lower")));
        QVERIFY(custom.at(1).contains(QLatin1String("UPPER")));
        QVERIFY(!custom.join(QLatin1Char('|')).contains(QLatin1String("Title")));

        // Unknown ids are ignored.
        set("bogus,trim");
        custom = texts(text);
        QCOMPARE(custom.size(), all);
        QVERIFY(custom.first().contains(QLatin1String("m white space")));

        // A letter shared by two shown items belongs to the first: "Collapse &spaces" and "Tran&slate".
        set("-upper,-lower,-title,-trim,-oneline,-json_pretty,-json_minify,-url_encode,-url_decode,-base64_encode,-base64_decode");
        custom = texts(text);
        QVERIFY(custom.first().contains(QLatin1String("&spaces")));
        for (const QString& t : custom.mid(1)) {
            QVERIFY2(!t.contains(QLatin1String("&s")), qPrintable(t));
        }

        // Everything hidden: a disabled hint, no error.
        set("-upper,-lower,-title,-trim,-collapse,-oneline,-json_pretty,-json_minify,-url_encode,-url_decode,-base64_encode,-base64_decode,-clean_link,-layout,-translate,-once,-smart,-edit,-type");
        custom = texts(text);
        QCOMPARE(custom.size(), 1);
        QVERIFY(custom.first().contains(QLatin1String("No items selected")));
    }

    void contextMenuShowsATextCopyAsAQrCode()
    {
        Fixture f;
        QVERIFY(f.show());
        QString shown;
        f.popup->setQrView([&](QWidget*, const QString& text) { shown = text; });
        const Entry text = *f.t.repo->get(f.t.repo->ingest(QStringLiteral("https://example.org/a")).id);
        const auto qrAction = [&](const Entry& entry, std::unique_ptr<QMenu>& owner) -> QAction* {
            owner.reset(f.popup->createContextMenu(entry, f.popup.get()));
            for (QAction* a : owner->actions()) {
                if (a->text().remove(QLatin1Char('&')).startsWith(QLatin1String("Show as QR code"))) {
                    return a;
                }
            }
            return nullptr;
        };
        std::unique_ptr<QMenu> menu;
        QAction* action = qrAction(text, menu);
        QVERIFY(action);
        action->trigger();
        QCOMPARE(shown, QStringLiteral("https://example.org/a"));

        // Chosen after the copy became a password meanwhile: nothing is shown.
        const auto live = f.t.repo->ingest(QStringLiteral("hunter2 or so"));
        Entry liveEntry = *f.t.repo->get(live.id);
        shown.clear();
        QAction* late = qrAction(liveEntry, menu);
        QVERIFY(late);
        f.t.repo->convertToSecret(live.id, QByteArray("sealed"), QString());
        late->trigger();
        QVERIFY2(shown.isEmpty(), "a password's text reached the QR view");

        // Not for a password (its text must never be put on a screen) and not for a picture.
        Entry secret = text;
        secret.secret = true;
        QVERIFY(!qrAction(secret, menu));
        Entry picture = text;
        picture.image = true;
        QVERIFY(!qrAction(picture, menu));
    }

    void numberMenuGroupsEverythingByBase()
    {
        Fixture f;
        QVERIFY(f.show());
        const auto numberMenu = [&](const QString& content) -> QStringList {
            const Entry entry = *f.t.repo->get(f.t.repo->ingest(content).id);
            std::unique_ptr<QMenu> menu(f.popup->createContextMenu(entry, f.popup.get()));
            for (QAction* a : menu->actions()) {
                if (!a->menu() || a->text().remove(QLatin1Char('&')) != QLatin1String("Paste as")) {
                    continue;
                }
                for (QAction* item : a->menu()->actions()) {
                    if (item->menu() && item->text().remove(QLatin1Char('&')) == QLatin1String("Number")) {
                        QStringList lines;
                        for (QAction* line : item->menu()->actions()) {
                            lines << (line->isSeparator() ? QStringLiteral("---") : line->text());
                        }
                        return lines;
                    }
                }
            }
            return {};
        };
        // Digits only: both readings, each with its own heading, its conversion, its bits and the bits set.
        QCOMPARE(numberMenu(QStringLiteral("123")),
                 (QStringList{QStringLiteral("Read as hex"), QStringLiteral("To decimal: 291"),
                              QStringLiteral("As bits: 0000000100100011"), QStringLiteral("Bits set: 8 5 1 0"),
                              QStringLiteral("---"), QStringLiteral("Read as decimal"), QStringLiteral("To hex: 7b"),
                              QStringLiteral("As bits: 01111011"), QStringLiteral("Bits set: 6 5 4 3 1 0")}));
        // One reading (hex letters): no headings.
        const QStringList hex = numberMenu(QStringLiteral("0x2c"));
        QVERIFY(!hex.isEmpty());
        QVERIFY(!hex.contains(QStringLiteral("Read as hex")));
        QCOMPARE(hex.first(), QStringLiteral("To decimal: 44"));
        QVERIFY(hex.contains(QStringLiteral("As bits: 00101100")));
    }

    void pasteAsOffersFormattingOnlyForACopyThatHasIt()
    {
        Fixture f;
        QVERIFY(f.show());
        Entry text = *f.model()->entryAt(f.model()->index(4, 0));
        text.content = QStringLiteral("Hello");
        const auto withFormatting = [&](const Entry& entry) -> QAction* {
            std::unique_ptr<QMenu> menu(f.popup->createContextMenu(entry, f.popup.get()));
            for (QAction* a : menu->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    for (QAction* item : a->menu()->actions()) {
                        if (item->text().remove(QLatin1Char('&')) == QLatin1String("With formatting")) {
                            menu.release(); // the action lives in the menu; the test ends right after
                            return item;
                        }
                    }
                }
            }
            return nullptr;
        };
        text.rich = false;
        QVERIFY(!withFormatting(text));

        text.rich = true;
        QSignalSpy rich(f.popup.get(), &PopupWindow::richActivated);
        QAction* item = withFormatting(text);
        QVERIFY(item);
        item->trigger();
        QCOMPARE(rich.size(), 1);
        QCOMPARE(rich.at(0).at(0).value<Entry>().id, text.id);
    }

    void pasteAsEndsWithOthersAndStartsOnTheFirstItem()
    {
        Fixture f;
        QVERIFY(f.show());
        Entry text = *f.model()->entryAt(f.model()->index(4, 0));
        text.content = QStringLiteral("Hello");
        const auto pasteAsMenu = [&](std::unique_ptr<QMenu>& owner) -> QMenu* {
            owner.reset(f.popup->createContextMenu(text, f.popup.get()));
            for (QAction* a : owner->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    return a->menu();
                }
            }
            return nullptr;
        };
        const auto others = [](QMenu* menu) -> QMenu* {
            QAction* last = menu->actions().isEmpty() ? nullptr : menu->actions().last();
            return last && last->menu() && last->text().remove(QLatin1Char('&')) == QLatin1String("Others") ? last->menu()
                                                                                                           : nullptr;
        };
        std::unique_ptr<QMenu> owner;
        clipitto::Config c;
        c.pasteAsText = QStringLiteral("lower,upper,-title,-trim");
        f.popup->applyConfig(c); // pasteAsOthers is on by default
        QMenu* menu = pasteAsMenu(owner);
        QVERIFY(menu);
        QMenu* more = others(menu);
        QVERIFY(more);
        QStringList hidden;
        for (QAction* a : more->actions()) {
            hidden << a->text().remove(QLatin1Char('&'));
        }
        QVERIFY(hidden.contains(QLatin1String("Title Case")));
        QVERIFY(hidden.contains(QLatin1String("Trim white space at the ends")));
        QVERIFY(!hidden.contains(QLatin1String("lower case")));

        // Nothing hidden: no empty submenu.
        c.pasteAsText.clear();
        f.popup->applyConfig(c);
        QVERIFY(!others(pasteAsMenu(owner)));

        // Switched off: no submenu either.
        c.pasteAsText = QStringLiteral("lower,-upper");
        c.pasteAsOthers = false;
        f.popup->applyConfig(c);
        QVERIFY(!others(pasteAsMenu(owner)));
    }

    // A fake translation engine: packs zh→en (Han text) and en→zh (Latin text); "translating" upper-cases and prefixes.
    static clipitto::ui::TranslationSupport fakeTranslation(bool withPacks = true)
    {
        clipitto::ui::TranslationSupport s;
        s.builtIn = true;
        const QList<clipitto::ui::TranslationPackInfo> all = withPacks
            ? QList<clipitto::ui::TranslationPackInfo>{{"zh-en", "Chinese → English"}, {"en-zh", "English → Chinese"}}
            : QList<clipitto::ui::TranslationPackInfo>{};
        s.packsFor = [all](const QString& text) {
            QList<clipitto::ui::TranslationPackInfo> out;
            for (const auto& p : all) {
                const bool han = p.id == "zh-en";
                const bool textHan = text.contains(QChar(0x4F60));
                if (text.isEmpty() || han == textHan) {
                    out.push_back(p);
                }
            }
            return out;
        };
        s.fits = [](const QString& id, const QString& text) { return (id == "zh-en") == text.contains(QChar(0x4F60)); };
        s.translate = [](const QString& id, const QString& text, std::function<void(const QString&, const QString&)> done) {
            done(QStringLiteral("[%1] %2").arg(id, text), QString());
        };
        return s;
    }

    void translateMenuOffersThePacksThatFitTheText()
    {
        Fixture f;
        QVERIFY(f.show());
        const Entry beta = *f.model()->entryAt(f.model()->index(4, 0));
        // No translation in the build: nothing about it in the menu.
        {
            std::unique_ptr<QMenu> owner(f.popup->createContextMenu(beta, f.popup.get()));
            for (QAction* a : owner->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    for (QAction* b : a->menu()->actions()) {
                        QVERIFY(b->text().remove(QLatin1Char('&')) != QLatin1String("Translate"));
                    }
                }
            }
        }

        // With packs: a Latin text offers the English pack only; choosing it translates and pastes.
        f.popup->setTranslation(fakeTranslation());
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        {
            std::unique_ptr<QMenu> owner(f.popup->createContextMenu(beta, f.popup.get()));
            QMenu* paste = nullptr;
            for (QAction* a : owner->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    paste = a->menu();
                }
            }
            QVERIFY(paste);
            QMenu* translate = nullptr;
            for (QAction* b : paste->actions()) {
                if (b->menu() && b->text().remove(QLatin1Char('&')) == QLatin1String("Translate")) {
                    translate = b->menu();
                }
            }
            QVERIFY(translate);
            // The pack first, then (second) the same as Ctrl+T: see the translation without pasting it.
            QCOMPARE(translate->actions().size(), 2);
            QCOMPARE(translate->actions().first()->text(), QStringLiteral("English → Chinese"));
            QVERIFY(translate->actions().at(1)->text().startsWith(QStringLiteral("Show the translation only")));
            QVERIFY(translate->actions().at(1)->text().contains(QStringLiteral("Ctrl+T")));
            translate->actions().first()->trigger();
        }
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(pasted.at(0).at(0).toString(), QStringLiteral("[en-zh] ") + beta.content);

        // No pack installed: the entry is there but disabled, saying why.
        f.popup->setTranslation(fakeTranslation(/*withPacks=*/false));
        std::unique_ptr<QMenu> owner(f.popup->createContextMenu(beta, f.popup.get()));
        QMenu* paste = nullptr;
        for (QAction* a : owner->actions()) {
            if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                paste = a->menu();
            }
        }
        QVERIFY(paste);
        QAction* none = nullptr;
        for (QAction* b : paste->actions()) {
            if (b->text().remove(QLatin1Char('&')) == QLatin1String("Translate")) {
                none = b;
            }
        }
        QVERIFY(none && !none->isEnabled());
        QVERIFY(none->toolTip().contains(QStringLiteral("Settings")));
    }

    void theTranslateSubmenuCanShowTheTranslationWithoutPasting()
    {
        Fixture f;
        QVERIFY(f.show());
        QStringList shown;
        f.popup->setTextViewer([&](QWidget*, const QString& text, bool) {
            shown << text;
            return false; // Paste not chosen
        });
        f.popup->setTranslation(fakeTranslation());
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        const Entry beta = f.t.repo->search(QStringLiteral("beta")).front();
        f.popup->view()->selectIndex(f.model()->findEntry(beta.id));
        std::unique_ptr<QMenu> menu(f.popup->createContextMenu(beta, f.popup.get()));
        QAction* show = menu->findChild<QAction*>(QStringLiteral("translate_preview"));
        QVERIFY(show);
        show->trigger();
        QCOMPARE(shown, QStringList{QStringLiteral("[en-zh] beta")});
        QCOMPARE(pasted.size(), 0);
    }

    void ctrlTShowsTheTranslationWithoutPasting()
    {
        Fixture f;
        QVERIFY(f.show());
        QStringList warnings; // the warning box (yellow sign, beep): for real problems only
        QStringList shown; // the quiet window
        bool pasteChosen = false;
        f.popup->setNotify([&](QWidget*, const QString& message) { warnings << message; });
        f.popup->setTextViewer([&](QWidget*, const QString& text, bool offerPaste) {
            shown << (offerPaste ? text : QStringLiteral("(hint) ") + text);
            return pasteChosen;
        });
        f.popup->setTranslation(fakeTranslation());
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        f.popup->view()->selectIndex(f.model()->findEntry(f.t.repo->search(QStringLiteral("beta")).front().id));
        f.popup->previewTranslation();
        QCOMPARE(shown, QStringList{QStringLiteral("[en-zh] beta")});
        QVERIFY(warnings.isEmpty()); // not shown as if something went wrong
        QCOMPARE(pasted.size(), 0);
        // Paste chosen in the window: now it is pasted.
        pasteChosen = true;
        f.popup->view()->selectIndex(f.model()->findEntry(f.t.repo->search(QStringLiteral("beta")).front().id)); // the list was refreshed
        f.popup->previewTranslation();
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(pasted.at(0).at(0).toString(), QStringLiteral("[en-zh] beta"));
        QVERIFY(warnings.isEmpty());
    }

    void aTranslationThatNeverAnswersDoesNotLeaveThePopupStuck()
    {
        Fixture f;
        QVERIFY(f.show());
        QStringList warnings;
        f.popup->setNotify([&](QWidget*, const QString& message) { warnings << message; });
        auto support = fakeTranslation();
        std::function<void(const QString&, const QString&)> late; // the answer, given after the popup gave up
        support.translate = [&late](const QString&, const QString&, std::function<void(const QString&, const QString&)> done) {
            late = std::move(done);
        };
        f.popup->setTranslation(support);
        f.popup->setTranslateTimeoutMs(200);
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        f.popup->view()->selectIndex(f.model()->findEntry(f.t.repo->search(QStringLiteral("beta")).front().id));
        f.popup->previewTranslation();
        QVERIFY(f.popup->isBusy()); // "Translating…"
        QTRY_VERIFY_WITH_TIMEOUT(!warnings.isEmpty(), 3000);
        QVERIFY(!f.popup->isBusy()); // usable again
        QVERIFY(warnings.at(0).contains(QStringLiteral("did not finish")));
        late(QStringLiteral("too late"), QString()); // ignored
        QCOMPARE(pasted.size(), 0);
        QCOMPARE(warnings.size(), 1);
    }

    void translateTextFromAPicture()
    {
        Fixture f;
        QImage thumb(40, 20, QImage::Format_RGB32);
        thumb.fill(Qt::white);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        thumb.save(&buffer, "PNG");
        clipitto::ImageClip clip;
        clip.png = png;
        clip.thumbnail = png;
        clip.width = 40;
        clip.height = 20;
        clip.pixelHash = QStringLiteral("tr");
        const qint64 id = f.t.repo->ingestImage(clip).id;
        QVERIFY(f.show());
        const Entry picture = *f.model()->entryAt(f.model()->findEntry(id));
        QString read = QString(QChar(0x4F60)) + QStringLiteral("好");
        f.popup->setTextFromPicture(
            [&](qint64, std::function<void(const QString&, const QString&)> done) { done(read, QString()); }, true, QString());
        f.popup->setTranslation(fakeTranslation());
        QStringList messages;
        f.popup->setNotify([&](QWidget*, const QString& m) { messages << m; });
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        const auto choose = [&](const QString& packLabel) {
            std::unique_ptr<QMenu> owner(f.popup->createContextMenu(picture, f.popup.get()));
            for (QAction* a : owner->actions()) {
                if (!a->menu() || a->text().remove(QLatin1Char('&')) != QLatin1String("Paste as")) {
                    continue;
                }
                for (QAction* b : a->menu()->actions()) {
                    if (b->menu() && b->text().remove(QLatin1Char('&')) == QLatin1String("Translate text from picture")) {
                        for (QAction* p : b->menu()->actions()) {
                            if (p->text() == packLabel) {
                                p->trigger();
                                return true;
                            }
                        }
                    }
                }
            }
            return false;
        };
        // Both packs are offered for a picture (its text is not known yet); the fitting one translates.
        QVERIFY(choose(QStringLiteral("Chinese → English")));
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(pasted.at(0).at(0).toString(), QStringLiteral("[zh-en] ") + read);
        // A pack for another language than the text: nothing is pasted, the user is told.
        QStringList hints;
        f.popup->setTextViewer([&](QWidget*, const QString& text, bool) {
            hints << text;
            return false;
        });
        QVERIFY(choose(QStringLiteral("English → Chinese")));
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(hints.size(), 1); // told quietly: it is not a problem with ClipItTo
        QVERIFY(messages.isEmpty());
    }

    void pasteAsMenuIsOrangeAndDarkerOnALightTheme()
    {
        Fixture f;
        QVERIFY(f.show());
        const Entry beta = *f.model()->entryAt(f.model()->index(4, 0));
        const auto styleFor = [&](const QColor& window) {
            QPalette p = f.popup->palette();
            p.setColor(QPalette::Window, window);
            f.popup->setPalette(p);
            std::unique_ptr<QMenu> menu(f.popup->createContextMenu(beta, f.popup.get()));
            for (QAction* a : menu->actions()) {
                if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                    return a->menu()->styleSheet();
                }
            }
            return QString();
        };
        const QString dark = styleFor(QColor(30, 30, 30));
        const QString light = styleFor(QColor(250, 250, 250));
        QVERIFY(dark.contains(QStringLiteral("#e08a1e")));
        QVERIFY(dark.contains(QStringLiteral("border: 1px solid")));
        QVERIFY(light.contains(QStringLiteral("#b85c00")));
        QVERIFY(!light.contains(QStringLiteral("#e08a1e")));
        QVERIFY(light.contains(QStringLiteral("border: 1px solid")));
    }

    void pasteAsTransformsTheTextAndLeavesTheCopyAlone()
    {
        Fixture f;
        QVERIFY(f.show());
        const Entry beta = *f.model()->entryAt(f.model()->index(4, 0));
        std::unique_ptr<QMenu> menu(f.popup->createContextMenu(beta, nullptr));
        QMenu* sub = nullptr;
        for (QAction* a : menu->actions()) {
            if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                sub = a->menu();
            }
        }
        QVERIFY(sub);
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        QSignalSpy plain(f.popup.get(), &PopupWindow::entryActivated);
        for (QAction* a : sub->actions()) {
            if (a->text().remove(QLatin1Char('&')) == QLatin1String("UPPER CASE")) {
                a->trigger();
            }
        }
        QCOMPARE(pasted.size(), 1);
        QCOMPARE(pasted.at(0).at(0).toString(), beta.content.toUpper());
        QCOMPARE(plain.size(), 0); // the stored copy is not "used"
        QCOMPARE(f.t.repo->get(beta.id)->content, beta.content);

        // A picture's "Paste as" has its own choices (text from the picture first), not the text transforms.
        Entry picture = beta;
        picture.image = true;
        std::unique_ptr<QMenu> pictureMenu(f.popup->createContextMenu(picture, nullptr));
        QMenu* pictureChoices = nullptr;
        for (QAction* a : pictureMenu->actions()) {
            if (a->menu() && a->text().remove(QLatin1Char('&')) == QLatin1String("Paste as")) {
                pictureChoices = a->menu();
            }
        }
        QVERIFY(pictureChoices);
        QCOMPARE(pictureChoices->actions().first()->text().remove(QLatin1Char('&')), QStringLiteral("Paste text from picture"));
        for (QAction* a : pictureChoices->actions()) {
            QVERIFY(a->text().remove(QLatin1Char('&')) != QLatin1String("UPPER CASE"));
        }
    }

    void reopeningClearsTheQuery()
    {
        Fixture f;
        QVERIFY(f.show());
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("gamma"));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Escape);
        QVERIFY(f.show());
        QVERIFY(f.popup->searchBar()->text().isEmpty());
        QCOMPARE(f.model()->rowCount(), 6);
    }

    void newClipRefreshesVisibleDefaultView()
    {
        Fixture f;
        QVERIFY(f.show());
        f.t.repo->ingest(QStringLiteral("fresh"));
        f.popup->historyChanged();
        QCOMPARE(f.model()->entryAt(f.model()->index(3, 0))->content, QStringLiteral("fresh"));
        QCOMPARE(f.currentContent(), QStringLiteral("ssh -J bastion app")); // selection kept
    }

    // --- Group tree ---------------------------------------------------------------------

    void groupsRowIsFirstAndCollapsed()
    {
        GroupFixture f;
        QVERIFY(f.show());
        const QModelIndex root = f.model()->groupsRoot();
        QCOMPARE(root.row(), 0);
        QVERIFY(!f.popup->view()->isExpanded(root));
        QCOMPARE(f.currentContent(), QStringLiteral("ssh -J bastion app")); // Enter still copies a copy
    }

    void keyboardWalksTheGroupTree()
    {
        GroupFixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Up);
        QCOMPARE(f.current(), f.model()->groupsRoot()); // the row right under the search box

        auto* view = f.popup->view();
        QTest::keyClick(view, Qt::Key_Right);
        QVERIFY(view->isExpanded(f.model()->groupsRoot()));
        QTest::keyClick(view, Qt::Key_Down);
        QCOMPARE(f.current(), f.model()->findGroup(HistoryModel::favoritesPath())); // always first
        QTest::keyClick(view, Qt::Key_Down);
        QCOMPARE(f.current(), f.model()->findGroup(QStringLiteral("Work")));
        QTest::keyClick(view, Qt::Key_Return); // Enter on a group opens it
        QVERIFY(view->isExpanded(f.current()));
        QTest::keyClick(view, Qt::Key_Down);
        QCOMPARE(f.current(), f.model()->findGroup(QStringLiteral("Work/Servers")));
        QTest::keyClick(view, Qt::Key_Down); // over the collapsed Servers, to Work's own copy
        QCOMPARE(f.currentContent(), QStringLiteral("beta"));
        QCOMPARE(f.model()->pathAt(f.current()), QStringLiteral("Work"));

        QTest::keyClick(view, Qt::Key_Up);
        QTest::keyClick(view, Qt::Key_Right); // open Servers
        QTest::keyClick(view, Qt::Key_Down);
        QCOMPARE(f.currentContent(), QStringLiteral("alpha"));
        QTest::keyClick(view, Qt::Key_Return);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.at(0).at(0).value<Entry>().content, QStringLiteral("alpha"));
    }

    void leftCollapsesAndUpReturnsToSearch()
    {
        GroupFixture f;
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Up);
        auto* view = f.popup->view();
        QTest::keyClick(view, Qt::Key_Right);
        QTest::keyClick(view, Qt::Key_Left);
        QVERIFY(!view->isExpanded(f.model()->groupsRoot()));
        QTest::keyClick(view, Qt::Key_Up);
        QCOMPARE(QApplication::focusWidget(), f.popup->searchBar());
    }

    void rightInEmptySearchOpensGroups()
    {
        GroupFixture f;
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Right);
        QCOMPARE(QApplication::focusWidget(), f.popup->view());
        QCOMPARE(f.current(), f.model()->groupsRoot());
        QVERIFY(f.popup->view()->isExpanded(f.current()));

        // With text, Right just moves the text cursor.
        QTest::keyClick(f.popup->view(), Qt::Key_Up);
        QTest::keyClicks(f.popup->searchBar(), QStringLiteral("ab"));
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Left);
        QCOMPARE(f.popup->searchBar()->cursorPosition(), 1);
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Right);
        QCOMPARE(f.popup->searchBar()->cursorPosition(), 2);
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Home);
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(f.popup->searchBar()->selectedText(), QStringLiteral("a"));
        QCOMPARE(QApplication::focusWidget(), f.popup->searchBar());
    }

    // The user closed the popup and types somewhere else: a late result must not be pasted there, nor a box shown.
    void slowResultsAreDroppedOnceThePopupIsClosed()
    {
        GroupFixture f;
        std::function<void(const QString&, const QString&)> read;
        std::function<void(const QString&, const QString&)> translated;
        auto support = fakeTranslation();
        support.translate = [&](const QString&, const QString&, std::function<void(const QString&, const QString&)> done) { translated = done; };
        f.popup->setTranslation(support);
        f.popup->setTextFromPicture([&](qint64, std::function<void(const QString&, const QString&)> done) { read = done; }, true, QString());
        int boxes = 0;
        f.popup->setNotify([&](QWidget*, const QString&) { ++boxes; });
        QSignalSpy pasted(f.popup.get(), &PopupWindow::textActivated);
        const QString en = QStringLiteral("en-zh");
        const QString text = QStringLiteral("hello");

        QVERIFY(f.show());
        f.popup->translateAndPaste(en, text);
        f.popup->hidePopup();
        translated(QStringLiteral("late"), QString());
        QVERIFY(!f.popup->isBusy());

        f.popup->showPopup();
        f.popup->translateAndPaste(en, text);
        f.popup->hidePopup();
        translated(QString(), QStringLiteral("late error"));

        f.popup->showPopup();
        f.popup->pasteTextFromPicture(1);
        f.popup->hidePopup();
        read(text, QString());
        QVERIFY(!f.popup->isBusy());

        f.popup->showPopup();
        translated = nullptr;
        f.popup->translatePictureAndPaste(1, en);
        f.popup->hidePopup();
        read(text, QString());
        QVERIFY(!translated); // not even begun
        QVERIFY(!f.popup->isBusy());

        f.popup->showPopup();
        f.popup->translatePictureAndPaste(1, en);
        read(text, QString());
        f.popup->hidePopup();
        translated(QStringLiteral("late"), QString());
        QCOMPARE(pasted.size(), 0);
        QCOMPARE(boxes, 0);

        f.popup->showPopup(); // still open: pasted as before
        f.popup->translateAndPaste(en, text);
        translated(QStringLiteral("in time"), QString());
        QCOMPARE(pasted.size(), 1);
    }

    void enterInSearchCopiesEvenWhenGroupsRowWasSelected()
    {
        GroupFixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Up); // Groups row (above the selected first copy)
        QTest::keyClick(f.popup->view(), Qt::Key_Up); // back to search
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Return);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.at(0).at(0).value<Entry>().content, QStringLiteral("ssh -J bastion app"));
    }

    void clickTogglesGroups()
    {
        GroupFixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        auto* view = f.popup->view();
        const QModelIndex root = f.model()->groupsRoot();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->visualRect(root).center());
        QVERIFY(view->isExpanded(root));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->visualRect(root).center());
        QVERIFY(!view->isExpanded(root));
        QCOMPARE(activated.size(), 0);
    }

    void expansionSurvivesRefreshButNotReopening()
    {
        GroupFixture f;
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Right);
        f.popup->view()->expand(f.model()->findGroup(QStringLiteral("Work")));
        f.t.repo->ingest(QStringLiteral("fresh"));
        f.popup->historyChanged(); // model rebuilt
        QVERIFY(f.popup->view()->isExpanded(f.model()->groupsRoot()));
        QVERIFY(f.popup->view()->isExpanded(f.model()->findGroup(QStringLiteral("Work"))));

        QTest::keyClick(f.popup->view(), Qt::Key_Escape);
        QVERIFY(f.show());
        QVERIFY(!f.popup->view()->isExpanded(f.model()->groupsRoot()));
    }

    void groupMenuCreatesSubGroup()
    {
        GroupFixture f;
        f.popup->setTextPrompt([](QWidget*, const QString&, const QString&, const QString&) {
            return std::optional<QString>(QStringLiteral("Prod"));
        });
        QVERIFY(f.show());
        std::unique_ptr<QMenu> menu(f.popup->createGroupMenu(QStringLiteral("Work/Servers"), nullptr));
        QAction* create = menu->actions().value(0);
        QCOMPARE(create->text(), QStringLiteral("New sub-group…"));
        create->trigger();
        QVERIFY(f.t.repo->groups().contains(QStringLiteral("Work/Servers/Prod")));
        // The new group is revealed and selected.
        QCOMPARE(f.current(), f.model()->findGroup(QStringLiteral("Work/Servers/Prod")));
        QVERIFY(f.popup->view()->isExpanded(f.model()->findGroup(QStringLiteral("Work/Servers"))));
    }

    void groupsRowMenuCreatesTopLevelGroup()
    {
        GroupFixture f;
        f.popup->setTextPrompt([](QWidget*, const QString&, const QString&, const QString&) {
            return std::optional<QString>(QStringLiteral("Personal"));
        });
        QVERIFY(f.show());
        std::unique_ptr<QMenu> menu(f.popup->createGroupMenu(QString(), nullptr));
        menu->actions().value(0)->trigger();
        QVERIFY(f.t.repo->groups().contains(QStringLiteral("Personal")));
    }

    void altArrowsReorderGroupsButNotFavorites()
    {
        GroupFixture f;
        f.t.repo->createGroup(QStringLiteral("Personal"));
        QVERIFY(f.show());
        auto* view = f.popup->view();
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Right);
        QTest::keyClick(view, Qt::Key_Down); // Favorites
        QTest::keyClick(view, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(f.model()->findGroup(HistoryModel::favoritesPath()).row(), 0); // stays first
        QTest::keyClick(view, Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(f.model()->findGroup(HistoryModel::favoritesPath()).row(), 0);

        QTest::keyClick(view, Qt::Key_Down); // Personal (by name, before Work)
        QCOMPARE(f.current(), f.model()->findGroup(QStringLiteral("Personal")));
        QTest::keyClick(view, Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(f.t.repo->groups(), (QStringList{"Work", "Work/Servers", "Personal"}));
        QCOMPARE(f.current(), f.model()->findGroup(QStringLiteral("Personal"))); // cursor followed
        QCOMPARE(f.current().row(), 2); // Favorites, Work, Personal
        QTest::keyClick(view, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(f.current().row(), 1);
    }

    void ctrlGRenamesAndDelDeletesAGroup()
    {
        GroupFixture f;
        f.popup->setTextPrompt([](QWidget*, const QString&, const QString&, const QString& current) {
            return current == QLatin1String("Work") ? std::optional<QString>(QStringLiteral("Jobs")) : std::nullopt;
        });
        bool asked = false;
        f.popup->setConfirmPrompt([&](QWidget*, const QString&) {
            asked = true;
            return true;
        });
        QVERIFY(f.show());
        auto* view = f.popup->view();
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Right);
        QTest::keyClick(view, Qt::Key_Down); // Favorites: Ctrl+G and Del do nothing there
        QTest::keyClick(view, Qt::Key_G, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_Delete);
        QCOMPARE(f.current(), f.model()->findGroup(HistoryModel::favoritesPath()));
        QTest::keyClick(view, Qt::Key_Down); // Work
        QTest::keyClick(view, Qt::Key_G, Qt::ControlModifier);
        QCOMPARE(f.t.repo->get(f.betaId)->group, QStringLiteral("Jobs"));
        QCOMPARE(f.t.repo->get(f.alphaId)->group, QStringLiteral("Jobs/Servers"));
        QCOMPARE(f.current(), f.model()->findGroup(QStringLiteral("Jobs")));

        QTest::keyClick(view, Qt::Key_Delete);
        QVERIFY(asked);
        QVERIFY(f.t.repo->groups().isEmpty());
        QCOMPARE(f.t.repo->count(), 4); // copies kept
    }

    void f2RenamesGroupAndCopyAndNotFavorites()
    {
        GroupFixture f;
        QStringList asked;
        f.popup->setTextPrompt([&](QWidget*, const QString&, const QString&, const QString& current) {
            asked << current;
            return current == QLatin1String("Work") ? std::optional<QString>(QStringLiteral("Jobs")) : std::nullopt;
        });
        QVERIFY(f.show());
        auto* view = f.popup->view();
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Right);
        QTest::keyClick(view, Qt::Key_F2); // Groups header: nothing
        QTest::keyClick(view, Qt::Key_Down); // Favorites: nothing
        QTest::keyClick(view, Qt::Key_F2);
        QVERIFY(asked.isEmpty());
        QTest::keyClick(view, Qt::Key_Down); // Work
        QTest::keyClick(view, Qt::Key_F2);
        QCOMPARE(asked, QStringList{QStringLiteral("Work")});
        QCOMPARE(f.t.repo->get(f.betaId)->group, QStringLiteral("Jobs"));
    }

    void f2EditsTheNoteOfACopyFromListAndSearch()
    {
        Fixture f;
        int calls = 0;
        f.popup->setEditPrompt([&](QWidget*, const QString&, const std::optional<QString>&,
                                   const clipitto::ui::EditApply& apply) {
            ++calls;
            return apply({QStringLiteral("renamed"), std::nullopt}).isEmpty();
        });
        QVERIFY(f.show());
        QTest::keyClick(f.popup->searchBar(), Qt::Key_F2); // search box focused
        QCOMPARE(calls, 1);
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_End);
        QTest::keyClick(f.popup->view(), Qt::Key_F2);
        QCOMPARE(calls, 2);
        QCOMPARE(f.t.repo->search(QStringLiteral("alpha")).front().note, QStringLiteral("renamed"));
    }

    void renameConflictIsReported()
    {
        GroupFixture f;
        f.t.repo->createGroup(QStringLiteral("Home"));
        f.popup->setTextPrompt([](QWidget*, const QString&, const QString&, const QString&) {
            return std::optional<QString>(QStringLiteral("Home"));
        });
        QString reported;
        f.popup->setNotify([&](QWidget*, const QString& message) { reported = message; });
        QVERIFY(f.show());
        std::unique_ptr<QMenu> menu(f.popup->createGroupMenu(QStringLiteral("Work"), nullptr));
        menu->actions().value(1)->trigger(); // Rename group…
        QVERIFY(reported.contains(QLatin1String("already exists")));
        QVERIFY(f.t.repo->groups().contains(QStringLiteral("Work")));
    }

    void busyPopupShowsTheNoticeAndBlocksInput()
    {
        Fixture f;
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        QVERIFY(f.show());
        f.popup->setBusy(QStringLiteral("Encrypting the history…"));
        QCOMPARE(f.model()->rowCount(), 0);
        QVERIFY(!f.popup->searchBar()->isEnabled());
        f.t.repo->ingest(QStringLiteral("arrives meanwhile"));
        f.popup->historyChanged(); // ignored while busy
        QCOMPARE(f.model()->rowCount(), 0);
        QTest::keyClick(f.popup.get(), Qt::Key_Return);
        QCOMPARE(activated.size(), 0);

        f.popup->setBusy(QString());
        QVERIFY(f.popup->searchBar()->isEnabled());
        QCOMPARE(f.model()->entryAt(f.model()->index(3, 0))->content, QStringLiteral("arrives meanwhile"));
    }

    void settingsButtonAndShortcut()
    {
        Fixture f;
        QSignalSpy requested(f.popup.get(), &PopupWindow::settingsRequested);
        QVERIFY(f.show());
        QTest::mouseClick(f.popup->settingsButton(), Qt::LeftButton);
        QCOMPARE(requested.size(), 1);
        QTest::keyClick(f.popup->searchBar(), Qt::Key_Comma, Qt::ControlModifier);
        QCOMPARE(requested.size(), 2);
    }

    void focusLossHidesWhenEnabled()
    {
        TestDb t;
        t.repo->ingest(QStringLiteral("x"));
        Config cfg;
        cfg.hideOnFocusLoss = true;
        PopupWindow popup(*t.repo, cfg);
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowActive(&popup));

        QWidget other;
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QTRY_VERIFY(!popup.isVisible());

        // A move the platform refused (no compositor here) doesn't keep it open afterwards.
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowActive(&popup));
        QVERIFY(!popup.startSystemMove());
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QTRY_VERIFY(!popup.isVisible());
    }

    // Wayland: the compositor moves the popup and may hold the focus meanwhile.
    void compositorMoveKeepsThePopupOpenUntilItEnds()
    {
        TestDb t;
        t.repo->ingest(QStringLiteral("x"));
        Config cfg;
        cfg.hideOnFocusLoss = true;
        PopupWindow popup(*t.repo, cfg);
        popup.setSystemMoveStarter([](QWindow*) { return true; });
        QWidget other;
        const auto focusOther = [&other] {
            other.show();
            other.activateWindow();
            return QTest::qWaitForWindowActive(&other);
        };
        const auto reactivatePopup = [&popup] {
            popup.activateWindow();
            return QTest::qWaitForWindowActive(&popup);
        };

        // Focus taken during the move, and given back after it: stays open.
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowActive(&popup));
        QVERIFY(popup.startSystemMove());
        QVERIFY(focusOther());
        QTest::qWait(50);
        QVERIFY(popup.isVisible());
        QVERIFY(reactivatePopup());
        // ...and the move is over: a later focus loss closes it as usual.
        QVERIFY(focusOther());
        QTRY_VERIFY(!popup.isVisible());

        // Focus taken and never given back: closes once the pointer is back on it.
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowActive(&popup));
        QVERIFY(popup.startSystemMove());
        QVERIFY(focusOther());
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&popup, &leave);
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
        QCoreApplication::sendEvent(&popup, &enter);
        QVERIFY(popup.isVisible()); // gives the focus a moment to come back
        QTRY_VERIFY_WITH_TIMEOUT(!popup.isVisible(), PopupWindow::kSystemMoveSettleMs + 2000);

        // Focus kept during the move: the pointer coming back ends it, so a later focus loss
        // closes the popup as usual (instead of being taken for part of the move).
        popup.showPopup();
        QVERIFY(QTest::qWaitForWindowActive(&popup));
        QVERIFY(popup.startSystemMove());
        QCoreApplication::sendEvent(&popup, &leave);
        QCoreApplication::sendEvent(&popup, &enter);
        QTest::qWait(PopupWindow::kSystemMoveSettleMs + 100);
        QVERIFY(popup.isVisible()); // still active: nothing to close for
        QVERIFY(focusOther());
        QTRY_VERIFY(!popup.isVisible());
    }

    // --- Password copies ----------------------------------------------------------------

    void namingANewPassword()
    {
        PasswordFixture f;
        QStringList suggestions;
        std::optional<QString> answer;
        bool openedForIt = false;
        qint64 selected = 0;
        f.popup->setNamePrompt([&](QWidget*, const QString& suggestion) {
            suggestions << suggestion;
            openedForIt = f.popup->isVisible(); // the popup is open while the box is
            const Entry* e = f.model()->entryAt(f.current());
            selected = e ? e->id : 0; // ... with the new copy selected
            return answer;
        });
        const auto newPassword = [&](const char* match, const QString& note) {
            const auto& v = f.keeper.vault();
            return f.t.repo->ingestSecret(v.seal(match), v.match(match), note, QString()).id;
        };

        // Closed popup: it opens for the box, and closes again (the focus goes back to the user).
        const qint64 first = newPassword("one", QStringLiteral("Firefox"));
        answer = QStringLiteral("Bank login");
        f.popup->askPasswordNote(first, QStringLiteral("Firefox"));
        QTRY_COMPARE(suggestions.size(), 1);
        QCOMPARE(suggestions.at(0), QStringLiteral("Firefox")); // the placeholder: where it came from
        QVERIFY(openedForIt);
        QCOMPARE(selected, first);
        QTRY_VERIFY(!f.popup->isVisible());
        QCOMPARE(f.t.repo->get(first)->note, QStringLiteral("Bank login"));

        // Empty keeps the default note (the app); cancelled does too.
        const qint64 second = newPassword("two", QStringLiteral("Chrome"));
        answer = QString();
        f.popup->askPasswordNote(second, QStringLiteral("Chrome"));
        QTRY_COMPARE(suggestions.size(), 2);
        QTRY_VERIFY(!f.popup->isVisible());
        QCOMPARE(f.t.repo->get(second)->note, QStringLiteral("Chrome"));
        const qint64 third = newPassword("three", QStringLiteral("Safari"));
        answer = std::nullopt;
        f.popup->askPasswordNote(third, QStringLiteral("Safari"));
        QTRY_COMPARE(suggestions.size(), 3);
        QTRY_VERIFY(!f.popup->isVisible());
        QCOMPARE(f.t.repo->get(third)->note, QStringLiteral("Safari"));

        // Even if the copy has no note yet, nothing typed (OK, Enter or Cancel) saves the
        // suggestion as its note: the default is the app it came from.
        const qint64 bare = newPassword("bare", QString());
        QVERIFY(f.t.repo->get(bare)->note.isEmpty());
        answer = QString();
        f.popup->askPasswordNote(bare, QStringLiteral("Firefox"));
        QTRY_COMPARE(suggestions.size(), 4);
        QTRY_COMPARE(f.t.repo->get(bare)->note, QStringLiteral("Firefox"));
        const qint64 bareCancelled = newPassword("bare2", QString());
        answer = std::nullopt;
        f.popup->askPasswordNote(bareCancelled, QStringLiteral("Edge"));
        QTRY_COMPARE(suggestions.size(), 5);
        QTRY_COMPARE(f.t.repo->get(bareCancelled)->note, QStringLiteral("Edge"));
        answer = QStringLiteral("   "); // only spaces count as nothing too
        const qint64 spaces = newPassword("bare3", QString());
        f.popup->askPasswordNote(spaces, QStringLiteral("Brave"));
        QTRY_COMPARE(suggestions.size(), 6);
        QTRY_COMPARE(f.t.repo->get(spaces)->note, QStringLiteral("Brave"));

        // A popup that was open stays open.
        QVERIFY(f.show());
        const qint64 fourth = newPassword("four", QString());
        answer = QStringLiteral("  Wi-Fi  ");
        f.popup->askPasswordNote(fourth, QString()); // source unknown: no suggestion
        QTRY_COMPARE(suggestions.size(), 7);
        QCOMPARE(suggestions.at(6), QString());
        QTRY_VERIFY(f.t.repo->get(fourth)->note == QStringLiteral("Wi-Fi"));
        QVERIFY(f.popup->isVisible());
    }

    void onlyOneNameBoxAtATime()
    {
        PasswordFixture f;
        int asked = 0;
        qint64 other = 0;
        f.popup->setNamePrompt([&](QWidget*, const QString&) {
            ++asked;
            f.popup->askPasswordNote(other, QStringLiteral("again")); // a second copy while the box is open
            return std::optional<QString>(QStringLiteral("name"));
        });
        f.popup->setReplacePasswordPrompt([&](QWidget*, const QString&) {
            f.popup->askPasswordNote(other, QStringLiteral("again")); // nor over the question about a name in use
            return false;
        });
        const auto& v = f.keeper.vault();
        const qint64 a = f.t.repo->ingestSecret(v.seal("a"), v.match("a"), QStringLiteral("A"), QString()).id;
        other = f.t.repo->ingestSecret(v.seal("b"), v.match("b"), QStringLiteral("B"), QString()).id;
        f.popup->askPasswordNote(a, QStringLiteral("A"));
        f.popup->askPasswordNote(other, QStringLiteral("B")); // before the first box is even open
        QTRY_VERIFY(!f.popup->isVisible() && asked >= 1);
        QTest::qWait(100);
        QCOMPARE(asked, 1); // the second kept its default note
        QCOMPARE(f.t.repo->get(other)->note, QStringLiteral("B"));
        // ... and the next copy can be named again.
        f.popup->askPasswordNote(other, QStringLiteral("B"));
        QTRY_COMPARE(asked, 2);
    }

    // The real box: Keep waits for a name, the options make another password, an error keeps the same one in the box.
    void newPasswordBox()
    {
        const clipitto::ui::NewPasswordPrompt prompt = clipitto::ui::defaultNewPasswordPrompt();
        clipitto::passwordmaker::Options options;
        QList<clipitto::ui::NewPassword> kept;
        bool looked = false;
        QTimer::singleShot(50, qApp, [&] {
            auto* box = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(box);
            const auto close = qScopeGuard([box] { box->reject(); }); // a failed check must not leave it open
            auto* shown = box->findChild<QLabel*>(QStringLiteral("newPassword"));
            auto* name = box->findChild<QLineEdit*>(QStringLiteral("newPasswordName"));
            auto* length = box->findChild<QSpinBox*>(QStringLiteral("newPasswordLength"));
            auto* error = box->findChild<QLabel*>(QStringLiteral("newPasswordError"));
            auto* paste = box->findChild<QPushButton*>(QStringLiteral("newPasswordPaste"));
            QVERIFY(shown && name && length && error && paste);
            QCOMPARE(shown->text().size(), 20);
            QCOMPARE(shown->textInteractionFlags() & Qt::TextSelectableByMouse, Qt::TextInteractionFlags());
            QVERIFY(!paste->isEnabled());
            QTest::keyClick(name, Qt::Key_Return); // no name yet: nothing happens
            QVERIFY(kept.isEmpty() && box->isVisible());

            const QString first = shown->text();
            length->setValue(32);
            QCOMPARE(shown->text().size(), 32);
            QVERIFY(shown->text() != first);
            const QString made = shown->text();
            name->setText(QStringLiteral("  Bank  "));
            QCOMPARE(shown->text(), made); // typing the name changes nothing
            QTest::keyClick(name, Qt::Key_Return); // Enter keeps it; this first time that fails
            QCOMPARE(kept.size(), 1);
            QCOMPARE(kept.at(0).name, QStringLiteral("Bank"));
            QVERIFY(!kept.at(0).paste); // and never pastes
            QVERIFY(box->isVisible() && error->isVisible());
            QCOMPARE(shown->text(), made);
            paste->click();
            QCOMPARE(kept.size(), 2);
            QCOMPARE(kept.at(1).text, made);
            QVERIFY(kept.at(1).paste);
            QVERIFY(!box->isVisible());
            looked = true;
        });
        prompt(nullptr, options, [&kept](const clipitto::ui::NewPassword& made) {
            kept << made;
            return kept.size() == 1 ? QStringLiteral("not now") : QString();
        });
        QVERIFY(looked);
        QCOMPARE(options.length, 32); // for the next time
    }

    void createPasswordKeepsItSealedInThePasswordsGroup()
    {
        PasswordFixture f;
        f.t.repo->setGroupHiddenFromRecent(clipitto::PasswordKeeper::passwordsGroup(), true); // its row is not in the list
        QVERIFY(f.show());
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        bool paste = false;
        QString problem;
        f.popup->setNewPasswordPrompt([&](QWidget*, clipitto::passwordmaker::Options&, const clipitto::ui::KeepNewPassword& keep) {
            problem = keep({QStringLiteral("made-Here1"), QStringLiteral("Bank"), paste});
        });
        QTest::keyClick(f.popup.get(), Qt::Key_N, Qt::ControlModifier);
        QVERIFY(problem.isEmpty());
        auto named = f.t.repo->passwordsNamed(QStringLiteral("Bank"), 0);
        QCOMPARE(named.size(), size_t(1)); // kept while locked
        const auto entry = f.t.repo->get(named.front());
        QVERIFY(entry && entry->secret);
        QCOMPARE(entry->group, clipitto::PasswordKeeper::passwordsGroup());
        QVERIFY(!entry->content.contains(QLatin1String("made")));
        QCOMPARE(activated.size(), 0);
        QVERIFY(f.prompts.isEmpty()); // keeping it needs no master password
        QVERIFY(f.popup->isVisible());

        // Keep and paste: asks for the master password, then pastes this one, not the first of the list. The same name
        // is offered for replacing.
        paste = true;
        int offered = 0;
        f.popup->setReplacePasswordPrompt([&](QWidget*, const QString&) {
            ++offered;
            return true;
        });
        f.popup->createPassword(); // the same password again: the copy that is there is used
        QCOMPARE(offered, 0);
        QTRY_COMPARE(activated.size(), 1);
        QCOMPARE(activated.at(0).at(0).value<Entry>().id, named.front());
        QCOMPARE(f.prompts.size(), 1);
        QVERIFY(!f.popup->isVisible());
        QCOMPARE(f.keeper.reveal(named.front()).value_or(QByteArray()), QByteArray("made-Here1"));

        f.popup->setNewPasswordPrompt([](QWidget*, clipitto::passwordmaker::Options&, const clipitto::ui::KeepNewPassword& keep) {
            keep({QStringLiteral("another-One2"), QStringLiteral("bank"), false});
        });
        f.popup->createPassword(); // closed, as from the tray menu: it opens
        QVERIFY(f.popup->isVisible());
        QCOMPARE(offered, 1);
        named = f.t.repo->passwordsNamed(QStringLiteral("Bank"), 0);
        QCOMPARE(named.size(), size_t(1));
        QCOMPARE(f.keeper.reveal(named.front()).value_or(QByteArray()), QByteArray("another-One2"));
    }

    void panicWhileANewPasswordIsKeptLeavesNothingOnScreen()
    {
        PasswordFixture f; // locked, and "KeePassXC" is a name in use
        QVERIFY(f.show());
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        f.popup->setNewPasswordPrompt([](QWidget*, clipitto::passwordmaker::Options&, const clipitto::ui::KeepNewPassword& keep) {
            keep({QStringLiteral("made-Here1"), QStringLiteral("KeePassXC"), true});
        });
        bool offered = false;
        f.popup->setReplacePasswordPrompt([&](QWidget*, const QString&) {
            offered = true;
            f.t.repo->clearHistory(true);
            f.popup->panicReset();
            return false;
        });
        f.popup->createPassword();
        QVERIFY(offered);
        QVERIFY(f.prompts.isEmpty()); // no master password prompt after the panic
        QCOMPARE(activated.size(), 0);
        QVERIFY(!f.popup->isVisible());
    }

    void createPasswordCancelledOrWithoutAMasterPassword()
    {
        PasswordFixture f;
        int asked = 0;
        f.popup->setNewPasswordPrompt([&](QWidget*, clipitto::passwordmaker::Options&, const clipitto::ui::KeepNewPassword&) { ++asked; });
        const size_t before = f.t.repo->secretNotes().size();
        f.popup->createPassword();
        QCOMPARE(asked, 1);
        QCOMPARE(f.t.repo->secretNotes().size(), before);

        // The history became busy (being encrypted) while the box was open: nothing is written, the box can try again.
        QString problem;
        f.popup->setNewPasswordPrompt([&](QWidget*, clipitto::passwordmaker::Options&, const clipitto::ui::KeepNewPassword& keep) {
            f.popup->setBusy(QStringLiteral("Encrypting"));
            problem = keep({QStringLiteral("made-Here1"), QStringLiteral("Bank"), false});
            f.popup->setBusy(QString());
        });
        f.popup->createPassword();
        QVERIFY(!problem.isEmpty());
        QCOMPARE(f.t.repo->secretNotes().size(), before);

        f.keeper.reset();
        f.popup->createPassword();
        QCOMPARE(f.messages.size(), 1); // says to set a master password; no box
    }

    void passwordsInThePasswordsGroupCanStayOutOfRecent()
    {
        const auto listedInRecent = [](PasswordFixture& f, qint64 id) {
            for (int row = 0; row < f.model()->rowCount(); ++row) {
                const Entry* e = f.model()->entryAt(f.model()->index(row, 0));
                if (e && e->id == id) {
                    return true;
                }
            }
            return false;
        };
        for (const bool inRecent : {false, true}) {
            Config c;
            c.passwordsInGroup = true;
            PasswordFixture f(c);
            f.t.repo->setGroupHiddenFromRecent(clipitto::PasswordKeeper::passwordsGroup(), !inRecent);
            const auto& v = f.keeper.vault();
            const qint64 grouped = f.t.repo->ingestSecret(v.seal("g"), v.match("g"), QStringLiteral("Bank"),
                                                          clipitto::PasswordKeeper::passwordsGroup()).id;
            f.popup->refresh();
            QCOMPARE(listedInRecent(f, grouped), inRecent);
            QVERIFY(f.model()->findEntry(grouped, clipitto::PasswordKeeper::passwordsGroup()).isValid()); // in the group
            QVERIFY(listedInRecent(f, f.secretId)); // a password that is in no group is listed either way
        }
    }

    void passwordRowsAreHidden()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        const QModelIndex row = f.secretRow();
        QVERIFY(row.isValid());
        QVERIFY(row.data(HistoryModel::SecretRole).toBool());
        QCOMPARE(row.data(HistoryModel::TitleRole).toString(), QStringLiteral("KeePassXC"));
        QCOMPARE(row.data(HistoryModel::PreviewRole).toString(), HistoryModel::hiddenPassword());
        QVERIFY(!row.data(Qt::ToolTipRole).isValid());
    }

    void aCopyThatLooksLikeHtmlIsShownAsTextInItsTooltip()
    {
        Fixture f;
        const QString html = QStringLiteral("<img src=\"file://host/share/x.png\">");
        const qint64 id = f.t.repo->ingest(html).id;
        // Indentation and runs of spaces are what tell two copies of code apart.
        const QString code = QStringLiteral("if (a)\n    b  =  1;");
        const qint64 codeId = f.t.repo->ingest(code).id;
        QVERIFY(f.show());
        const QModelIndex row = f.model()->findEntry(id);
        QVERIFY(row.isValid());
        const QString tip = row.data(Qt::ToolTipRole).toString();
        QVERIFY(tip.contains(QLatin1String("x.png"))); // still readable
        QVERIFY(!tip.contains(QLatin1String("<img")));

        const QModelIndex codeRow = f.model()->findEntry(codeId);
        QVERIFY(codeRow.isValid());
        QTextDocument shown;
        shown.setHtml(codeRow.data(Qt::ToolTipRole).toString());
        QCOMPARE(shown.toPlainText(), code);
    }

    void enterOnALockedPasswordAsksFirst()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        QSignalSpy activated(f.popup.get(), &PopupWindow::entryActivated);
        f.popup->view()->selectIndex(f.secretRow());
        f.enterList();

        f.answer = std::nullopt; // cancelled: nothing happens
        QTest::keyClick(f.popup->view(), Qt::Key_Return);
        QCOMPARE(f.prompts.size(), 1);
        QCOMPARE(activated.size(), 0);
        QVERIFY(f.popup->isVisible());

        f.answer = QStringLiteral("wrong");
        QTest::keyClick(f.popup->view(), Qt::Key_Return);
        QTRY_COMPARE(f.messages.size(), 1);
        QCOMPARE(activated.size(), 0);

        f.answer = QStringLiteral("master");
        QTest::keyClick(f.popup->view(), Qt::Key_Return);
        QTRY_COMPARE(activated.size(), 1);
        QVERIFY(activated.at(0).at(0).value<Entry>().secret);
        QVERIFY(f.keeper.isUnlocked());
        QVERIFY(!f.popup->isVisible());

        // Unlocked: no more questions.
        QVERIFY(f.show());
        f.popup->view()->selectIndex(f.secretRow());
        f.enterList();
        QTest::keyClick(f.popup->view(), Qt::Key_Return);
        QCOMPARE(activated.size(), 2);
        QCOMPARE(f.prompts.size(), 3);
    }

    void showPasswordRevealsForAWhile()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        f.popup->revealPassword(f.secretId);
        QTRY_COMPARE(f.secretRow().data(HistoryModel::PreviewRole).toString(), QStringLiteral("hunter2"));
        QVERIFY(f.model()->hasRevealed());
        // Locking hides it again; so does closing the popup.
        f.keeper.lock();
        QCOMPARE(f.secretRow().data(HistoryModel::PreviewRole).toString(), HistoryModel::hiddenPassword());
        f.answer = QStringLiteral("master");
        f.popup->revealPassword(f.secretId);
        QTRY_VERIFY(f.model()->hasRevealed());
        f.popup->hidePopup();
        QVERIFY(!f.model()->hasRevealed());
    }

    void movingIntoThePasswordsGroupMakesItAPasswordCopy()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        const qint64 alpha = f.t.repo->search(QStringLiteral("alpha")).front().id;
        const qint64 beta = f.t.repo->search(QStringLiteral("beta")).front().id;
        // A group called Passwords exists to pick from the menu (as after "put new passwords in the Passwords group").
        f.t.repo->setGroup(beta, QStringLiteral("Passwords"));
        const auto moveTo = [&](qint64 id, const QString& groupLabel) {
            std::unique_ptr<QMenu> menu(f.popup->createContextMenu(*f.t.repo->get(id), f.popup.get()));
            for (QAction* a : menu->actions()) {
                if (a->menu() && a->text() == QLatin1String("Group")) {
                    for (QAction* g : a->menu()->actions()) {
                        if (g->text() == groupLabel) {
                            g->trigger();
                            return true;
                        }
                    }
                }
            }
            return false;
        };
        QSignalSpy markedSpy(f.popup.get(), &PopupWindow::passwordMarked);
        QVERIFY(moveTo(alpha, QStringLiteral("Passwords")));
        QCOMPARE(markedSpy.size(), 1); // the owner can ask for a name
        QCOMPARE(markedSpy.at(0).at(0).toLongLong(), alpha);
        const auto moved = f.t.repo->get(alpha);
        QVERIFY(moved);
        QVERIFY(moved->secret); // moved and marked in one step
        QCOMPARE(moved->group, QStringLiteral("Passwords"));
        QVERIFY(f.t.repo->sealedSecret(alpha).size() > 0);

        // Another group: the copy stays plain text.
        const qint64 gamma = f.t.repo->search(QStringLiteral("gamma")).front().id;
        f.t.repo->setGroup(f.t.repo->search(QStringLiteral("bastion")).front().id, QStringLiteral("Work"));
        QVERIFY(moveTo(gamma, QStringLiteral("Work")));
        QVERIFY(!f.t.repo->get(gamma)->secret);
        QCOMPARE(f.t.repo->get(gamma)->group, QStringLiteral("Work"));

        // Without a master password it is refused and the copy stays where it was.
        Fixture plain;
        QStringList messages;
        plain.popup->setNotify([&](QWidget*, const QString& m) { messages << m; });
        const qint64 plainBeta = plain.t.repo->search(QStringLiteral("beta")).front().id;
        plain.t.repo->setGroup(plain.t.repo->search(QStringLiteral("alpha")).front().id, QStringLiteral("Passwords"));
        const qint64 plainGamma = plain.t.repo->search(QStringLiteral("gamma")).front().id;
        std::unique_ptr<QMenu> menu(plain.popup->createContextMenu(*plain.t.repo->get(plainGamma), plain.popup.get()));
        for (QAction* a : menu->actions()) {
            if (a->menu() && a->text() == QLatin1String("Group")) {
                for (QAction* g : a->menu()->actions()) {
                    if (g->text() == QLatin1String("Passwords")) {
                        g->trigger();
                    }
                }
            }
        }
        Q_UNUSED(plainBeta)
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.at(0).contains(QStringLiteral("master password")));
        QVERIFY(plain.t.repo->get(plainGamma)->group.isEmpty());
        QVERIFY(!plain.t.repo->get(plainGamma)->secret);
    }

    void contextMenuMarksAndUnmarks()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        const qint64 alpha = f.t.repo->search(QStringLiteral("alpha")).front().id;
        const auto actionNamed = [](QMenu* menu, const QString& text) {
            for (QAction* a : menu->actions()) {
                if (a->text() == text) {
                    return a;
                }
            }
            return static_cast<QAction*>(nullptr);
        };
        std::unique_ptr<QMenu> menu(f.popup->createContextMenu(*f.t.repo->get(alpha), f.popup.get()));
        QAction* mark = actionNamed(menu.get(), QStringLiteral("Mark as password"));
        QVERIFY(mark && mark->isEnabled());
        QSignalSpy markedSpy(f.popup.get(), &PopupWindow::passwordMarked);
        mark->trigger();
        QVERIFY(f.t.repo->get(alpha)->secret);
        QCOMPARE(markedSpy.size(), 1);

        menu.reset(f.popup->createContextMenu(*f.t.repo->get(alpha), f.popup.get()));
        QVERIFY(!actionNamed(menu.get(), QStringLiteral("Mark as password")));
        QVERIFY(actionNamed(menu.get(), QStringLiteral("Show password")));
        actionNamed(menu.get(), QStringLiteral("Not a password (keep as text)"))->trigger();
        QTRY_VERIFY(!f.t.repo->get(alpha)->secret);
        QCOMPARE(f.t.repo->get(alpha)->content, QStringLiteral("alpha"));

        // Without a master password the action is there but disabled.
        Fixture plain;
        std::unique_ptr<QMenu> other(plain.popup->createContextMenu(*plain.t.repo->get(alpha), plain.popup.get()));
        QAction* disabled = actionNamed(other.get(), QStringLiteral("Mark as password"));
        QVERIFY(disabled && !disabled->isEnabled());
    }

    void keywordStartsAMaskedPasswordSearch()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        auto* search = f.popup->searchBar();
        QTest::keyClicks(search, QStringLiteral("p[] "));
        QVERIFY(search->isPasswordMode());
        QTRY_COMPARE(f.model()->rowCount(), 1); // only password copies, all of them while empty
        QVERIFY(f.model()->entryAt(f.model()->index(0, 0))->secret);

        QTest::keyClicks(search, QStringLiteral("hunt"));
        QCOMPARE(search->text(), QStringLiteral("p[] ****")); // never the typed text
        QCOMPARE(search->passwordQuery(), QStringLiteral("hunt"));
        // Locked: part of a password doesn't match; Enter offers the unlock, then it does.
        QTRY_VERIFY(!f.popup->controller()->isPending());
        QCOMPARE(f.model()->rowCount(), 0);
        QVERIFY(f.popup->controller()->passwordSearchNeedsUnlock());
        QTest::keyClick(search, Qt::Key_Return);
        QTRY_COMPARE(f.model()->rowCount(), 1);
        QCOMPARE(f.prompts.size(), 1);

        // Backspace edits the hidden text, then leaves the password search.
        for (int i = 0; i < 4; ++i) {
            QTest::keyClick(search, Qt::Key_Backspace);
        }
        QCOMPARE(search->text(), QStringLiteral("p[] "));
        QTest::keyClick(search, Qt::Key_Backspace);
        QVERIFY(!search->isPasswordMode());
        QCOMPARE(search->text(), QStringLiteral("p[]"));

        // Pasted in one go (Ctrl+V): it never enters the line edit.
        search->clear();
        QGuiApplication::clipboard()->setText(QStringLiteral("p[] hunter2"));
        QSignalSpy edits(search, &QLineEdit::textChanged);
        QTest::keyClick(search, Qt::Key_V, Qt::ControlModifier);
        QVERIFY(search->isPasswordMode());
        QCOMPARE(search->passwordQuery(), QStringLiteral("hunter2"));
        for (const auto& args : edits) {
            QVERIFY(!args.at(0).toString().contains(QLatin1String("hunter2")));
        }
        search->clear();
        QVERIFY(!search->isPasswordMode());

        // Set programmatically in one go: masked right away. Closing wipes it.
        search->setText(QStringLiteral("p[] hunter2"));
        QVERIFY(search->isPasswordMode());
        QCOMPARE(search->text(), QStringLiteral("p[] *******"));
        f.popup->hidePopup();
        QVERIFY(!search->isPasswordMode());
        QVERIFY(search->passwordQuery().isEmpty());
    }

    // ---------------- "/?" help and the pw: prefix ----------------

    void slashQuestionMarkShowsTheHelpInsteadOfSearching()
    {
        Fixture f;
        QVERIFY(f.show());
        auto* search = f.popup->searchBar();
        auto* controller = f.popup->controller();
        QTest::keyClicks(search, QStringLiteral("/"));
        QTRY_VERIFY(!controller->isPending());
        const int before = controller->queriesRun();
        QTest::keyClicks(search, QStringLiteral("?"));
        QTRY_VERIFY(controller->isHelp());
        QCOMPARE(f.model()->rowCount(), 0); // no rows to select or paste
        QCOMPARE(controller->queriesRun(), before); // "/?" ran no search
        const QString help = f.popup->view()->emptyText();
        QCOMPARE(help, clipitto::searchhelp::text(QStringLiteral("p[]")));
        for (const QString& prefix : {QStringLiteral("img:"), QStringLiteral("text:"), QStringLiteral("pin:"), QStringLiteral("star:"),
                                      QStringLiteral("group:"), QStringLiteral("note:"), QStringLiteral("today:"),
                                      QStringLiteral("since:"), QStringLiteral("re:"), QStringLiteral("pw:"), QStringLiteral("p[]")}) {
            QVERIFY2(help.contains(prefix), qPrintable(prefix));
        }
        // Enter does not paste anything from an empty list.
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(controller->isHelp());

        // Editing the text brings the normal results back.
        QTest::keyClick(search, Qt::Key_Backspace); // "/"
        QTRY_VERIFY(!controller->isHelp());
        search->setText(QStringLiteral("  /?  ")); // spaces around it are ignored
        QTRY_VERIFY(controller->isHelp());
        search->setText(QStringLiteral("/? alpha"));
        QTRY_VERIFY(!controller->isHelp());
        search->setText(QStringLiteral("/?"));
        QTRY_VERIFY(controller->isHelp());
        search->clear();
        QTRY_VERIFY(!controller->isHelp());
        QCOMPARE(f.model()->rowCount(), 6);
        QVERIFY(f.popup->view()->emptyText() != help);

        // Esc closes the popup, and the help is gone when it opens again.
        search->setText(QStringLiteral("/?"));
        QTRY_VERIFY(controller->isHelp());
        QTest::keyClick(search, Qt::Key_Escape);
        QVERIFY(!f.popup->isVisible());
        QVERIFY(f.show()); // opening starts from an empty box
        QVERIFY(search->text().isEmpty());
        QTRY_VERIFY(!controller->isHelp());
        QCOMPARE(f.model()->rowCount(), 6);
    }

    void helpNeverLogsTypedText()
    {
        Fixture f;
        QVERIFY(f.show());
        g_popupLog.clear();
        const QtMessageHandler previous = qInstallMessageHandler(collectPopupLog);
        f.popup->searchBar()->setText(QStringLiteral("/?"));
        QTRY_VERIFY(f.popup->controller()->isHelp());
        f.popup->searchBar()->setText(QStringLiteral("  /?  zqTypedWord"));
        QTRY_VERIFY(!f.popup->controller()->isHelp());
        qInstallMessageHandler(previous);
        const QString all = g_popupLog.join(QLatin1Char('\n'));
        QVERIFY2(!all.contains(QStringLiteral("zqTypedWord")), qPrintable(all));
    }

    void pwAndTheKeywordSearchPasswordsIdentically_data()
    {
        QTest::addColumn<QString>("prefix");
        QTest::addColumn<QString>("left");
        QTest::newRow("keyword") << "p[] " << "p[]";
        QTest::newRow("pw:") << "pw: " << "pw:";
        QTest::newRow("PW: as typed") << "PW: " << "PW:";
    }

    void pwAndTheKeywordSearchPasswordsIdentically()
    {
        QFETCH(QString, prefix);
        QFETCH(QString, left);
        PasswordFixture f;
        QVERIFY(f.show());
        auto* search = f.popup->searchBar();
        QTest::keyClicks(search, prefix);
        QVERIFY(search->isPasswordMode());
        QTRY_COMPARE(f.model()->rowCount(), 1); // all password copies while empty
        QVERIFY(f.model()->entryAt(f.model()->index(0, 0))->secret);

        QTest::keyClicks(search, QStringLiteral("hunt"));
        QCOMPARE(search->text(), prefix + QStringLiteral("****")); // the prefix as typed, then masked
        QCOMPARE(search->passwordQuery(), QStringLiteral("hunt"));
        QTRY_VERIFY(!f.popup->controller()->isPending());
        QCOMPARE(f.model()->rowCount(), 0); // locked: part of a password does not match
        QVERIFY(f.popup->controller()->passwordSearchNeedsUnlock());
        QTest::keyClick(search, Qt::Key_Return); // unlock: now it does
        QTRY_COMPARE(f.model()->rowCount(), 1);
        QCOMPARE(f.prompts.size(), 1);

        // Backspace edits the hidden text, then leaves the mode.
        for (int i = 0; i < 4; ++i) {
            QTest::keyClick(search, Qt::Key_Backspace);
        }
        QCOMPARE(search->text(), prefix);
        QTest::keyClick(search, Qt::Key_Backspace);
        QVERIFY(!search->isPasswordMode());
        QVERIFY(search->passwordQuery().isEmpty());
        QCOMPARE(search->text(), left);

        // Pasted in one go, and wiped on hide.
        search->clear();
        QGuiApplication::clipboard()->setText(prefix + QStringLiteral("hunter2"));
        QTest::keyClick(search, Qt::Key_V, Qt::ControlModifier);
        QVERIFY(search->isPasswordMode());
        QCOMPARE(search->passwordQuery(), QStringLiteral("hunter2"));
        QCOMPARE(search->text(), prefix + QStringLiteral("*******"));
        f.popup->hidePopup();
        QVERIFY(!search->isPasswordMode());
        QVERIFY(search->passwordQuery().isEmpty());
        QCOMPARE(search->text(), left); // only the prefix is left, nothing of what was typed
        QVERIFY(!f.popup->controller()->isPasswordSearch());

        // Esc wipes it too.
        QVERIFY(f.show());
        QTest::keyClicks(search, prefix + QStringLiteral("abc"));
        QVERIFY(search->isPasswordMode());
        QTest::keyClick(search, Qt::Key_Escape);
        QVERIFY(!search->isPasswordMode());
        QVERIFY(search->passwordQuery().isEmpty());
    }

    void lockedWholePasswordMatchesWithBothPrefixes()
    {
        for (const QString& prefix : {QStringLiteral("p[] "), QStringLiteral("pw: ")}) {
            PasswordFixture f;
            QVERIFY(f.show());
            auto* search = f.popup->searchBar();
            QTest::keyClicks(search, prefix + QStringLiteral("hunter2"));
            QTRY_VERIFY(!f.popup->controller()->isPending());
            // Same as the keyword always did: the whole password is found by its keyed hash when the keyring
            // can open it, or the popup asks to unlock; either way both prefixes end in the same state.
            QVERIFY2(f.model()->rowCount() == 1 || f.popup->controller()->passwordSearchNeedsUnlock(), qPrintable(prefix));
        }
    }

    void pwWorksBesideACustomKeyword()
    {
        Config cfg;
        cfg.passwordSearchKeyword = QStringLiteral("zz>");
        PasswordFixture f(cfg);
        QVERIFY(f.show());
        auto* search = f.popup->searchBar();
        for (const QString& prefix : {QStringLiteral("zz> "), QStringLiteral("pw: ")}) {
            QTest::keyClicks(search, prefix);
            QVERIFY2(search->isPasswordMode(), qPrintable(prefix));
            QTRY_COMPARE(f.model()->rowCount(), 1);
            QTest::keyClicks(search, QStringLiteral("hunter2"));
            QCOMPARE(search->text(), prefix + QStringLiteral("*******"));
            search->clear();
            QVERIFY(!search->isPasswordMode());
        }
        // The old default is now an ordinary search word.
        QTest::keyClicks(search, QStringLiteral("p[] x"));
        QVERIFY(!search->isPasswordMode());
        QCOMPARE(search->text(), QStringLiteral("p[] x"));
        // The help lists the custom keyword and pw:.
        search->setText(QStringLiteral("/?"));
        QTRY_VERIFY(f.popup->controller()->isHelp());
        QVERIFY(f.popup->view()->emptyText().contains(QStringLiteral("zz> hunter")));
        QVERIFY(f.popup->view()->emptyText().contains(QStringLiteral("pw: hunter")));
    }

    void pwWithoutPasswordsBehavesLikeTheKeyword()
    {
        QStringList texts;
        for (const QString& prefix : {QStringLiteral("p[] "), QStringLiteral("pw: ")}) {
            Fixture f; // no master password, no keeper
            QVERIFY(f.show());
            auto* search = f.popup->searchBar();
            QTest::keyClicks(search, prefix + QStringLiteral("hunter2"));
            QVERIFY(search->isPasswordMode());
            QTRY_VERIFY(!f.popup->controller()->isPending());
            QVERIFY(f.popup->controller()->isPasswordSearch());
            QCOMPARE(f.model()->rowCount(), 0);
            QCOMPARE(search->text(), prefix + QStringLiteral("*******"));
            texts << f.popup->view()->emptyText();
            // the text typed after the prefix never reached the ordinary search
            QVERIFY(!f.popup->controller()->query().contains(QStringLiteral("hunter2")));
        }
        QCOMPARE(texts.size(), 2);
        QVERIFY(!texts.at(0).isEmpty());
        QCOMPARE(texts.at(0), texts.at(1));
    }

    void nothingTypedAfterAPasswordPrefixIsLogged()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        auto* search = f.popup->searchBar();
        g_popupLog.clear();
        const QtMessageHandler previous = qInstallMessageHandler(collectPopupLog);
        for (const QString& prefix : {QStringLiteral("pw: "), QStringLiteral("p[] ")}) {
            QTest::keyClicks(search, prefix + QStringLiteral("zqHiddenWord"));
            QTRY_VERIFY(!f.popup->controller()->isPending());
            QTest::keyClick(search, Qt::Key_Return); // the unlock prompt (injected)
            QGuiApplication::clipboard()->setText(prefix + QStringLiteral("zqPastedWord"));
            search->clear();
            QTest::keyClick(search, Qt::Key_V, Qt::ControlModifier);
            QTRY_VERIFY(!f.popup->controller()->isPending());
            search->clear();
        }
        f.popup->hidePopup();
        qInstallMessageHandler(previous);
        const QString all = g_popupLog.join(QLatin1Char('\n'));
        QVERIFY2(!all.contains(QStringLiteral("zqHiddenWord")), qPrintable(all));
        QVERIFY2(!all.contains(QStringLiteral("zqPastedWord")), qPrintable(all));
    }

    void regexAndFiltersAreUnaffectedByPw()
    {
        PasswordFixture f;
        QVERIFY(f.show());
        auto* search = f.popup->searchBar();
        search->setText(QStringLiteral("re:^al"));
        QTRY_VERIFY(!f.popup->controller()->isPending());
        QVERIFY(!search->isPasswordMode());
        QCOMPARE(f.model()->rowCount(), 1); // alpha
        search->setText(QStringLiteral("pin:"));
        QTRY_VERIFY(!f.popup->controller()->isPending());
        QCOMPARE(f.model()->rowCount(), 1); // ssh
        // "pw:" without the space is an ordinary word.
        search->setText(QStringLiteral("pw:hunter2"));
        QVERIFY(!search->isPasswordMode());
        QCOMPARE(search->text(), QStringLiteral("pw:hunter2"));
        // A password search ignores filters and re:, as the keyword always did: they are just the hidden text.
        search->setText(QStringLiteral("pw: re:^al"));
        QVERIFY(search->isPasswordMode());
        QCOMPARE(search->passwordQuery(), QStringLiteral("re:^al"));
        QTRY_VERIFY(!f.popup->controller()->isPending());
        QVERIFY(f.popup->controller()->isPasswordSearch());
        QCOMPARE(f.popup->controller()->regexState(), clipitto::ui::SearchController::RegexState::None);
    }
};

QTEST_MAIN(TestPopup)
#include "tst_popup.moc"
