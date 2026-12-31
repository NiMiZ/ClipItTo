#include "BuildInfo.h"
#include "Config.h"
#include "DebugLog.h"
#include "FakeKeyStore.h"
#include "PasswordKeeper.h"
#include "PasswordIgnore.h"
#include "SearchHelp.h"
#include "SettingsDialog.h"
#include "TestDb.h"
#include "Theme.h"
#include "AppIcon.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QGuiApplication>
#include <QSpinBox>
#include <QFile>
#include <QTemporaryDir>
#include <QListWidget>
#include <QLoggingCategory>
#include <QPlainTextEdit>
#include <QSet>
#include <QTabBar>
#include <QScopeGuard>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

Q_LOGGING_CATEGORY(lcSettingsTest, "clipitto.test.settings")

using clipitto::Config;
using clipitto::Theme;
using clipitto::ui::SettingsDialog;
using clipitto::ui::ShortcutSupport;

// The ⌘ key is Qt's "Ctrl" on a Mac but ClipItTo's "Cmd" in the config (see SettingsDialog).
#ifdef Q_OS_MACOS
#define CLIPITTO_CMD "Cmd"
#define CLIPITTO_CMD_ALT "Alt+Cmd" // canonical order: Ctrl, Alt, Shift, then Cmd
#define CLIPITTO_QT_CMD "Ctrl"
#define CLIPITTO_QT_CTRL "Meta" // ⌃, which the config calls Ctrl
#else
#define CLIPITTO_CMD "Ctrl"
#define CLIPITTO_CMD_ALT "Ctrl+Alt"
#define CLIPITTO_QT_CMD "Ctrl"
#define CLIPITTO_QT_CTRL "Ctrl"
#endif

class TestSettings : public QObject {
    Q_OBJECT

private:
    static QStringList treePaths(QTreeWidget* tree)
    {
        QStringList paths;
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            paths << (*it)->data(0, Qt::UserRole).toString();
        }
        return paths;
    }

private slots:
    void theLogWindowShowsFiltersFollowsAndCopiesTheLog()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("debug.log"));
        const auto append = [&path](const QByteArray& lines) {
            QFile file(path);
            return file.open(QIODevice::Append) && file.write(lines) == lines.size();
        };
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        QStringList copied;
        d.setLogViewer(path, [&copied](const QString& text) { copied << text; });
        d.logButton()->click();
        clipitto::ui::LogWindow* log = d.logWindow();
        QVERIFY(log && log->isVisible());
        QVERIFY(log->view()->toPlainText().isEmpty()); // no log yet: the box says how to turn it on
        QVERIFY(!log->view()->placeholderText().isEmpty());
        QVERIFY(!log->copyButton()->isEnabled());

        QVERIFY(append("info first\nwarning second\ninfo third\n"));
        QTRY_COMPARE(log->view()->toPlainText(), QStringLiteral("info first\nwarning second\ninfo third")); // by itself
        log->filterEdit()->setText(QStringLiteral("WARNING"));
        QCOMPARE(log->view()->toPlainText(), QStringLiteral("warning second"));
        log->copyButton()->click();
        QCOMPARE(copied, QStringList{QStringLiteral("warning second")}); // what is shown

        // Selected text is left alone; it goes on when the selection is gone. Ctrl+C is not the view's own copy.
        log->view()->selectAll();
        QTest::keyClick(log->view(), Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(copied.size(), 2);
        QCOMPARE(copied.last(), QStringLiteral("warning second"));
        QVERIFY(append("warning fourth\n"));
        QTest::qWait(1200);
        QCOMPARE(log->view()->toPlainText(), QStringLiteral("warning second"));
        log->view()->moveCursor(QTextCursor::End);
        QTRY_COMPARE(log->view()->toPlainText(), QStringLiteral("warning second\nwarning fourth"));

        // A long log: only the newest lines are shown.
        log->filterEdit()->clear();
        QByteArray many;
        const int count = clipitto::ui::LogWindow::kMaxLines + 10;
        for (int i = 0; i < count; ++i) {
            many += "line " + QByteArray::number(i) + '\n';
        }
        QVERIFY(append(many));
        log->refresh();
        QCOMPARE(log->view()->blockCount(), clipitto::ui::LogWindow::kMaxLines);
        QVERIFY(log->view()->toPlainText().endsWith(QStringLiteral("line %1").arg(count - 1)));
        QCOMPARE(log->summaryLabel()->text(),
                 QStringLiteral("The newest %1 of %2 lines.").arg(clipitto::ui::LogWindow::kMaxLines).arg(count + 4));

        // New lines are added under the ones shown: the place the user scrolled to sideways stays, and the filter holds.
        QVERIFY(append("a line that is much wider than the window: " + QByteArray(400, 'w') + '\n'));
        log->refresh();
        QScrollBar* sideways = log->view()->horizontalScrollBar();
        QVERIFY(sideways->maximum() > 0);
        sideways->setValue(sideways->maximum());
        const int place = sideways->value();
        QVERIFY(append("the line after\n"));
        log->refresh();
        QVERIFY(log->view()->toPlainText().endsWith(QStringLiteral("\nthe line after")));
        QCOMPARE(sideways->value(), place);
        QCOMPARE(log->view()->blockCount(), clipitto::ui::LogWindow::kMaxLines);
        log->filterEdit()->setText(QStringLiteral("after"));
        QCOMPARE(log->view()->toPlainText(), QStringLiteral("the line after"));
        QVERIFY(append("not shown\nthe day after\n"));
        log->refresh();
        QCOMPARE(log->view()->toPlainText(), QStringLiteral("the line after\nthe day after"));
        QCOMPARE(log->summaryLabel()->text(), QStringLiteral("2 of %1 lines.").arg(count + 8));

        // Another log in the file (turned off and on again, or rotated): read again, not added to the old lines.
        QFile fresh(path);
        QVERIFY(fresh.open(QIODevice::WriteOnly | QIODevice::Truncate) && fresh.write("the day after all\n") > 0);
        fresh.close();
        log->refresh();
        QCOMPARE(log->view()->toPlainText(), QStringLiteral("the day after all"));
        QCOMPARE(log->summaryLabel()->text(), QStringLiteral("1 of 1 lines."));
        // The log restarted and already longer than what was read: still another log, none of the old lines stay.
        QVERIFY(clipitto::debuglog::start(path));
        qCInfo(lcSettingsTest) << "a new run after a restart, with a line longer than all that was in the file";
        clipitto::debuglog::stop();
        log->refresh();
        QVERIFY(log->view()->toPlainText().endsWith(QStringLiteral("a new run after a restart, with a line longer than all that was in the file")));
        QCOMPARE(log->view()->blockCount(), 1);
        QVERIFY(QFile::remove(path));
        log->refresh();
        QVERIFY(log->view()->toPlainText().isEmpty());
        QVERIFY(!log->copyButton()->isEnabled());
    }

    // "Wipe everything now…" is the panic action on a button: it asks first, and does nothing on No.
    void theWipeNowButtonAsksBeforeThePanicAction()
    {
        TestDb t;
        int panics = 0;
        clipitto::ui::PasswordSupport support;
        support.panicNow = [&] { ++panics; };
        SettingsDialog d(Config{}, *t.repo, {}, {}, nullptr, support);
        QVERIFY(d.wipeNowButton());
        QVERIFY(d.wipeNowButton()->isEnabled());
        QVERIFY(d.wipeNowButton()->toolTip().contains(QLatin1String("Cannot be undone")));
        QString asked;
        bool yes = false;
        d.setConfirmPrompt([&](QWidget*, const QString& question) {
            asked = question;
            return yes;
        });
        d.wipeNowButton()->click();
        QCOMPARE(panics, 0); // No: nothing happens
        QVERIFY(asked.contains(QLatin1String("cannot be undone")));
        yes = true;
        d.wipeNowButton()->click();
        QCOMPARE(panics, 1); // Yes: at once, not on OK
        // Where the action does not exist the button is off.
        SettingsDialog none(Config{}, *t.repo, {});
        QVERIFY(!none.wipeNowButton()->isEnabled());
    }

    // The rules editors do not inflate the Settings page: each is in its own window, opened by a button, and the
    // page shows how many rules there are.
    void rulesEditorsAreInTheirOwnWindows()
    {
        TestDb t;
        Config c;
        c.passwordRules = {clipitto::PasswordRule()};
        SettingsDialog d(c, *t.repo, {});
        QVERIFY(d.rulesDialog() && d.forgetDialog() && d.pasteKeysDialog());
        QCOMPARE(d.rulesPanel()->window(), static_cast<QWidget*>(d.rulesDialog()));
        QCOMPARE(d.forgetPanel()->window(), static_cast<QWidget*>(d.forgetDialog()));
        QCOMPARE(d.pasteKeysPanel()->window(), static_cast<QWidget*>(d.pasteKeysDialog()));
        QVERIFY(!d.rulesDialog()->isVisible()); // closed until the button is pressed
        QCOMPARE(d.ruleRowCount(), 1); // the editor holds the rule,
        QVERIFY(d.rulesSummary()->text().contains(QLatin1String("1"))); // the page says "1 rule(s)",
        QCOMPARE(d.config().passwordRules.size(), 1); // and config() still reads it from the window
    }

    // Password ignore rules: own window, built-in switch, rows, validation, and the Try-it verdicts.
    void passwordIgnoreEditorInItsOwnWindowWithTryIt()
    {
        TestDb t;
        Config c;
        c.passwordIgnore = {QStringLiteral("C:\\work\\*")};
        clipitto::PasswordRule shortWithSymbol;
        shortWithSymbol.minLength = 6;
        shortWithSymbol.maxLength = 8;
        shortWithSymbol.symbols = 1;
        c.passwordRules = {shortWithSymbol};
        clipitto::PasswordKeeper keeper(*t.repo, std::make_shared<FakeKeyStore>());
        keeper.setKdfCost({64, 1});
        clipitto::ui::PasswordSupport support;
        support.keeper = &keeper;
        {
            // No master password: the editor is greyed like the other password rules.
            SettingsDialog off(c, *t.repo, ShortcutSupport{}, {}, nullptr, support);
            QVERIFY(!off.ignorePanel()->isEnabled());
            QVERIFY(!off.ignoreEditButton()->isEnabled());
        }
        bool set = false;
        keeper.setMasterPassword("master", [&set](bool ok) { set = ok; });
        QTRY_VERIFY(set);
        SettingsDialog d(c, *t.repo, ShortcutSupport{}, {}, nullptr, support);
        QVERIFY(d.ignorePanel()->isEnabled());
        QVERIFY(d.ignoreEditButton()->isEnabled());
        QVERIFY(d.ignoreDialog());
        QCOMPARE(d.ignorePanel()->window(), static_cast<QWidget*>(d.ignoreDialog()));
        QVERIFY(d.ignoreDialog() != d.rulesDialog());
        QVERIFY(!d.ignoreDialog()->isVisible());
        QVERIFY(d.ignoreBuiltinBox()->isChecked()); // on by default
        QVERIFY(d.ignoreBuiltinBox()->toolTip().contains(QLatin1String("file path")));
        QVERIFY(d.ignoreBuiltinBox()->toolTip().contains(QLatin1String("environment variable")));
        QCOMPARE(d.ignoreRowCount(), 1);
        QVERIFY(d.ignoreSummary()->text().contains(QLatin1String("1")));
        QCOMPARE(d.config().passwordIgnore, c.passwordIgnore);
        QVERIFY(d.config().passwordIgnoreBuiltin);
        QVERIFY(d.ignoreTryEdit()->inputMethodHints().testFlag(Qt::ImhSensitiveData));

        // Verdicts name the class of reason, never the text.
        const auto verdict = [&](const QString& sample) {
            d.ignoreTryEdit()->setText(sample);
            return d.ignoreTryResult()->text();
        };
        QVERIFY(verdict(QStringLiteral("%AppData%\\rig")).contains(QLatin1String("environment variable")));
        QVERIFY(verdict(QStringLiteral("%AppData%\\rig")).contains(QLatin1String("Ignored")));
        QVERIFY(!verdict(QStringLiteral("%AppData%\\rig")).contains(QLatin1String("rig")));
        QVERIFY(verdict(QStringLiteral("C:\\work\\a")).contains(QLatin1String("your rule 1")));
        QVERIFY(verdict(QStringLiteral("aB3$xY9!qLm2")).contains(QLatin1String("Not taken")));
        d.detectPasswordsBox()->setChecked(true);
        QVERIFY(verdict(QStringLiteral("aB3$xY9!qLm2")).contains(QLatin1String("generated password")));
        QVERIFY(verdict(QStringLiteral("ghp_0123456789abcdefghijklmnopqrstuvwxyzAB")).contains(QLatin1String("never ignored")));
        QVERIFY(verdict(QStringLiteral("C:\\work\\ghp_0123456789abcdefghijklmnopqrstuvwxyzAB")).contains(QLatin1String("never ignored")));
        d.ignoreBuiltinBox()->setChecked(false);
        QVERIFY(!d.config().passwordIgnoreBuiltin);
        // Without the shapes the user's own bug returns: the generated-password guess takes it.
        QVERIFY(verdict(QStringLiteral("%AppData%\\rig")).contains(QLatin1String("generated password")));
        QVERIFY(verdict(QStringLiteral("a$bcdef")).contains(QLatin1String("password rule 1"))); // 6-8, one symbol
        d.ignoreBuiltinBox()->setChecked(true);
        QVERIFY(verdict(QStringLiteral("%AppData%\\rig")).contains(QLatin1String("Ignored")));
        // Each shape can be switched off on its own (not deleted); the choice is saved by name.
        QCOMPARE(d.ignoreShapeCount(), clipitto::passwordignore::shapeNames().size());
        QVERIFY(d.config().passwordIgnoreOff.isEmpty());
        const int envBox = clipitto::passwordignore::shapeNames().indexOf(QStringLiteral("environment variable"));
        d.ignoreShapeBox(envBox)->setChecked(false);
        QCOMPARE(d.config().passwordIgnoreOff, QStringList{QStringLiteral("environment variable")});
        QVERIFY(verdict(QStringLiteral("%AppData%\\rig")).contains(QLatin1String("generated password")));
        QVERIFY(verdict(QStringLiteral("C:\\Users\\me")).contains(QLatin1String("file path")));
        d.ignoreShapeBox(envBox)->setChecked(true);
        d.ignoreTryEdit()->clear();
        QVERIFY(d.ignoreTryResult()->text().isEmpty());

        // Rows: add, validate (OK waits, the text is not saved), limit, remove.
        d.addIgnoreButton()->click();
        QCOMPARE(d.ignoreRowCount(), 2);
        d.ignoreRuleEdit(1)->setText(QStringLiteral("zq*"));
        QVERIFY(!d.ignoreErrorLabel()->isHidden());
        QVERIFY(!d.ignoreErrorLabel()->text().contains(QLatin1String("zq"))); // the message never quotes the text
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        QCOMPARE(d.config().passwordIgnore.size(), 1);
        d.ignoreRuleEdit(1)->setText(QStringLiteral("  *\\Users\\*  "));
        QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        QCOMPARE(d.config().passwordIgnore, (QStringList{QStringLiteral("C:\\work\\*"), QStringLiteral("*\\Users\\*")}));
        while (d.addIgnoreButton()->isEnabled()) {
            d.addIgnoreButton()->click();
        }
        QCOMPARE(d.ignoreRowCount(), 16);
        while (d.ignoreRowCount() > 0) {
            d.ignoreRemoveButton(0)->click();
        }
        QVERIFY(d.config().passwordIgnore.isEmpty());
        QVERIFY(d.addIgnoreButton()->isEnabled());
    }

    void thePasswordIgnoreSampleIsClearedWhenTheDialogCloses()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        d.ignoreTryEdit()->setText(QStringLiteral("some-sample"));
        d.ignoreTryEdit()->setText(QStringLiteral("%TEMP%\\x"));
        emit d.finished(0);
        QVERIFY(d.ignoreTryEdit()->text().isEmpty());
        d.ignoreTryEdit()->setText(QStringLiteral("again"));
        emit d.ignoreDialog()->finished(0);
        QVERIFY(d.ignoreTryEdit()->text().isEmpty());
    }

    // Opening Settings must not touch the keyring for a feature that is off (it can show the keyring's window).
    void openingSettingsDoesNotAskTheKeyringWhileSyncIsOff()
    {
        TestDb t;
        int asked = 0;
        clipitto::ui::SyncSupport support;
        support.available = true;
        support.hasPassphrase = [&] { ++asked; return false; };
        Config off;
        SettingsDialog d(off, *t.repo, {}, {}, nullptr, {}, {}, {}, support);
        QCOMPARE(asked, 0);
        d.syncEnabledBox()->setChecked(true); // turning it on is what first asks
        QVERIFY(asked >= 1);
    }

    // A keyring that did not answer is said as it is, not as "no passphrase is set".
    void aKeyringThatDoesNotAnswerIsNotCalledNotSet()
    {
        TestDb t;
        QString problem = QStringLiteral("it did not answer");
        clipitto::ui::SyncSupport support;
        support.available = true;
        support.hasPassphrase = [] { return false; };
        support.keyProblem = [&] { return problem; };
        support.syncNow = [&] { problem.clear(); };
        Config on;
        on.syncEnabled = true;
        SettingsDialog d(on, *t.repo, {}, {}, nullptr, {}, {}, {}, support);
        QVERIFY(d.syncPassphraseLabel()->text().contains(problem));
        d.syncFolderEdit()->setText(QStringLiteral("/somewhere"));
        QVERIFY(d.syncNowButton()->isEnabled()); // the way to ask the keyring again at once
        d.syncNowButton()->click(); // it answers now: there is no passphrase
        QCOMPARE(d.syncPassphraseLabel()->text(), QStringLiteral("Not set"));
        QVERIFY(!d.syncNowButton()->isEnabled());
    }

    // The sidebar lists the pages; General is split into three by topic, and the old tab bar is hidden.
    void sidebarListsThePagesAndFollowsThem()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        d.show();
        QVERIFY(!d.tabs()->tabBar()->isVisible());
        QCOMPARE(d.sidebar()->count(), d.tabs()->count());
        QStringList titles;
        for (int i = 0; i < d.sidebar()->count(); ++i) {
            QCOMPARE(d.sidebar()->item(i)->text(), d.tabs()->tabText(i));
            titles << d.sidebar()->item(i)->text();
        }
        QCOMPARE(titles.mid(0, 3), (QStringList{QStringLiteral("General"), QStringLiteral("History & storage"),
                                                QStringLiteral("Popup & pasting")}));
        d.sidebar()->setCurrentRow(2); // the arrow keys do this
        QCOMPARE(d.tabs()->currentIndex(), 2);
        d.tabs()->setCurrentIndex(4); // and code moves the sidebar along
        QCOMPARE(d.sidebar()->currentRow(), 4);
    }

    // The Search page lists all the "/?" help shows, and the link under the popup's shortcut opens it.
    void theSearchPageShowsEverythingTheSearchBoxUnderstands()
    {
        TestDb t;
        Config config;
        config.passwordSearchKeyword = QStringLiteral("zz");
        SettingsDialog d(config, *t.repo, {});
        d.show();
        const int search = d.pageIndex(QStringLiteral("Search"));
        QVERIFY(search > 0);
        const QWidget* page = d.tabs()->widget(search);
        QVERIFY(page->isAncestorOf(d.searchAllBox()));
        QVERIFY(page->isAncestorOf(d.closeMatchesNewestOnlyBox()));
        const auto shown = [page](const QString& text) {
            const auto labels = page->findChildren<QLabel*>();
            return std::any_of(labels.begin(), labels.end(), [&](const QLabel* l) { return l->text() == text; });
        };
        for (const auto& row : clipitto::searchhelp::rows(config.passwordSearchKeyword)) {
            QVERIFY2(shown(row.example), qPrintable(row.example));
            QVERIFY2(shown(row.meaning), qPrintable(row.meaning));
        }
        QVERIFY(shown(QStringLiteral("zz hunter")));

        auto* link = d.findChild<QLabel*>(QStringLiteral("searchShortcutsLink"));
        QVERIFY(link && d.tabs()->widget(0)->isAncestorOf(link));
        QCOMPARE(d.tabs()->currentIndex(), 0);
        emit link->linkActivated(QString());
        QCOMPARE(d.tabs()->currentIndex(), search);
        QCOMPARE(d.sidebar()->currentRow(), search);
    }

    // Each setting is on the page its topic names, and Support ClipItTo is on the first page.
    void generalSettingsAreGroupedByTopic()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        const auto pageOf = [&d](const QWidget* w) {
            for (int i = 0; i < d.tabs()->count(); ++i) {
                if (d.tabs()->widget(i)->isAncestorOf(w)) {
                    return d.tabs()->tabText(i);
                }
            }
            return QString();
        };
        QCOMPARE(pageOf(d.supportButton()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.themeBox()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.shortcutEdit()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.updateButton()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.selfTestButton()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.logButton()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.aiAccessBox()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.aiGuideButton()), QStringLiteral("General"));
        QVERIFY(!d.aiAccessBox()->isChecked()); // off unless the user turns it on
        QVERIFY(d.aiAccessBox()->toolTip().contains(QStringLiteral("Passwords stay off limits")));
        QTemporaryDir guideDir;
        const QString guidePath = guideDir.filePath(QStringLiteral("CLIPITTO.md"));
        d.setGuidePrompt([&guidePath](QWidget*) { return guidePath; });
        d.aiGuideButton()->click();
        QFile guide(guidePath);
        QVERIFY(guide.open(QIODevice::ReadOnly));
        QVERIFY(guide.readAll().contains("Passwords are off limits"));
        QCOMPARE(pageOf(d.phoneButton()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.debugLogBox()), QStringLiteral("General"));
        QCOMPARE(pageOf(d.keptBox()), QStringLiteral("History & storage"));
        QCOMPARE(pageOf(d.imagesBox()), QStringLiteral("History & storage"));
        QCOMPARE(pageOf(d.encryptBox()), QStringLiteral("History & storage"));
        QCOMPARE(pageOf(d.indexPicturesBox()), QStringLiteral("History & storage"));
        QCOMPARE(pageOf(d.positionBox()), QStringLiteral("Popup & pasting"));
        QCOMPARE(pageOf(d.copiesBox()), QStringLiteral("Popup & pasting"));
        QCOMPARE(pageOf(d.pasteKeysBox()), QStringLiteral("Popup & pasting"));
        QCOMPARE(pageOf(d.pasteBox()), QStringLiteral("Popup & pasting"));
    }

    // Where the update check is off (the Store build) its section goes, and the page keeps its other settings.
    void noEmptySectionWhereTheUpdateCheckIsOff()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        clipitto::ui::UpdateSupport support;
        support.hidden = true;
        d.setUpdates(support);
        d.show();
        QVERIFY(!d.updateButton()->isVisible());
        QVERIFY(!d.updateAutoBox()->isVisible());
        QVERIFY(d.supportButton()->isVisible());
        d.searchBox()->setText(QStringLiteral("new version"));
        for (const auto& hit : d.searchHits()) {
            QVERIFY2(hit.target != d.updateAutoBox() && hit.target != d.updateButton(), "a hidden setting was found");
        }
    }

    void searchFindsByLabelTooltipAndGroupTitleAndDimsOtherPages()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        d.show();
        const auto pagesOfHits = [&d] {
            QSet<QString> pages;
            for (const auto& hit : d.searchHits()) {
                pages.insert(hit.pageTitle);
            }
            return pages;
        };
        d.searchBox()->setText(QStringLiteral("theme")); // a label
        QVERIFY(pagesOfHits().contains(QStringLiteral("General")));
        QVERIFY(d.searchResults()->count() >= 1);
        d.searchBox()->setText(QStringLiteral("deleted")); // only in a tooltip (Copies kept in history)
        QVERIFY(pagesOfHits().contains(QStringLiteral("History & storage")));
        d.searchBox()->setText(QStringLiteral("pasting")); // a group title, and the page of that name
        QVERIFY(pagesOfHits().contains(QStringLiteral("Popup & pasting")));
        d.searchBox()->setText(QStringLiteral("support"));
        QVERIFY(pagesOfHits().contains(QStringLiteral("General")));
        // Pages without a match are dimmed, the others are not.
        const int general = d.pageIndex(QStringLiteral("General"));
        const int backup = d.pageIndex(QStringLiteral("Backup"));
        QVERIFY(d.sidebar()->item(general)->foreground() != d.sidebar()->item(backup)->foreground()
                || !pagesOfHits().contains(QStringLiteral("Backup")));
        d.searchBox()->setText(QStringLiteral("zzzzqqqq"));
        QVERIFY(d.searchHits().isEmpty());
        QCOMPARE(d.searchResults()->count(), 1); // "No setting matches"
        d.searchBox()->clear();
        QVERIFY(d.searchHits().isEmpty());
        QCOMPARE(d.searchResults()->count(), 0);
    }

    // Choosing a result opens its page and focuses the setting; Enter in the box does not close the window.
    void aResultTakesYouToTheSetting()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        d.show();
        d.searchBox()->setText(QStringLiteral("Favorites limit"));
        QVERIFY(!d.searchHits().isEmpty());
        int index = -1;
        for (int i = 0; i < d.searchHits().size(); ++i) {
            if (d.searchHits().at(i).target == d.favoritesBox()) {
                index = i;
            }
        }
        QVERIFY(index >= 0);
        d.goToHit(index);
        QTRY_COMPARE(d.tabs()->tabText(d.tabs()->currentIndex()), QStringLiteral("Popup & pasting"));
        QTRY_VERIFY(d.favoritesBox()->hasFocus());
        QVERIFY(d.favoritesBox()->isVisible());
        d.searchBox()->setFocus();
        QTest::keyClick(d.searchBox(), Qt::Key_Return);
        QVERIFY(d.isVisible());
    }

    // The outline stays on its setting when the window is resized (the settings move), and typing more does not
    // read the pages again: the search uses what it read when it started, until the box is emptied.
    void theOutlineFollowsItsSettingWhenTheWindowIsResized()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        d.resize(700, 500);
        d.show();
        d.searchBox()->setText(QStringLiteral("Favorites"));
        d.searchBox()->setText(QStringLiteral("Favorites limit"));
        int index = -1;
        for (int i = 0; i < d.searchHits().size(); ++i) {
            if (d.searchHits().at(i).target == d.favoritesBox()) {
                index = i;
            }
        }
        QVERIFY(index >= 0);
        d.goToHit(index);
        QTRY_VERIFY(d.favoritesBox()->hasFocus());
        const QWidget* page = d.favoritesBox()->parentWidget();
        while (page && page->findChild<QWidget*>(QStringLiteral("searchHighlight"), Qt::FindDirectChildrenOnly) == nullptr) {
            page = page->parentWidget();
        }
        QVERIFY(page);
        const auto outlineOnTarget = [&] {
            const QWidget* outline = page->findChild<QWidget*>(QStringLiteral("searchHighlight"), Qt::FindDirectChildrenOnly);
            const QRect target(d.favoritesBox()->mapTo(page, QPoint(0, 0)), d.favoritesBox()->size());
            return outline && outline->geometry().contains(target);
        };
        QTRY_VERIFY(outlineOnTarget());
        const int before = page->findChildren<QWidget*>(QStringLiteral("searchHighlight")).size();
        d.resize(1100, 800);
        QTRY_VERIFY(outlineOnTarget());
        QCOMPARE(page->findChildren<QWidget*>(QStringLiteral("searchHighlight")).size(), before); // moved, not added
    }

    // Esc clears the box first; the next Esc closes the dialog.
    void escapeClearsTheSearchBeforeClosing()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        d.show();
        d.searchBox()->setText(QStringLiteral("theme"));
        d.searchBox()->setFocus();
        QTest::keyClick(d.searchBox(), Qt::Key_Escape);
        QVERIFY(d.searchBox()->text().isEmpty());
        QVERIFY(d.isVisible());
        QTest::keyClick(d.searchBox(), Qt::Key_Escape);
        QVERIFY(!d.isVisible());
    }

    // Every page scrolls and the window never grows taller than the screen, so the last settings are reachable.
    void everyPageScrollsAndTheWindowFitsTheScreen()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        QVERIFY(d.tabs()->count() >= 5);
        for (int i = 0; i < d.tabs()->count(); ++i) {
            QVERIFY2(qobject_cast<QScrollArea*>(d.tabs()->widget(i)), qPrintable(d.tabs()->tabText(i)));
        }
        const QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        QVERIFY(d.height() <= screen->availableGeometry().height());
        // The Passwords page holds the Auto-forget rules; they are inside a scrolling page, not cut off.
        QWidget* passwords = nullptr;
        for (int i = 0; i < d.tabs()->count(); ++i) {
            if (d.tabs()->tabText(i) == QLatin1String("Passwords")) {
                passwords = d.tabs()->widget(i);
            }
        }
        QVERIFY(passwords);
        QVERIFY(passwords->findChild<QPushButton*>(QString(), Qt::FindChildrenRecursively) != nullptr);
    }

    void pasteAsTabChecksMovesAndResets()
    {
        TestDb t;
        Config start;
        SettingsDialog d(start, *t.repo, {});
        const auto& text = d.pasteAsEditor(false);
        const auto& picture = d.pasteAsEditor(true);
        QVERIFY(text.list && picture.list);
        QCOMPARE(text.list->count(), 21);
        QCOMPARE(picture.list->count(), 5);
        QCOMPARE(text.list->item(0)->data(Qt::UserRole).toString(), QStringLiteral("smart"));
        QVERIFY(d.config().pasteAsText.isEmpty()); // untouched: the built-in list
        QVERIFY(d.config().pasteAsPicture.isEmpty());
        QVERIFY(d.config().pasteAsOthers); // on by default
        QVERIFY(!text.up->isEnabled());

        text.list->setCurrentRow(1); // upper, after "what fits the copy"
        text.down->click();
        QCOMPARE(text.list->item(2)->data(Qt::UserRole).toString(), QStringLiteral("upper"));
        QCOMPARE(text.list->currentRow(), 2);
        text.list->item(1)->setCheckState(Qt::Unchecked); // lower
        QVERIFY(d.config().pasteAsText.startsWith(QLatin1String("smart,-lower,upper,title")));
        text.up->click();
        QVERIFY(d.config().pasteAsText.startsWith(QLatin1String("smart,upper,-lower,title")));

        picture.list->setCurrentRow(3);
        picture.up->click();
        QCOMPARE(d.config().pasteAsPicture, QStringLiteral("pic_text,pic_changed,pic_paste,pic_translate,once"));

        // The saved setting is loaded back.
        Config again = start;
        again.pasteAsText = d.config().pasteAsText;
        SettingsDialog d2(again, *t.repo, {});
        QCOMPARE(d2.pasteAsEditor(false).list->item(2)->data(Qt::UserRole).toString(), QStringLiteral("lower"));
        QCOMPARE(d2.pasteAsEditor(false).list->item(2)->checkState(), Qt::Unchecked);

        text.reset->click();
        picture.reset->click();
        QVERIFY(d.config().pasteAsText.isEmpty());
        QVERIFY(d.config().pasteAsPicture.isEmpty());
    }

    void translationTabListsAddsAndRemovesPacks()
    {
        TestDb t;
        {   // No engine in the build: no tab.
            SettingsDialog d(Config{}, *t.repo, {});
            QVERIFY(!d.packList());
        }
        QStringList installed{QStringLiteral("zh-en")};
        QString lastFile;
        clipitto::ui::TranslationSupport support;
        support.builtIn = true;
        support.packsFor = [&](const QString&) {
            QList<clipitto::ui::TranslationPackInfo> out;
            for (const QString& id : installed) {
                out.push_back({id, id.toUpper()});
            }
            return out;
        };
        support.install = [&](const QString& file, QString* error) {
            lastFile = file;
            if (file.endsWith(QLatin1String("bad.argosmodel"))) {
                *error = QStringLiteral("not a pack");
                return false;
            }
            installed << QStringLiteral("en-zh");
            return true;
        };
        support.remove = [&](const QString& id) { return installed.removeAll(id) > 0; };
        SettingsDialog d(Config{}, *t.repo, {}, {}, nullptr, {}, {}, support);
        QStringList messages;
        d.setNotify([&](QWidget*, const QString& m) { messages << m; });
        d.setConfirmPrompt([](QWidget*, const QString&) { return true; });
        QVERIFY(d.packList());
        QCOMPARE(d.packList()->count(), 1);
        QVERIFY(!d.removePackButton()->isEnabled());
        d.setPackPrompt([](QWidget*) { return QStringLiteral("/tmp/bad.argosmodel"); });
        d.addPackButton()->click();
        QCOMPARE(messages, QStringList{QStringLiteral("not a pack")});
        QCOMPARE(d.packList()->count(), 1);
        d.setPackPrompt([](QWidget*) { return QStringLiteral("/tmp/en_zh.argosmodel"); });
        d.addPackButton()->click();
        QCOMPARE(lastFile, QStringLiteral("/tmp/en_zh.argosmodel"));
        QCOMPARE(d.packList()->count(), 2);
        d.packList()->setCurrentRow(0);
        QVERIFY(d.removePackButton()->isEnabled());
        d.removePackButton()->click();
        QCOMPARE(d.packList()->count(), 1);
        QCOMPARE(installed, QStringList{QStringLiteral("en-zh")});
    }

    void themeChangesAreAnnounced()
    {
        // Static: the listener stays registered after this test (there is no unregister).
        static int calls = 0;
        calls = 0;
        clipitto::ui::onThemeApplied([] { ++calls; });
        clipitto::ui::applyTheme(Theme::Dark);
        QVERIFY(clipitto::ui::currentThemeIsDark());
        QCOMPARE(calls, 1);
        clipitto::ui::applyTheme(Theme::Light);
        QVERIFY(!clipitto::ui::currentThemeIsDark());
        QCOMPARE(calls, 2);
        // The icon's two variants differ (the tray switches between them).
        const QImage light = clipitto::ui::appIcon(false).pixmap(32, 32).toImage();
        const QImage dark = clipitto::ui::appIcon(true).pixmap(32, 32).toImage();
        QVERIFY(light != dark);
        clipitto::ui::applyTheme(Theme::System);
    }

    void lightThemeIsLightEvenOnADarkDesktop()
    {
        // Fusion's standardPalette() follows the desktop (dark there): Light must not use it.
        clipitto::ui::applyTheme(Theme::Dark);
        clipitto::ui::applyTheme(Theme::Light);
        const QPalette palette = QApplication::palette();
        QCOMPARE(palette.color(QPalette::Window), clipitto::ui::lightPalette().color(QPalette::Window));
        QCOMPARE(palette.color(QPalette::Base), clipitto::ui::lightPalette().color(QPalette::Base));
        QVERIFY(palette.color(QPalette::Window).lightness() > 200);
        QVERIFY(palette.color(QPalette::WindowText).lightness() < 80);
        clipitto::ui::applyTheme(Theme::System);
    }

    void showsAndReturnsTheConfig()
    {
        TestDb t;
        Config c;
        c.theme = Theme::Dark;
        c.recentCount = 30;
        c.previewLines = 2;
        c.hotkey = QStringLiteral("Ctrl+`");
        c.maxItemBytes = 4096; // not on the dialog: must survive untouched
        SettingsDialog d(c, *t.repo, {});
        QCOMPARE(d.themeBox()->currentData().toInt(), int(Theme::Dark));
        QCOMPARE(d.copiesBox()->value(), 30);
        QCOMPARE(d.linesBox()->value(), 2);
        QCOMPARE(d.shortcutEdit()->keySequence().toString(QKeySequence::PortableText),
                 QStringLiteral(CLIPITTO_QT_CTRL "+`")); // c.hotkey is "Ctrl+`"
        QVERIFY(d.config() == c);

        d.themeBox()->setCurrentIndex(d.themeBox()->findData(int(Theme::Light)));
        d.copiesBox()->setValue(50);
        d.linesBox()->setValue(3);
        const Config edited = d.config();
        QVERIFY(d.latestBox()->isChecked()); // a chosen copy becomes the latest by default
        d.latestBox()->setChecked(false);
        QVERIFY(!d.config().latestAfterPaste);
        QCOMPARE(d.positionBox()->count(), 7); // pointer, center, four corners, last place
        QCOMPARE(d.startFocusBox()->count(), 3); // pinned, group, unsaved
        QCOMPARE(d.startFocusBox()->currentData().toInt(), int(clipitto::StartFocus::Pinned));
        d.startFocusBox()->setCurrentIndex(d.startFocusBox()->findData(int(clipitto::StartFocus::Unsaved)));
        QVERIFY(d.config().startFocus == clipitto::StartFocus::Unsaved);
        d.positionBox()->setCurrentIndex(d.positionBox()->findData(int(clipitto::PopupPosition::BottomRight)));
        QVERIFY(d.config().popupPosition == clipitto::PopupPosition::BottomRight);
        QVERIFY(d.pasteBox()->isChecked()); // pasting is the default
        d.pasteBox()->setChecked(false);
        QVERIFY(!d.config().pasteOnEnter);
        d.favoritesBox()->setValue(15);
        QCOMPARE(d.favoritesBox()->maximum(), 20);
        QVERIFY(edited.theme == Theme::Light);
        QCOMPARE(d.config().favoritesLimit, 15);
        QCOMPARE(edited.recentCount, 50);
        QCOMPARE(edited.previewLines, 3);
        QCOMPARE(edited.maxItemBytes, 4096);
    }

    void showsTheRunningVersion()
    {
        TestDb t;
        const QString before = QCoreApplication::applicationVersion();
        QCoreApplication::setApplicationVersion(QStringLiteral("9.8.7"));
        SettingsDialog d(Config{}, *t.repo, {});
        QCOMPARE(d.versionLabel()->text(), QStringLiteral("ClipItTo 9.8.7"));
        QCoreApplication::setApplicationVersion(before);
    }

    // A local or test build says which commit it is; a release shows the version alone (the update check sees only that).
    void aBuildThatIsNotAReleaseShowsItsCommit()
    {
        TestDb t;
        const QString before = QCoreApplication::applicationVersion();
        QCoreApplication::setApplicationVersion(QStringLiteral("9.8.7"));
        qApp->setProperty(clipitto::kBuildIdProperty, QStringLiteral("1a2b3c4"));
        SettingsDialog d(Config{}, *t.repo, {});
        QCOMPARE(d.versionLabel()->text(), QStringLiteral("ClipItTo 9.8.7 (build 1a2b3c4)"));
        QCOMPARE(QCoreApplication::applicationVersion(), QStringLiteral("9.8.7"));
        qApp->setProperty(clipitto::kBuildIdProperty, QVariant());
        QCOMPARE(clipitto::versionText(), QStringLiteral("9.8.7"));
        QCoreApplication::setApplicationVersion(before);
    }

    void capturesAShortcut()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, {});
        d.shortcutEdit()->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_QuoteLeft));
        QCOMPARE(d.config().hotkey, QStringLiteral(CLIPITTO_CMD "+`"));
        QVERIFY(d.shortcutStatus()->text().contains(QStringLiteral(CLIPITTO_CMD "+`")));

        // Only the first combination counts.
        d.shortcutEdit()->setKeySequence(QKeySequence(QKeyCombination(Qt::CTRL | Qt::ALT, Qt::Key_X), QKeyCombination(Qt::Key_Y)));
        QCOMPARE(d.config().hotkey, QStringLiteral(CLIPITTO_CMD_ALT "+X"));
        QCOMPARE(d.shortcutEdit()->keySequence().count(), 1);

        // A key without modifiers is refused; the previous shortcut stays.
        d.shortcutEdit()->setKeySequence(QKeySequence(Qt::Key_A));
        QCOMPARE(d.config().hotkey, QStringLiteral(CLIPITTO_CMD_ALT "+X"));
        QVERIFY(d.shortcutStatus()->text().contains(QLatin1String("can't be used")));

        // "Default" restores the platform's default (Ctrl+Alt+V; Alt+Cmd+V on a Mac).
        for (QPushButton* b : d.findChildren<QPushButton*>()) {
            if (b->text() == QLatin1String("Default")) {
                b->click();
            }
        }
        QCOMPARE(d.config().hotkey, Config{}.hotkey);
    }

#ifdef Q_OS_WIN
    // Windows keeps most Win key presses from the box: "+ Win" adds the key, and a saved Win shortcut shows in the box.
    void theWinKeyCanBeAddedToTheShortcut()
    {
        TestDb t;
        Config c;
        c.hotkey = QStringLiteral("Shift+Win+V");
        SettingsDialog d(c, *t.repo, {});
        auto* win = d.findChild<QToolButton*>(QStringLiteral("shortcutWinKey"));
        QVERIFY(win);
        QVERIFY(win->isChecked());
        QVERIFY(!d.shortcutEdit()->keySequence().isEmpty());
        QCOMPARE(d.config().hotkey, QStringLiteral("Shift+Win+V"));

        win->setChecked(false);
        QCOMPARE(d.config().hotkey, QStringLiteral("Shift+V"));
        win->setChecked(true);
        QCOMPARE(d.config().hotkey, QStringLiteral("Shift+Win+V"));

        // With the button on, a key pressed alone gets the Win key.
        d.shortcutEdit()->setKeySequence(QKeySequence(Qt::Key_K));
        QCOMPARE(d.config().hotkey, QStringLiteral("Win+K"));
        // Taking Win away from Win+K would leave a bare key: the shortcut stays until another one is pressed, which is
        // then recorded without Win (or there would be no way back from Win+K).
        win->setChecked(false);
        QVERIFY(!win->isChecked());
        QCOMPARE(d.config().hotkey, QStringLiteral("Win+K"));
        d.shortcutEdit()->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+L")));
        QCOMPARE(d.config().hotkey, QStringLiteral("Ctrl+Alt+L"));
        QVERIFY(!win->isChecked());

        // Default does not get the Win key.
        for (QPushButton* b : d.findChildren<QPushButton*>()) {
            if (b->text() == QLatin1String("Default")) {
                b->click();
            }
        }
        QCOMPARE(d.config().hotkey, Config{}.hotkey);
        QVERIFY(!win->isChecked());
    }
#endif

#ifdef Q_OS_WIN
    // The key on the keyboard counts, not what the active layout types: V with a Hebrew layout arrives as U+05D4.
    void aShortcutCanBeRecordedWithAHebrewLayout()
    {
        TestDb t;
        Config c;
        c.hotkey = QStringLiteral("Ctrl+K");
        SettingsDialog d(c, *t.repo, {});
        const auto press = [&d](int key, Qt::KeyboardModifiers mods, quint32 vk, const QString& text) {
            QKeyEvent down(QEvent::KeyPress, key, mods, 0, vk, 0, text);
            QApplication::sendEvent(d.shortcutEdit(), &down);
            QKeyEvent up(QEvent::KeyRelease, key, mods, 0, vk, 0, text);
            QApplication::sendEvent(d.shortcutEdit(), &up);
        };
        press(0x05D4, Qt::MetaModifier | Qt::AltModifier, 'V', QString(QChar(0x05D4)));
        QTRY_COMPARE(d.config().hotkey, QStringLiteral("Alt+Win+V"));
        // Shown as the keyboard names it, never Qt's "Meta".
        auto* line = d.shortcutEdit()->findChild<QLineEdit*>();
        QVERIFY(line);
        QVERIFY2(line->text().contains(QLatin1String("Win+")), qPrintable(line->text()));
        QVERIFY2(!line->text().contains(QLatin1String("Meta")), qPrintable(line->text()));
        QVERIFY(!d.shortcutStatus()->text().contains(QLatin1String("Meta")));
    }
#endif

    // Win+V: asked first; "no" keeps the shortcut, "yes" takes it, and another one later says Windows gets it back.
    void winVIsTakenOnlyAfterAQuestion()
    {
#ifdef Q_OS_MACOS
        QSKIP("Windows only");
#endif
        TestDb t;
        Config c;
        c.hotkey = QStringLiteral("Ctrl+K");
        ShortcutSupport support;
        support.canTakeWinV = true;
        support.problem = [](const QString& shortcut) {
            return shortcut == QLatin1String("Win+V") ? QStringLiteral("Taken by Windows.") : QString();
        };
        SettingsDialog d(c, *t.repo, support);
        int asked = 0;
        bool answer = false;
        d.setConfirmPrompt([&](QWidget*, const QString& text) {
            ++asked;
            return text.contains(QLatin1String("Win+V")) && answer;
        });
        const QKeySequence winV(QStringLiteral("Meta+V"));
        d.shortcutEdit()->setKeySequence(winV);
        QTRY_COMPARE(asked, 1);
        QCOMPARE(d.config().hotkey, QStringLiteral("Ctrl+K"));
        answer = true;
        d.shortcutEdit()->setKeySequence(winV);
        QTRY_COMPARE(asked, 2);
        QCOMPARE(d.config().hotkey, QStringLiteral("Win+V"));
        QCOMPARE(d.shortcutEdit()->keySequence(), winV);
        QVERIFY(d.shortcutStatus()->text().contains(QLatin1String("sign out")));
        QVERIFY(d.shortcutStatus()->text().contains(QLatin1String("Ctrl+K"))); // what works until then
        QVERIFY(!d.shortcutStatus()->isHidden());

        // Opened again before the sign-out: the note is still there. Once Win+V works, it is gone.
        c.hotkey = QStringLiteral("Win+V");
        support.untilWinV = QStringLiteral("Ctrl+K");
        {
            SettingsDialog waiting(c, *t.repo, support);
            QVERIFY(waiting.shortcutStatus()->text().contains(QLatin1String("sign out")));
            QVERIFY(waiting.shortcutStatus()->text().contains(QLatin1String("Ctrl+K")));
            QVERIFY(!waiting.shortcutStatus()->isHidden());
        }
        support.untilWinV.clear();
        SettingsDialog later(c, *t.repo, support);
        QVERIFY(later.shortcutStatus()->text().isEmpty());
        if (auto* win = later.findChild<QToolButton*>(QStringLiteral("shortcutWinKey"))) {
            win->setChecked(false); // Windows only
        }
        later.shortcutEdit()->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+L")));
        QCOMPARE(later.config().hotkey, QStringLiteral("Ctrl+Alt+L"));
        QVERIFY(later.shortcutStatus()->text().contains(QLatin1String("Win+V back")));
    }

    // A shortcut the system won't give is refused when it is chosen, with the reason: the working one stays.
    void aTakenShortcutIsRefusedWithTheReason()
    {
        TestDb t;
        Config c;
        c.hotkey = QStringLiteral("Ctrl+K");
        ShortcutSupport support;
        QStringList asked;
        support.problem = [&asked](const QString& shortcut) {
            asked << shortcut;
            return shortcut == QLatin1String("Ctrl+Alt+J") ? QStringLiteral("Taken by a test.") : QString();
        };
        SettingsDialog d(c, *t.repo, support);
        QVERIFY(asked.isEmpty());
        d.shortcutEdit()->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+J")));
#ifndef Q_OS_MACOS // Qt swaps Ctrl and Cmd there
        QCOMPARE(d.config().hotkey, QStringLiteral("Ctrl+K"));
        QVERIFY(d.shortcutStatus()->text().contains(QLatin1String("Taken by a test.")));
        QCOMPARE(d.shortcutEdit()->keySequence(), QKeySequence(QStringLiteral("Ctrl+K")));
        d.shortcutEdit()->setKeySequence(QKeySequence(QStringLiteral("Ctrl+Alt+L")));
        QCOMPARE(d.config().hotkey, QStringLiteral("Ctrl+Alt+L"));
#endif
    }

    void shortcutCanBeReadOnly()
    {
        TestDb t;
        ShortcutSupport support;
        support.editable = false;
        support.note = QStringLiteral("Bind it yourself");
        SettingsDialog d(Config{}, *t.repo, support);
        QVERIFY(!d.shortcutEdit()->isEnabled());
        QCOMPARE(d.shortcutStatus()->text(), QStringLiteral("Bind it yourself"));
    }

    void groupsShowTheirExamplesAndLearningCanBeForgotten()
    {
        TestDb t;
        t.repo->setAutoGrouping(true);
        for (const QString& page : {QStringLiteral("os"), QStringLiteral("sys")}) {
            const auto copy = t.repo->ingest(QStringLiteral("https://docs.python.org/3/library/%1.html").arg(page));
            t.repo->setGroup(copy.id, QStringLiteral("Docs"));
        }
        t.repo->createGroup(QStringLiteral("Empty"));
        SettingsDialog d(Config{}, *t.repo, {});
        bool asked = false;
        bool answer = false;
        d.setConfirmPrompt([&](QWidget*, const QString&) {
            asked = true;
            return answer;
        });
        const auto examplesOf = [&](const QString& group) {
            for (int i = 0; i < d.groupTree()->topLevelItemCount(); ++i) {
                const auto* item = d.groupTree()->topLevelItem(i);
                if (item->data(0, Qt::UserRole).toString() == group) {
                    return item->text(2);
                }
            }
            return QStringLiteral("<none>");
        };
        QCOMPARE(examplesOf(QStringLiteral("Docs")), QStringLiteral("2"));
        QCOMPARE(examplesOf(QStringLiteral("Empty")), QString());

        d.forgetLearnedButton()->click(); // declined: nothing changes
        QVERIFY(asked);
        QCOMPARE(t.repo->autoExamples().size(), size_t(1));
        answer = true;
        d.forgetLearnedButton()->click();
        QVERIFY(t.repo->autoExamples().empty());
        QCOMPARE(examplesOf(QStringLiteral("Docs")), QString());
        QCOMPARE(t.repo->allEntries().size(), size_t(2)); // the copies stay in their group
    }

    void managesGroups()
    {
        TestDb t;
        t.repo->createGroup(QStringLiteral("Work/Servers"));
        const auto id = t.repo->ingest(QStringLiteral("x")).id;
        t.repo->setGroup(id, QStringLiteral("Work"));

        SettingsDialog d(Config{}, *t.repo, {});
        QStringList answers = {QStringLiteral("Home"), QStringLiteral("Prod"), QStringLiteral("Jobs")};
        d.setTextPrompt([&](QWidget*, const QString&, const QString&, const QString&) {
            return std::optional<QString>(answers.takeFirst());
        });
        d.setConfirmPrompt([](QWidget*, const QString&) { return true; });
        QCOMPARE(treePaths(d.groupTree()), (QStringList{QStringLiteral("Work"), QStringLiteral("Work/Servers")}));
        QVERIFY(!d.groupsChanged());

        d.newGroup();
        QCOMPARE(d.selectedGroup(), QStringLiteral("Home"));
        d.selectGroup(QStringLiteral("Work/Servers"));
        d.newSubGroup();
        QCOMPARE(d.selectedGroup(), QStringLiteral("Work/Servers/Prod"));
        d.selectGroup(QStringLiteral("Work"));
        d.renameSelectedGroup();
        QCOMPARE(t.repo->get(id)->group, QStringLiteral("Jobs"));
        QCOMPARE(treePaths(d.groupTree()), (QStringList{QStringLiteral("Home"), QStringLiteral("Jobs"),
                                                        QStringLiteral("Jobs/Servers"), QStringLiteral("Jobs/Servers/Prod")}));
        d.selectGroup(QStringLiteral("Jobs/Servers"));
        d.deleteSelectedGroup();
        QCOMPARE(t.repo->groups(), (QStringList{QStringLiteral("Home"), QStringLiteral("Jobs")}));
        QVERIFY(d.groupsChanged());
    }

    void groupsTabSelectsTheFirstGroupAndOnlyOffersClose()
    {
        TestDb t;
        t.repo->createGroup(QStringLiteral("Alpha"));
        t.repo->createGroup(QStringLiteral("Beta"));
        SettingsDialog d(Config{}, *t.repo, {});
        QCOMPARE(d.selectedGroup(), QStringLiteral("Alpha")); // no frame-without-selection
        auto* ok = d.buttons()->button(QDialogButtonBox::Ok);
        auto* cancel = d.buttons()->button(QDialogButtonBox::Cancel);
        auto* close = d.buttons()->button(QDialogButtonBox::Close);
        d.show();
        QVERIFY(ok->isVisible() && cancel->isVisible() && !close->isVisible());
        d.tabs()->setCurrentIndex(d.pageIndex(QStringLiteral("Groups")));
        QVERIFY(!ok->isVisible() && !cancel->isVisible() && close->isVisible());
        close->click();
        QCOMPARE(d.result(), int(QDialog::Accepted));
    }

    void positionAndEncryption()
    {
        TestDb t;
        Config c;
        c.popupPosition = clipitto::PopupPosition::Center;
        c.encryptHistory = true;
        SettingsDialog available(c, *t.repo, {}, {true, {}, false, {}});
        QCOMPARE(available.positionBox()->currentData().toInt(), int(clipitto::PopupPosition::Center));
        QVERIFY(available.encryptBox()->isEnabled() && available.encryptBox()->isChecked());
        available.encryptBox()->setChecked(false);
        available.positionBox()->setCurrentIndex(0);
        QVERIFY(!available.config().encryptHistory);
        QVERIFY(available.config().popupPosition == clipitto::PopupPosition::Cursor);

        // Asked for but not encrypted (yet): said plainly in the window.
        QVERIFY(!available.encryptionStatus()->isHidden());
        QVERIFY(available.encryptionStatus()->text().contains(QLatin1String("Currently NOT encrypted")));

        // On and working: no note in the window; the explanation is behind the (i).
        SettingsDialog working(c, *t.repo, {}, {true, {}, true, {}});
        QVERIFY(working.encryptionStatus()->isHidden());
        QVERIFY(working.encryptionInfo()->toolTip().contains(QLatin1String("ChaCha20")));

        // Unavailable: a short visible note; the technical reason is behind the (i).
        SettingsDialog unavailable(Config{}, *t.repo, {}, {false, QStringLiteral("no keyring here"), false, {}});
        QVERIFY(!unavailable.encryptBox()->isEnabled());
        QVERIFY(!unavailable.encryptionStatus()->isHidden());
        QCOMPARE(unavailable.encryptionStatus()->text(), QStringLiteral("Not available on this system."));
        QVERIFY(unavailable.encryptionInfo()->toolTip().contains(QLatin1String("no keyring here")));
    }

    void longNotesAreBehindInfoButtonsAndTheWindowFits()
    {
        TestDb t;
        ShortcutSupport support{true, QStringLiteral("Saved as the GNOME keyboard shortcut for ClipItTo.")};
        SettingsDialog d(Config{}, *t.repo, support, {true, {}, false, {}});
        // Editable shortcut: its note is behind the (i), nothing under the field until edited.
        QVERIFY(d.shortcutInfo()->toolTip().contains(QLatin1String("GNOME keyboard shortcut")));
        QVERIFY(d.shortcutStatus()->isHidden());
        d.shortcutEdit()->setKeySequence(QKeySequence(QStringLiteral("Ctrl+`")));
        QVERIFY(!d.shortcutStatus()->isHidden()); // feedback on the new shortcut is shown

        // Every row fits: the dialog is at least as large as its contents need.
        QVERIFY(d.height() >= d.sizeHint().height());
        QVERIFY(d.width() >= d.minimumSizeHint().width());
    }

    void historySizeIsASetting()
    {
        TestDb t;
        Config c;
        c.maxHistory = 5000;
        SettingsDialog d(c, *t.repo, {});
        QCOMPARE(d.keptBox()->value(), 5000);
        QCOMPARE(d.keptBox()->minimum(), 10);
        QCOMPARE(d.keptBox()->maximum(), 1'000'000);
        QCOMPARE(d.copiesBox()->maximum(), 500);
        d.keptBox()->setValue(250);
        QCOMPARE(d.config().maxHistory, 250);

        // Pictures have their own limit; 0 turns them off.
        QCOMPARE(d.imagesBox()->value(), 100);
        QCOMPARE(d.imagesBox()->minimum(), 0);
        d.imagesBox()->setValue(0);
        QCOMPARE(d.imagesBox()->text(), QStringLiteral("Don't record pictures"));
        QCOMPARE(d.config().maxImages, 0);
    }

    void requestedButInactiveEncryptionIsStatedPlainly()
    {
        TestDb t;
        Config c;
        c.encryptHistory = true;
        clipitto::ui::EncryptionSupport s{false, QStringLiteral("no keyring"), false, QStringLiteral("no keyring")};
        SettingsDialog d(c, *t.repo, {}, s);
        bool warned = false;
        for (QLabel* l : d.findChildren<QLabel*>()) {
            warned = warned || l->text().contains(QLatin1String("Currently NOT encrypted"));
        }
        QVERIFY(warned);
    }

    void groupErrorsAreReported()
    {
        TestDb t;
        t.repo->createGroup(QStringLiteral("A"));
        t.repo->createGroup(QStringLiteral("B"));
        SettingsDialog d(Config{}, *t.repo, {});
        d.setTextPrompt([](QWidget*, const QString&, const QString&, const QString&) {
            return std::optional<QString>(QStringLiteral("B"));
        });
        QString reported;
        d.setNotify([&](QWidget*, const QString& message) { reported = message; });
        d.selectGroup(QStringLiteral("A"));
        d.renameSelectedGroup();
        QVERIFY(reported.contains(QLatin1String("already exists")));
        QVERIFY(!d.groupsChanged());
    }

    void passwordsTabSetsChangesAndRemovesTheMasterPassword()
    {
        TestDb t;
        auto keys = std::make_shared<FakeKeyStore>();
        clipitto::PasswordKeeper keeper(*t.repo, keys);
        keeper.setKdfCost({64, 1});
        clipitto::ui::PasswordSupport support;
        support.keeper = &keeper;
        support.helloReason = QStringLiteral("not here");
        SettingsDialog d(Config{}, *t.repo, ShortcutSupport{}, {}, nullptr, support);
        QStringList messages;
        d.setNotify([&](QWidget*, const QString& m) { messages << m; });
        d.setInform([&](QWidget*, const QString& m) { messages << m; });
        std::optional<clipitto::ui::MasterPasswordAnswer> answer;
        bool askedForCurrent = false;
        d.setMasterPasswordPrompt([&](QWidget*, bool change) {
            askedForCurrent = change;
            return answer;
        });

        QCOMPARE(d.tabs()->count(), 9); // General, History & storage, Popup & pasting, Search, Groups, Passwords, Backup, Sync, Paste as
        QCOMPARE(d.setMasterButton()->text(), QStringLiteral("Set…"));
        QVERIFY(!d.removeMasterButton()->isEnabled());
        QVERIFY(!d.keepPasswordsBox()->isEnabled()); // nothing to keep them with yet
        QVERIFY(!d.helloBox()->isEnabled()); // not on this platform
        QCOMPARE(d.keywordEdit()->text(), QStringLiteral("p[]"));

        answer = std::nullopt;
        d.setMasterButton()->click(); // cancelled
        QVERIFY(!keeper.isSetUp());

        answer = clipitto::ui::MasterPasswordAnswer{QString(), QStringLiteral("first master")};
        d.setMasterButton()->click();
        QVERIFY(!askedForCurrent);
        QTRY_VERIFY(keeper.isSetUp());
        QTRY_COMPARE(d.setMasterButton()->text(), QStringLiteral("Change…"));
        QVERIFY(d.removeMasterButton()->isEnabled());
        QVERIFY(d.keepPasswordsBox()->isEnabled());
        QCOMPARE(messages.size(), 1);

        answer = clipitto::ui::MasterPasswordAnswer{QStringLiteral("not it"), QStringLiteral("second master")};
        d.setMasterButton()->click();
        QVERIFY(askedForCurrent);
        QTRY_COMPARE(messages.size(), 2);
        QVERIFY(messages.last().contains(QLatin1String("not right")));
        answer = clipitto::ui::MasterPasswordAnswer{QStringLiteral("first master"), QStringLiteral("second master")};
        d.setMasterButton()->click();
        QTRY_COMPARE(messages.size(), 3);
        bool unlocked = false;
        keeper.unlock("second master", [&unlocked](bool ok) { unlocked = ok; });
        QTRY_VERIFY(unlocked);

        bool confirm = false;
        d.setConfirmPrompt([&](QWidget*, const QString&) { return confirm; });
        d.removeMasterButton()->click();
        QVERIFY(keeper.isSetUp());
        confirm = true;
        d.removeMasterButton()->click();
        QVERIFY(!keeper.isSetUp());
        QCOMPARE(d.setMasterButton()->text(), QStringLiteral("Set…"));
    }

    void startupCheckboxAppliesAtOnceAndRevertsOnFailure()
    {
        TestDb t;
        {
            SettingsDialog d(Config{}, *t.repo, {}); // not offered here (not macOS): no checkbox
            QVERIFY(!d.startupBox()->isVisibleTo(&d) || d.startupBox()->isHidden());
        }
        bool on = false;
        bool fail = false;
        clipitto::ui::StartupSupport support;
        support.available = true;
        support.enabled = false;
        support.set = [&](bool want, QString* error) {
            if (fail) {
                *error = QStringLiteral("disk full");
                return false;
            }
            on = want;
            return true;
        };
        SettingsDialog d(Config{}, *t.repo, {}, {}, nullptr, {}, support);
        QStringList messages;
        d.setNotify([&](QWidget*, const QString& m) { messages << m; });
        QVERIFY(!d.startupBox()->isChecked());

        d.startupBox()->setChecked(true);
        QVERIFY(on); // applied at once, not on OK
        QVERIFY(d.startupBox()->isChecked());
        d.startupBox()->setChecked(false);
        QVERIFY(!on);

        fail = true;
        d.startupBox()->setChecked(true);
        QVERIFY(!d.startupBox()->isChecked()); // shows what is true again
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.at(0).contains(QLatin1String("disk full")));
        QVERIFY(d.config() == Config{}); // nothing of it is in the config

        // Already on when the dialog opens.
        support.enabled = true;
        SettingsDialog again(Config{}, *t.repo, {}, {}, nullptr, {}, support);
        QVERIFY(again.startupBox()->isChecked());
    }

    void showInRecentFollowsThePasswordsGroupOption()
    {
        TestDb t;
        clipitto::PasswordKeeper keeper(*t.repo, std::make_shared<FakeKeyStore>());
        keeper.setKdfCost({64, 1});
        clipitto::ui::PasswordSupport support;
        support.keeper = &keeper;
        {
            // No master password: the password settings are all greyed.
            SettingsDialog d(Config{}, *t.repo, ShortcutSupport{}, {}, nullptr, support);
            QVERIFY(!d.passwordsInGroupBox()->isEnabled());
            QVERIFY(!d.passwordsInRecentBox()->isEnabled());
            QVERIFY(!d.askNoteBox()->isEnabled());
        }
        bool set = false;
        keeper.setMasterPassword("master", [&set](bool ok) { set = ok; });
        QTRY_VERIFY(set);

        SettingsDialog d(Config{}, *t.repo, ShortcutSupport{}, {}, nullptr, support);
        // "Also show them in Recent" is only for passwords put in the group: greyed until then.
        QVERIFY(d.passwordsInGroupBox()->isEnabled());
        QVERIFY(d.passwordsInGroupBox()->isChecked());
        QVERIFY(d.passwordsInRecentBox()->isEnabled());
        QVERIFY(!d.passwordsInRecentBox()->isChecked()); // the default: kept out of Recent
        QVERIFY2(d.passwordsInRecentBox()->toolTip().contains(QLatin1String("asterisks")),
                 qPrintable(d.passwordsInRecentBox()->toolTip()));
        QVERIFY(d.config().passwordsInGroup);
        d.passwordsInRecentBox()->setChecked(true);
        // The Recent choice is a rule of the Passwords group: saved when the dialog is accepted.
        QVERIFY(!t.repo->groupHiddenFromRecent(clipitto::PasswordKeeper::passwordsGroup()));
        d.accept();
        QVERIFY(!t.repo->groupHiddenFromRecent(clipitto::PasswordKeeper::passwordsGroup()));
        d.passwordsInRecentBox()->setChecked(false);
        d.accept();
        QVERIFY(t.repo->groupHiddenFromRecent(clipitto::PasswordKeeper::passwordsGroup()));
        d.passwordsInGroupBox()->setChecked(false);
        QVERIFY(!d.passwordsInRecentBox()->isEnabled());

        // Ask for a name: its own switch, on by default.
        QVERIFY(d.askNoteBox()->isEnabled());
        QVERIFY(d.askNoteBox()->isChecked());
        QVERIFY(d.askNoteBox()->toolTip().contains(QLatin1String("name")));
        QVERIFY(d.config().passwordAskNote);
        QVERIFY(d.ocrLanguagesEdit()->text().isEmpty());
        QVERIFY(d.indexPicturesBox()->isChecked() && d.config().indexPictures); // on by default
        d.indexPicturesBox()->setChecked(false);
        QVERIFY(!d.config().indexPictures);
        QVERIFY(d.keepFormattingBox()->isChecked() && d.config().keepFormatting); // on by default
        d.keepFormattingBox()->setChecked(false);
        QVERIFY(!d.config().keepFormatting);
        QVERIFY(!d.autoGroupBox()->isChecked() && !d.config().autoGroup); // off by default
        d.autoGroupBox()->setChecked(true);
        QVERIFY(d.config().autoGroup);
        QVERIFY(!d.debugLogBox()->isChecked() && !d.config().debugLog); // off by default
        QVERIFY(d.debugLogBox()->toolTip().contains(QLatin1String("debug.log")));
        d.debugLogBox()->setChecked(true);
        QVERIFY(d.config().debugLog);
        d.ocrLanguagesEdit()->setText(QStringLiteral(" en, he "));
        QCOMPARE(d.config().ocrLanguages, QStringLiteral("en, he"));
        // Keyboard layouts for Paste as…: unchanged keeps the setting; ticking writes the list.
        QVERIFY(d.layoutBox(QStringLiteral("he")) && d.layoutBox(QStringLiteral("ru")) && d.layoutBox(QStringLiteral("el")));
        QVERIFY(!d.layoutBox(QStringLiteral("xx")));
        d.layoutBox(QStringLiteral("he"))->setChecked(true);
        d.layoutBox(QStringLiteral("ru"))->setChecked(true);
        QCOMPARE(d.config().keyboardLayouts, QStringLiteral("he, ru"));
        d.layoutBox(QStringLiteral("he"))->setChecked(false);
        d.layoutBox(QStringLiteral("ru"))->setChecked(false);
        QVERIFY(d.config().keyboardLayouts.isEmpty()); // back to what it was: the system language's (none here)
        QVERIFY(d.detectSecretsBox()->isEnabled());
        QVERIFY(d.config().detectSecrets);
        d.detectSecretsBox()->setChecked(false);
        QVERIFY(!d.config().detectSecrets);
        QVERIFY(d.detectPasswordsBox()->isEnabled());
        QVERIFY(!d.config().detectPasswords); // off by default
        d.detectPasswordsBox()->setChecked(true);
        QVERIFY(d.config().detectPasswords);
        // Own rules: add, edit, try, validate, remove (the panel follows the same enabling as detect_passwords).
        QVERIFY(d.rulesPanel()->isEnabled());
        QCOMPARE(d.ruleRowCount(), 0);
        QVERIFY(d.config().passwordRules.isEmpty());
        d.addRuleButton()->click();
        QCOMPARE(d.ruleRowCount(), 1);
        {
            const auto spins = d.ruleSpinBoxes(0); // min, max, lower, upper, digits, symbols
            spins.at(0)->setValue(6);
            spins.at(1)->setValue(12);
            spins.at(4)->setValue(2);
            d.ruleEndBox(0)->setChecked(true);
            const auto rules = d.config().passwordRules;
            QCOMPARE(rules.size(), 1);
            QCOMPARE(rules.at(0).digits, 2);
            QVERIFY(rules.at(0).digitsAtEnd);
            d.ruleTryEdit()->setText(QStringLiteral("abcd12"));
            QVERIFY(d.ruleTryResult()->text().contains(QLatin1String("rule 1")));
            QVERIFY(!d.ruleTryResult()->isHidden());
            d.ruleTryEdit()->setText(QStringLiteral("abcd1x"));
            QVERIFY(d.ruleTryResult()->text().contains(QLatin1String("Not kept")));
            d.ruleTryEdit()->clear();
            // Invalid: the shortest above the longest. Not saved, OK disabled, message shown.
            spins.at(0)->setValue(20);
            QVERIFY(!d.ruleErrorLabel()->isHidden());
            QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
            QVERIFY(d.config().passwordRules.isEmpty());
            spins.at(0)->setValue(6);
            QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        }
        for (int i = 1; i < 5; ++i) {
            d.addRuleButton()->click();
        }
        QCOMPARE(d.ruleRowCount(), 5);
        QVERIFY(!d.addRuleButton()->isEnabled()); // up to five
        d.ruleRemoveButton(4)->click();
        QCOMPARE(d.ruleRowCount(), 4);
        QVERIFY(d.addRuleButton()->isEnabled());
        while (d.ruleRowCount() > 0) {
            d.ruleRemoveButton(0)->click();
        }
        QVERIFY(d.config().passwordRules.isEmpty());
        QVERIFY(d.passwordsPerNoteBox()->isEnabled());
        QVERIFY(d.config().passwordsPerNote);
        d.passwordsPerNoteBox()->setChecked(false);
        QVERIFY(!d.config().passwordsPerNote);
        QVERIFY(!d.config().ignoreCase);
        d.ignoreCaseBox()->setChecked(true);
        QVERIFY(d.config().ignoreCase);

        // Loaded from the config.
        Config saved;
        saved.passwordsInGroup = true;
        saved.passwordAskNote = true;
        SettingsDialog again(saved, *t.repo, ShortcutSupport{}, {}, nullptr, support);
        QVERIFY(again.passwordsInGroupBox()->isChecked());
        QVERIFY(again.passwordsInRecentBox()->isEnabled());
        QVERIFY(!again.passwordsInRecentBox()->isChecked()); // the group's rule, from the history
        QVERIFY(again.askNoteBox()->isChecked());
    }

    // Qt writes Ctrl as Cmd (and the modifiers in another order) on macOS: compare the keys, not the text.
    static QStringList shortcutKeys(const QString& text)
    {
        QStringList keys = text.toLower().replace(QLatin1String("cmd"), QLatin1String("ctrl")).replace(QLatin1String("meta"), QLatin1String("ctrl")).split(QLatin1Char('+'));
        keys.sort();
        return keys;
    }

    void thePanicKeyIsOffByDefaultAndItsShortcutNeedsTheBox()
    {
        TestDb t;
        SettingsDialog d(Config{}, *t.repo, ShortcutSupport{});
        QVERIFY(!d.panicKeyBox()->isChecked());
        QVERIFY(!d.panicShortcutEdit()->isEnabled()); // nothing to set while it is off
        QVERIFY(d.panicKeyBox()->toolTip().contains(QLatin1String("WITHOUT asking")));
        QVERIFY(!d.config().panicKey);
        QVERIFY(d.config().panicHotkey.isEmpty());
        d.panicKeyBox()->setChecked(true);
        QVERIFY(d.panicShortcutEdit()->isEnabled());
        QVERIFY(d.panicShortcutStatus()->isVisibleTo(&d) || !d.panicShortcutStatus()->text().isEmpty()); // "no shortcut set"
        d.panicShortcutEdit()->setKeySequence(QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_F12));
        QCOMPARE(shortcutKeys(d.config().panicHotkey), shortcutKeys(QStringLiteral("Ctrl+Alt+Shift+F12")));
        QVERIFY(d.config().panicKey);
        // The popup's own shortcut is refused, and the old one kept.
        d.panicShortcutEdit()->setKeySequence(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V));
        QCOMPARE(shortcutKeys(d.config().panicHotkey), shortcutKeys(QStringLiteral("Ctrl+Alt+Shift+F12")));
        QVERIFY(d.panicShortcutStatus()->text().contains(QLatin1String("already opens the popup")));
        // And the other way round.
        d.shortcutEdit()->setKeySequence(QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_F12));
        QCOMPARE(d.config().hotkey, Config{}.hotkey);
    }

    void aSessionThatCannotSetShortcutsTellsToBindTheCommand()
    {
        TestDb t;
        ShortcutSupport support;
        support.editable = false;
        SettingsDialog d(Config{}, *t.repo, support);
        d.panicKeyBox()->setChecked(true);
        QVERIFY(!d.panicShortcutEdit()->isEnabled());
        QVERIFY(d.panicShortcutStatus()->text().contains(QLatin1String("clipitto --panic")));
    }

    void passwordSettingsAreReturned()
    {
        TestDb t;
        clipitto::PasswordKeeper keeper(*t.repo, std::make_shared<FakeKeyStore>());
        keeper.setKdfCost({64, 1});
        bool set = false;
        keeper.setMasterPassword("master", [&set](bool ok) { set = ok; });
        QTRY_VERIFY(set);
        clipitto::ui::PasswordSupport support;
        support.keeper = &keeper;
        SettingsDialog d(Config{}, *t.repo, ShortcutSupport{}, {}, nullptr, support);
        QVERIFY(d.keepPasswordsBox()->isChecked());
        QVERIFY(d.passwordsInGroupBox()->isChecked()); // on by default
        d.keepPasswordsBox()->setChecked(false);
        d.passwordsInGroupBox()->setChecked(true);
        QCOMPARE(d.unlockMinutesBox()->maximum(), 15);
        d.unlockMinutesBox()->setValue(12);
        QCOMPARE(d.clearSecondsBox()->value(), 2);
        d.clearSecondsBox()->setValue(0);
        QCOMPARE(d.pasteOnceClearSecondsBox()->value(), 2);
        QCOMPARE(d.pasteOnceClearSecondsBox()->maximum(), 60);
        d.pasteOnceClearSecondsBox()->setValue(0);
        d.keywordEdit()->setText(QStringLiteral("pw:"));
        Config c = d.config();
        QCOMPARE(c.pasteOnceClearSeconds, 0);
        QVERIFY(!c.keepPasswords);
        QVERIFY(c.passwordsInGroup);
        QCOMPARE(c.passwordUnlockMinutes, 12);
        QCOMPARE(c.passwordClearSeconds, 0);
        QCOMPARE(c.passwordSearchKeyword, QStringLiteral("pw:"));
        QVERIFY(!c.windowsHello);
        d.keywordEdit()->setText(QString()); // not acceptable: the keyword stays
        QCOMPARE(d.config().passwordSearchKeyword, QStringLiteral("p[]"));
    }

    void pasteKeysEditorAddsEditsAndRemovesRules()
    {
        using clipitto::PasteKeyRule;
        using clipitto::PasteKeys;
        TestDb t;
        Config start;
        start.pasteKeysApps = {{QStringLiteral("WindowsTerminal.exe"), PasteKeys::CtrlShiftV},
                               {QStringLiteral("notepad"), PasteKeys::ShiftInsert}};
        {
            SettingsDialog d(start, *t.repo, {});
            QVERIFY(d.pasteKeysPerAppBox()->isChecked());
            QCOMPARE(d.pasteKeysRowCount(), 2);
            QCOMPARE(d.pasteKeysPatternEdit(0)->text(), QStringLiteral("WindowsTerminal.exe"));
            QCOMPARE(d.pasteKeysChordBox(1)->currentText(), QStringLiteral("shift+insert"));
            QVERIFY(d.config() == start); // untouched: the same on the way out
        }

        {
            Config global;
            global.pasteKeys = PasteKeys::CtrlShiftV;
            SettingsDialog g(global, *t.repo, {});
            QVERIFY(PasteKeys(g.pasteKeysBox()->currentData().toInt()) == PasteKeys::CtrlShiftV);
            QVERIFY(g.config() == global);
            g.pasteKeysBox()->setCurrentIndex(g.pasteKeysBox()->findData(int(PasteKeys::ShiftInsert)));
            QVERIFY(g.config().pasteKeys == PasteKeys::ShiftInsert);
            QVERIFY(PasteKeys(SettingsDialog(Config{}, *t.repo, {}).pasteKeysBox()->currentData().toInt()) == PasteKeys::CtrlV);
        }
        SettingsDialog d(Config{}, *t.repo, {});
        QCOMPARE(d.pasteKeysRowCount(), 0); // the built-in terminals only
        QVERIFY(d.config().pasteKeysApps.isEmpty());
        QVERIFY(d.pasteKeysPanel()->isEnabled());
        d.pasteKeysPerAppBox()->setChecked(false);
        QVERIFY(!d.pasteKeysPanel()->isEnabled()); // the rules wait for the switch
        QVERIFY(!d.config().pasteKeysPerApp);
        d.pasteKeysPerAppBox()->setChecked(true);

        // A new row has no program yet: that is an error and blocks OK, with the reason shown.
        d.addPasteKeysButton()->click();
        QCOMPARE(d.pasteKeysRowCount(), 1);
        QVERIFY(!d.pasteKeysErrorLabel()->isHidden());
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        QVERIFY(d.config().pasteKeysApps.isEmpty()); // an invalid row is never saved
        d.pasteKeysPatternEdit(0)->setText(QStringLiteral("a=b"));
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.pasteKeysPatternEdit(0)->setText(QStringLiteral("  XTerm "));
        QVERIFY(d.pasteKeysErrorLabel()->isHidden());
        QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.pasteKeysChordBox(0)->setCurrentIndex(d.pasteKeysChordBox(0)->findData(int(PasteKeys::ShiftInsert)));
        QCOMPARE(d.config().pasteKeysApps.size(), 1);
        QCOMPARE(d.config().pasteKeysApps.front().pattern, QStringLiteral("XTerm")); // trimmed
        QVERIFY(d.config().pasteKeysApps.front().keys == PasteKeys::ShiftInsert);

        // Up to sixteen; Add is off at the limit; removing frees it again.
        while (d.pasteKeysRowCount() < clipitto::pastekeys::kMaxRules) {
            d.addPasteKeysButton()->click();
            d.pasteKeysPatternEdit(d.pasteKeysRowCount() - 1)->setText(QStringLiteral("app%1").arg(d.pasteKeysRowCount()));
        }
        QVERIFY(!d.addPasteKeysButton()->isEnabled());
        d.addPasteKeysButton()->click(); // disabled: nothing
        QCOMPARE(d.pasteKeysRowCount(), clipitto::pastekeys::kMaxRules);
        QCOMPARE(d.config().pasteKeysApps.size(), clipitto::pastekeys::kMaxRules);
        d.pasteKeysRemoveButton(3)->click();
        QVERIFY(d.addPasteKeysButton()->isEnabled());
        while (d.pasteKeysRowCount() > 0) {
            d.pasteKeysRemoveButton(0)->click();
        }
        QVERIFY(d.config().pasteKeysApps.isEmpty());
        QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());

        // The three rule editors share the OK button: it stays off until every error is fixed.
        d.addPasteKeysButton()->click(); // empty program
        d.addForgetButton()->click();
        d.forgetTypeBox(0)->setCurrentIndex(d.forgetTypeBox(0)->findData(int(clipitto::AutoForgetRule::Type::Contains)));
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.forgetRemoveButton(0)->click();
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled()); // the program is still empty
        d.pasteKeysRemoveButton(0)->click();
        QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
    }

    void programRulesEditorAddsEditsAndRemovesRules()
    {
        using clipitto::AppRule;
        TestDb t;
        Config start;
        start.appRules = {{AppRule::Action::Forget, 25, QStringLiteral("Slack")}};
        SettingsDialog d(start, *t.repo, ShortcutSupport{});
        QVERIFY(d.config().appRules == start.appRules); // untouched: the same on the way out
        QVERIFY(!d.appRuleMinutesBox(0)->isHidden());
        d.addAppRuleButton()->click();
        QVERIFY(!d.appRulesErrorLabel()->isHidden()); // no name yet
        QCOMPARE(d.config().appRules.size(), 1); // and not saved
        d.appRuleNameEdit(1)->setText(QStringLiteral("  My   Vault "));
        QVERIFY(d.appRulesErrorLabel()->isHidden());
        QVERIFY(d.appRuleMinutesBox(1)->isHidden());
        d.appRuleActionBox(1)->setCurrentIndex(d.appRuleActionBox(1)->findData(int(AppRule::Action::Password)));
        QCOMPARE(clipitto::apprules::format(d.config().appRules.at(1)), QStringLiteral("password \"My Vault\""));
        d.appRuleRemoveButton(0)->click();
        QCOMPARE(d.appRuleCount(), 1);
        QCOMPARE(d.config().appRules.front().app, QStringLiteral("My Vault"));
    }

    void autoForgetEditorAddsEditsAndRemovesRules()
    {
        using clipitto::AutoForgetRule;
        TestDb t;
        // Rules from the config show up as rows, in order, with the right controls.
        Config start;
        AutoForgetRule bearer;
        bearer.type = AutoForgetRule::Type::Contains;
        bearer.amount = 5;
        bearer.text = QStringLiteral("Bearer ");
        AutoForgetRule age;
        age.amount = 90;
        age.scope = AutoForgetRule::Scope::Picture;
        start.autoForget = {age, bearer};
        {
            SettingsDialog d(start, *t.repo, {});
            QCOMPARE(d.forgetRowCount(), 2);
            QVERIFY(d.config().autoForget == start.autoForget); // untouched: the same on the way out
            QVERIFY(!d.forgetScopeBox(0)->isHidden() && d.forgetTextEdit(0)->isHidden() && d.forgetSecretBox(0)->isHidden());
            QVERIFY(d.forgetScopeBox(1)->isHidden() && !d.forgetTextEdit(1)->isHidden() && d.forgetSecretBox(1)->isHidden());
            QCOMPARE(d.forgetTextEdit(1)->text(), QStringLiteral("Bearer "));
        }

        SettingsDialog d(Config{}, *t.repo, {});
        QCOMPARE(d.forgetRowCount(), 0); // none by default: nothing is forgotten
        QVERIFY(d.config().autoForget.isEmpty());
        QVERIFY(d.forgetErrorLabel()->isHidden());
        QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());

        d.addForgetButton()->click();
        QCOMPARE(d.forgetRowCount(), 1);
        QCOMPARE(d.config().autoForget.size(), 1); // a new row is a valid age rule (30 days)
        QCOMPARE(d.config().autoForget.front().amount, 30);
        d.forgetAmountBox(0)->setValue(7);
        d.forgetScopeBox(0)->setCurrentIndex(d.forgetScopeBox(0)->findData(int(AutoForgetRule::Scope::Text)));
        QCOMPARE(clipitto::autoforget::format(d.config().autoForget.front()), QStringLiteral("age 7d text"));

        // Switch it to a text rule: it starts invalid (no text), so OK waits and the rule is not saved.
        d.forgetTypeBox(0)->setCurrentIndex(d.forgetTypeBox(0)->findData(int(AutoForgetRule::Type::Contains)));
        QVERIFY(d.forgetTextEdit(0)->isEnabled() && !d.forgetTextEdit(0)->isHidden() && d.forgetScopeBox(0)->isHidden());
        QVERIFY(!d.forgetErrorLabel()->isHidden());
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        QVERIFY(d.config().autoForget.isEmpty());
        d.forgetTextEdit(0)->setText(QStringLiteral("ab")); // too short
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.forgetTextEdit(0)->setText(QStringLiteral("a\"b")); // a quote can't be written in the file's form
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.forgetTextEdit(0)->setText(QStringLiteral("Bearer "));
        QVERIFY(d.forgetErrorLabel()->isHidden());
        QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.forgetAmountBox(0)->setValue(10);
        QCOMPARE(clipitto::autoforget::format(d.config().autoForget.front()), QStringLiteral("match 10m contains \"Bearer \""));

        // A secret rule; minutes go up to a week while days go up to ten years (the box follows the kind).
        d.forgetTypeBox(0)->setCurrentIndex(d.forgetTypeBox(0)->findData(int(AutoForgetRule::Type::Secret)));
        d.forgetSecretBox(0)->setCurrentIndex(d.forgetSecretBox(0)->findData(int(AutoForgetRule::SecretKind::Card)));
        QCOMPARE(clipitto::autoforget::format(d.config().autoForget.front()), QStringLiteral("match 10m card"));
        QCOMPARE(d.forgetAmountBox(0)->maximum(), clipitto::autoforget::kMaxMinutes);
        d.forgetTypeBox(0)->setCurrentIndex(d.forgetTypeBox(0)->findData(int(AutoForgetRule::Type::Age)));
        QCOMPARE(d.forgetAmountBox(0)->maximum(), clipitto::autoforget::kMaxDays);

        // The limit of eight, and removing.
        for (int i = 1; i < clipitto::autoforget::kMaxRules; ++i) {
            d.addForgetButton()->click();
        }
        QCOMPARE(d.forgetRowCount(), clipitto::autoforget::kMaxRules);
        QVERIFY(!d.addForgetButton()->isEnabled());
        d.addForgetButton()->click(); // disabled: nothing
        QCOMPARE(d.forgetRowCount(), clipitto::autoforget::kMaxRules);
        d.forgetRemoveButton(3)->click();
        QCOMPARE(d.forgetRowCount(), clipitto::autoforget::kMaxRules - 1);
        QVERIFY(d.addForgetButton()->isEnabled());
        while (d.forgetRowCount() > 0) {
            d.forgetRemoveButton(0)->click();
        }
        QVERIFY(d.config().autoForget.isEmpty());

        // An invalid row also blocks OK when the password rules are fine, and fixing it frees OK again.
        d.addForgetButton()->click();
        d.forgetTypeBox(0)->setCurrentIndex(d.forgetTypeBox(0)->findData(int(AutoForgetRule::Type::Contains)));
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.addRuleButton()->click(); // a password rule changes nothing about the forget error
        QVERIFY(!d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
        d.forgetRemoveButton(0)->click();
        QVERIFY(d.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
    }

    // ---- Sync tab (roadmap 13)

    void syncTabHasItsControlsAndSaysWhatIsNotSynced()
    {
        TestDb t;
        Config start;
        start.syncEnabled = true;
        start.syncFolder = QStringLiteral("/srv/sync/clipitto");
        start.syncDeviceName = QStringLiteral("Desk");
        start.syncMaxCopies = 700;
        start.syncPictures = false;
        start.syncPictureMaxKb = 300;
        start.syncTombstoneDays = 9;
        SettingsDialog d(start, *t.repo, ShortcutSupport{});
        int index = -1;
        for (int i = 0; i < d.tabs()->count(); ++i) {
            if (d.tabs()->tabText(i) == QLatin1String("Sync")) {
                index = i;
            }
        }
        QVERIFY(index >= 0);
        QVERIFY(d.syncEnabledBox()->isChecked());
        QCOMPARE(d.syncFolderEdit()->text(), start.syncFolder);
        QCOMPARE(d.syncNameEdit()->text(), QStringLiteral("Desk"));
        QCOMPARE(d.syncMaxCopiesBox()->value(), 700);
        QVERIFY(!d.syncPicturesBox()->isChecked());
        QVERIFY(!d.syncPictureKbBox()->isEnabled()); // follows the picture switch
        d.syncPicturesBox()->setChecked(true);
        QVERIFY(d.syncPictureKbBox()->isEnabled());
        QCOMPARE(d.syncDaysBox()->value(), 9);
        // The page says, in words, what is and is not synced, and that nothing goes over a network.
        const QWidget* page = d.tabs()->widget(index);
        QString text;
        for (const QLabel* label : page->findChildren<QLabel*>()) {
            text += label->text() + QLatin1Char(' ');
        }
        QVERIFY(text.contains(QLatin1String("no network connection")));
        QVERIFY(text.contains(QLatin1String("Never synced")));
        QVERIFY(text.contains(QLatin1String("password copies")));
        QVERIFY(text.contains(QLatin1String("Paste once")));
        QVERIFY(text.contains(QLatin1String("never put there")));
        // And the values come back.
        const Config c = d.config();
        QVERIFY(c.syncEnabled && c.syncPictures);
        QCOMPARE(c.syncMaxCopies, 700);
        QCOMPARE(c.syncFolder, start.syncFolder);
        // Nothing but a sync passphrase button: no field that could show it.
        QVERIFY(d.syncPassphraseLabel()->text().contains(QLatin1String("keyring"))); // no support given: nothing to keep a key with
    }

    void syncPassphraseIsAskedMaskedCheckedAndNeverShown()
    {
        TestDb t;
        bool hasKey = false;
        QStringList seenFolders;
        QByteArray seenPass;
        bool seenNew = false;
        bool mismatch = false;
        int syncNowCalls = 0;
        int removed = 0;
        clipitto::ui::SyncSupport support;
        support.available = true;
        support.hasPassphrase = [&] { return hasKey; };
        support.setPassphrase = [&](const QString& folder, QByteArray pass, bool startNew,
                                    std::function<void(QString, bool)> done) {
            seenFolders << folder;
            seenPass = pass;
            seenNew = startNew;
            if (mismatch && !startNew) {
                done(QStringLiteral("does not open"), true);
                return;
            }
            hasKey = true;
            done(QString(), false);
        };
        support.removePassphrase = [&] { hasKey = false; ++removed; };
        support.syncNow = [&] { ++syncNowCalls; };
        support.status = [] { return QStringLiteral("Last sync: never"); };
        support.computerName = [] { return QStringLiteral("this-box"); };
        SettingsDialog d({}, *t.repo, ShortcutSupport{}, {}, nullptr, {}, {}, {}, support);
        QStringList messages;
        d.setNotify([&](QWidget*, const QString& m) { messages << m; });
        d.setInform([&](QWidget*, const QString& m) { messages << m; });
        std::optional<QString> typed = QStringLiteral("correct horse battery");
        QStringList asked;
        d.setSyncPassphrasePrompt([&](QWidget*, bool change) {
            asked << (change ? QStringLiteral("change") : QStringLiteral("set"));
            return typed;
        });
        bool confirmAnswer = false;
        d.setConfirmPrompt([&](QWidget*, const QString&) { return confirmAnswer; });
        QCOMPARE(d.syncNameEdit()->placeholderText(), QStringLiteral("this-box"));
        QCOMPARE(d.syncStatusLabel()->text(), QStringLiteral("Last sync: never"));
        QVERIFY(!d.syncNowButton()->isEnabled()); // no passphrase yet
        QVERIFY(!d.syncRemoveButton()->isEnabled());
        QCOMPARE(d.syncPassphraseButton()->text(), QStringLiteral("Set…"));

        // The folder first: the passphrase is checked against the files in it.
        d.syncPassphraseButton()->click();
        QVERIFY(asked.isEmpty());
        QVERIFY(messages.last().contains(QLatin1String("folder first")));

        d.setFolderPrompt([](QWidget*, const QString&) { return QStringLiteral("/mnt/share/clip"); });
        d.syncBrowseButton()->click();
        QCOMPARE(QDir::fromNativeSeparators(d.syncFolderEdit()->text()), QStringLiteral("/mnt/share/clip"));

        typed = QStringLiteral("short");
        d.syncPassphraseButton()->click();
        QVERIFY(seenFolders.isEmpty()); // too short: not even tried
        QVERIFY(messages.last().contains(QLatin1String("at least 10")));

        typed = QStringLiteral("correct horse battery");
        d.syncPassphraseButton()->click();
        QCOMPARE(seenFolders.size(), 1);
        QCOMPARE(QDir::fromNativeSeparators(seenFolders.front()), QStringLiteral("/mnt/share/clip"));
        QCOMPARE(seenPass, QByteArray("correct horse battery"));
        QVERIFY(!seenNew);
        QCOMPARE(d.syncPassphraseLabel()->text(), QStringLiteral("Set (the key is kept in the system keyring)"));
        QVERIFY(!d.syncPassphraseLabel()->text().contains(QLatin1String("horse")));
        QCOMPARE(d.syncPassphraseButton()->text(), QStringLiteral("Change…"));
        QVERIFY(d.syncNowButton()->isEnabled());
        for (const QLineEdit* edit : d.findChildren<QLineEdit*>()) {
            QVERIFY(!edit->text().contains(QLatin1String("horse"))); // no field ever holds it
        }
        QVERIFY(!d.config().toToml().empty() && d.config().toToml().find("horse") == std::string::npos);
        d.syncNowButton()->click();
        QCOMPARE(syncNowCalls, 1);

        // Changing it onto files it does not open asks before starting a new group.
        mismatch = true;
        confirmAnswer = false;
        d.syncPassphraseButton()->click();
        QCOMPARE(asked.last(), QStringLiteral("change"));
        QVERIFY(!seenNew);
        QVERIFY(messages.last().contains(QLatin1String("does not open")));
        confirmAnswer = true;
        d.syncPassphraseButton()->click();
        QVERIFY(seenNew); // after "Start a new sync group"

        // Removing asks first.
        confirmAnswer = false;
        d.syncRemoveButton()->click();
        QCOMPARE(removed, 0);
        confirmAnswer = true;
        d.syncRemoveButton()->click();
        QCOMPARE(removed, 1);
        QCOMPARE(d.syncPassphraseLabel()->text(), QStringLiteral("Not set"));
        QVERIFY(!d.syncNowButton()->isEnabled());
    }

    void syncTabSaysWhenThereIsNoKeyring()
    {
        TestDb t;
        clipitto::ui::SyncSupport support;
        support.available = false;
        support.reason = QStringLiteral("no keyring in this test");
        support.hasPassphrase = [] { return false; };
        support.setPassphrase = [](const QString&, QByteArray, bool, std::function<void(QString, bool)>) {};
        SettingsDialog d({}, *t.repo, ShortcutSupport{}, {}, nullptr, {}, {}, {}, support);
        QVERIFY(!d.syncPassphraseButton()->isEnabled());
        QVERIFY(d.syncPassphraseLabel()->text().contains(QLatin1String("no keyring in this test")));
    }

    void pairingAPhoneAsksForTheMasterPasswordEvenWhenUnlocked()
    {
        TestDb t;
        clipitto::PasswordKeeper keeper(*t.repo, std::make_shared<FakeKeyStore>());
        keeper.setKdfCost({64, 1});
        int ready = 0;
        keeper.setMasterPassword("master", [&](bool ok) { ready += ok; });
        QTRY_COMPARE(ready, 1);
        keeper.unlock("master", [&](bool ok) { ready += ok; });
        QTRY_COMPARE(ready, 2);
        clipitto::ui::PasswordSupport support;
        support.keeper = &keeper;
        SettingsDialog d({}, *t.repo, ShortcutSupport{}, {}, nullptr, support);
        std::optional<QString> answer;
        int asked = 0;
        d.setPasswordPrompt([&](QWidget* parent, const QString&) {
            asked += parent != &d; // above the phones' window, not under it
            return answer;
        });
        int refused = 0;
        d.setNotify([&](QWidget*, const QString&) { ++refused; });
        int codes = 0;
        clipitto::ui::PairedPhonesSupport phones;
        phones.phones = [] { return QStringList(); };
        phones.problem = [] { return QString(); };
        phones.startPairing = [&](QString* error) { ++codes; *error = QStringLiteral("none here"); return QString(); };
        phones.stopPairing = [] {};
        phones.pairing = [] { return false; };
        phones.onChange = [](QObject*, std::function<void()>) {};
        phones.onPaired = [](QObject*, std::function<void(const QString&)>) {};
        d.setPairedPhones(phones);
        QTimer::singleShot(0, &d, [&] {
            auto* window = d.findChild<clipitto::ui::PairedPhonesDialog*>();
            QVERIFY(window);
            const auto close = qScopeGuard([&] { window->accept(); });
            window->pairButton()->click(); // cancelled
            QCOMPARE(asked, 1);
            answer = QStringLiteral("wrong");
            window->pairButton()->click();
            QTRY_COMPARE(refused, 1);
            QCOMPARE(codes, 0);
            answer = QStringLiteral("master");
            window->pairButton()->click();
            QTRY_COMPARE(codes, 1);
        });
        d.pairedPhonesButton()->click();
        QCOMPARE(codes, 1);
    }

    void backupTabAsksForTheMasterPasswordAndImportsTheChosenParts()
    {
        TestDb t;
        clipitto::PasswordKeeper keeper(*t.repo, std::make_shared<FakeKeyStore>());
        keeper.setKdfCost({64, 1});
        bool set = false;
        keeper.setMasterPassword("master", [&set](bool ok) { set = ok; });
        QTRY_VERIFY(set);
        clipitto::ui::PasswordSupport support;
        support.keeper = &keeper;
        t.repo->ingest(QStringLiteral("a copy"));

        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("backup.json"));
        Config start;
        start.recentCount = 44;
        SettingsDialog d(start, *t.repo, ShortcutSupport{}, {}, nullptr, support);
        QCOMPARE(d.tabs()->tabText(6), QStringLiteral("Backup"));
        QStringList asked;
        std::optional<QString> answer = QStringLiteral("wrong");
        d.setPasswordPrompt([&](QWidget*, const QString& label) {
            asked << label;
            return answer;
        });
        d.setFilePrompt([&](QWidget*, bool, const QString&) { return path; });
        QStringList told;
        d.setNotify([&](QWidget*, const QString& m) { told << m; });
        d.setInform([&](QWidget*, const QString& m) { told << m; });
        std::optional<clipitto::backup::Parts> chosen;
        d.setPartsPrompt([&](QWidget*, const clipitto::backup::Info&) { return chosen; });

        // Wrong password, then cancelled: no file.
        d.exportButton()->click();
        QTRY_COMPARE(told.size(), 1);
        QVERIFY(told.last().contains(QLatin1String("Wrong master password")));
        answer = std::nullopt;
        d.exportButton()->click();
        QCOMPARE(asked.size(), 2);
        QVERIFY(!QFile::exists(path));

        // Nothing ticked: says so, and does not even ask.
        d.backupCopiesBox()->setChecked(false);
        d.backupSettingsBox()->setChecked(false);
        d.exportButton()->click();
        QCOMPARE(asked.size(), 2);
        d.backupCopiesBox()->setChecked(true);
        d.backupSettingsBox()->setChecked(true);

        // The right one exports both.
        answer = QStringLiteral("master");
        d.exportButton()->click();
        QTRY_VERIFY(QFile::exists(path));
        QCOMPARE(asked.size(), 3);
        QVERIFY(asked.last().contains(QLatin1String("export")));

        // Import asks for the master password too, then which parts: settings only.
        TestDb other;
        clipitto::PasswordKeeper keeper2(*other.repo, std::make_shared<FakeKeyStore>());
        keeper2.setKdfCost({64, 1});
        bool set2 = false;
        keeper2.setMasterPassword("master", [&set2](bool ok) { set2 = ok; });
        QTRY_VERIFY(set2);
        clipitto::ui::PasswordSupport support2;
        support2.keeper = &keeper2;
        Config other_start;
        other_start.recentCount = 5;
        other_start.hotkey = QStringLiteral("Ctrl+Alt+K");
        SettingsDialog e(other_start, *other.repo, ShortcutSupport{}, {}, nullptr, support2);
        QStringList asked2;
        e.setPasswordPrompt([&](QWidget*, const QString& label) {
            asked2 << label;
            return std::optional<QString>(QStringLiteral("master"));
        });
        e.setFilePrompt([&](QWidget*, bool, const QString&) { return path; });
        QStringList told2;
        e.setInform([&](QWidget*, const QString& m) { told2 << m; });
        std::optional<clipitto::backup::Parts> chosen2 = clipitto::backup::Parts{false, true};
        int asked_parts = 0;
        bool offeredBoth = false;
        e.setPartsPrompt([&](QWidget*, const clipitto::backup::Info& info) -> std::optional<clipitto::backup::Parts> {
            ++asked_parts;
            offeredBoth = info.parts.copies && info.parts.settings;
            return chosen2;
        });
        e.importButton()->click();
        QTRY_COMPARE(asked_parts, 1);
        QVERIFY(offeredBoth);
        QCOMPARE(asked2.size(), 1);
        QVERIFY(asked2.last().contains(QLatin1String("import")));
        QTRY_VERIFY(!told2.isEmpty());
        QCOMPARE(other.repo->count(), 0); // copies were not chosen
        QCOMPARE(e.result(), int(QDialog::Accepted)); // the settings apply: the dialog closes
        QCOMPARE(e.config().recentCount, 44);
        QCOMPARE(e.config().hotkey, QStringLiteral("Ctrl+Alt+K")); // this computer's own shortcut stays

        // Cancelling the parts question imports nothing.
        SettingsDialog f(other_start, *other.repo, ShortcutSupport{}, {}, nullptr, support2);
        f.setPasswordPrompt([](QWidget*, const QString&) { return std::optional<QString>(QStringLiteral("master")); });
        f.setFilePrompt([&](QWidget*, bool, const QString&) { return path; });
        f.setPartsPrompt([](QWidget*, const clipitto::backup::Info&) { return std::nullopt; });
        f.importButton()->click();
        QTest::qWait(500);
        QCOMPARE(other.repo->count(), 0);

        // Copies only.
        SettingsDialog g(other_start, *other.repo, ShortcutSupport{}, {}, nullptr, support2);
        g.setPasswordPrompt([](QWidget*, const QString&) { return std::optional<QString>(QStringLiteral("master")); });
        g.setFilePrompt([&](QWidget*, bool, const QString&) { return path; });
        g.setInform([](QWidget*, const QString&) {});
        g.setPartsPrompt([](QWidget*, const clipitto::backup::Info&) { return clipitto::backup::Parts{true, false}; });
        g.importButton()->click();
        QTRY_COMPARE(other.repo->count(), 1);
        QVERIFY(g.groupsChanged());
        QCOMPARE(g.config().recentCount, 5); // settings untouched
    }
};

QTEST_MAIN(TestSettings)
#include "tst_settings.moc"
