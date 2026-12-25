// Rules for the program a copy came from (app_rules), one-time codes (paste_once_codes), copies with their own time to go
// (forget_at), and a new password copy that takes the place of the one with the same name. Texts here are synthetic.
#include "AppRules.h"
#include "AutoForget.h"
#include "Backup.h"
#include "CapturePipeline.h"
#include "Config.h"
#include "PasswordVault.h"
#include "PopupWindow.h"
#include "Sync.h"
#include "TestDb.h"

#include <QSignalSpy>
#include <QTest>

using namespace clipitto;
using Action = AppRule::Action;

namespace {

QStringList from(const QString& app)
{
    return {QStringLiteral("text/plain"), ClipFilter::sourceMimeType(app)};
}

struct Rig {
    TestDb t;
    PasswordVault vault;
    CapturePipeline pipeline{*t.repo, 100, 4096};

    explicit Rig(const QList<AppRule>& rules, bool masterPassword = true)
    {
        if (masterPassword) {
            vault.load(PasswordVault::create("master", {64, 1}));
            vault.setMatchKey(QByteArray(32, 'm'));
            vault.setMatchCost({64, 1});
        }
        pipeline.setPasswords(&vault, true, QStringLiteral("Passwords"));
        pipeline.setAppRules(rules);
    }

    qint64 copy(const QString& text, const QString& app)
    {
        pipeline.process(text, from(app));
        const auto rows = t.repo->allEntries();
        for (const Entry& e : rows) {
            if (e.content == text) {
                return e.id;
            }
        }
        return 0;
    }
    qint64 password(const char* text, const QString& note)
    {
        return t.repo->ingestSecret(vault.seal(text), vault.match(text), note, QStringLiteral("Passwords")).id;
    }
    qint64 forgetAt(int minutesFromNow)
    {
        autoforget::Pruner pruner(*t.repo, [minutesFromNow] { return QDateTime::currentDateTimeUtc().addSecs(minutesFromNow * 60); });
        return pruner.run();
    }
};

} // namespace

class TestAppRules : public QObject {
    Q_OBJECT

private slots:
    void theTextFormGoesThereAndBack()
    {
        const QList<AppRule> rules = {{Action::Once, 10, QStringLiteral("Slack")},
                                      {Action::Forget, 45, QStringLiteral("Microsoft Teams")},
                                      {Action::Password, 10, QStringLiteral("My Vault")}};
        QCOMPARE(apprules::format(rules.at(0)), QStringLiteral("once \"Slack\""));
        QCOMPARE(apprules::format(rules.at(1)), QStringLiteral("forget 45m \"Microsoft Teams\""));
        QCOMPARE(apprules::format(rules.at(2)), QStringLiteral("password \"My Vault\""));
        Config c;
        c.appRules = rules;
        c.pasteOnceCodes = true;
        const Config back = Config::fromToml(c.toToml());
        QVERIFY(back.appRules == rules);
        QVERIFY(back.pasteOnceCodes);

        AppRule kept{Action::Once, 3, QStringLiteral("kept")};
        for (const char* bad : {"", "once", "once Slack", "once \"\"", "once \"  \"", "forget \"Slack\"", "forget 0m \"Slack\"",
                                "forget 10081m \"Slack\"", "password 5m \"x\"", "once \"a\"b\"", "drop \"Slack\""}) {
            AppRule out = kept;
            QVERIFY2(!apprules::parse(QString::fromLatin1(bad), out), bad);
            QVERIFY(out == kept);
        }
        QStringList warnings;
        QCOMPARE(Config::fromToml("app_rules = [\"nonsense\", \"once \\\"Slack\\\"\", 7]", &warnings).appRules.size(), 1);
        QCOMPARE(warnings.size(), 2);
    }

    void onlyTheWholeNameFits()
    {
        const QList<AppRule> rules = {{Action::Once, 10, QStringLiteral("Word")}, {Action::Forget, 30, QStringLiteral("word")},
                                      {Action::Forget, 5, QStringLiteral("WORD")}};
        const auto hit = apprules::outcomeFor(rules, QStringLiteral("word"));
        QVERIFY(hit.once && !hit.password);
        QCOMPARE(hit.forgetMinutes, 5); // the shortest
        QVERIFY(!apprules::outcomeFor(rules, QStringLiteral("WordPad")).once);
        QVERIFY(!apprules::outcomeFor(rules, QString()).once);
    }

    void codes()
    {
        for (const char* yes : {"123456", "123 456", "123-456", " 123456\n"}) {
            QVERIFY2(apprules::isOneTimeCode(QString::fromLatin1(yes)), yes);
        }
        for (const char* no : {"12345", "1234567", "12 3456", "123  456", "a123456", "123456 789012", "", "123.456"}) {
            QVERIFY2(!apprules::isOneTimeCode(QString::fromLatin1(no)), no);
        }
        Rig r({});
        QVERIFY(!r.t.repo->get(r.copy(QStringLiteral("111222"), QStringLiteral("Mail")))->pasteOnce); // off by default
        r.pipeline.setOnceCodes(true);
        QVERIFY(r.t.repo->get(r.copy(QStringLiteral("333444"), QStringLiteral("Mail")))->pasteOnce);
        // A copy that was here before keeps its place in the history.
        QVERIFY(!r.t.repo->get(r.copy(QStringLiteral("111222"), QStringLiteral("Mail")))->pasteOnce);
    }

    void onceAndForgetFollowTheProgram()
    {
        Rig r({{Action::Once, 10, QStringLiteral("Bank")}, {Action::Forget, 10, QStringLiteral("Chat")}});
        const qint64 once = r.copy(QStringLiteral("from the bank"), QStringLiteral("bank"));
        const qint64 chat = r.copy(QStringLiteral("from the chat"), QStringLiteral("Chat"));
        const qint64 other = r.copy(QStringLiteral("from elsewhere"), QStringLiteral("Editor"));
        QVERIFY(r.t.repo->get(once)->pasteOnce);
        QVERIFY(!r.t.repo->get(once)->forgets);
        QVERIFY(r.t.repo->get(chat)->forgets);
        QVERIFY(!r.t.repo->get(other)->forgets && !r.t.repo->get(other)->pasteOnce);
        QCOMPARE(r.forgetAt(9), qint64(0));
        QCOMPARE(r.forgetAt(11), qint64(1)); // with no auto_forget rule at all
        QVERIFY(!r.t.repo->get(chat));
        QVERIFY(r.t.repo->get(once) && r.t.repo->get(other));
    }

    void aCopyTheUserHasFromElsewhereOrFiledStays()
    {
        Rig r({{Action::Forget, 10, QStringLiteral("Chat")}});
        const QString chat = QStringLiteral("Chat");
        const QString editor = QStringLiteral("Editor");
        r.copy(QStringLiteral("editor first"), editor);
        QVERIFY(!r.t.repo->get(r.copy(QStringLiteral("editor first"), chat))->forgets);
        r.copy(QStringLiteral("chat first"), chat);
        QVERIFY(!r.t.repo->get(r.copy(QStringLiteral("chat first"), editor))->forgets);
        const qint64 again = r.copy(QStringLiteral("chat twice"), chat);
        QCOMPARE(r.copy(QStringLiteral("chat twice"), chat), again);
        QVERIFY(r.t.repo->get(again)->forgets);

        // Filed, and taken out of the group again: kept for good.
        const qint64 filed = r.copy(QStringLiteral("filed"), chat);
        r.t.repo->setGroup(filed, QStringLiteral("Work"));
        QVERIFY(!r.t.repo->get(filed)->forgets);
        r.t.repo->setGroup(filed, QString());
        const qint64 starred = r.copy(QStringLiteral("starred"), chat);
        r.t.repo->setFavorite(starred, true);
        QCOMPARE(r.forgetAt(60), qint64(1)); // "chat twice" only
        QVERIFY(r.t.repo->get(filed) && r.t.repo->get(starred));
    }

    void whatTheUserDoesToACopyKeepsIt()
    {
        Rig r({{Action::Forget, 10, QStringLiteral("Chat")}});
        const auto chat = [&](const char* text) { return r.copy(QString::fromLatin1(text), QStringLiteral("Chat")); };
        const qint64 noted = chat("noted");
        r.t.repo->setNote(noted, QStringLiteral("mine"));
        const qint64 snippet = chat("snippet");
        r.t.repo->setSnippet(snippet, true);
        const qint64 edited = chat("edited");
        QCOMPARE(r.t.repo->setContent(edited, QStringLiteral("edited by me"), 4096), db::Repository::ContentChange::Done);
        const qint64 undone = chat("undone");
        const auto removed = r.t.repo->snapshot(undone);
        r.t.repo->remove(undone);
        const qint64 back = r.t.repo->restore(*removed);
        QVERIFY(r.t.repo->get(back)->forgets); // an undo is no wish to keep it for good
        QCOMPARE(r.forgetAt(60), qint64(1));
        QVERIFY(r.t.repo->get(noted) && r.t.repo->get(snippet) && r.t.repo->get(edited) && !r.t.repo->get(back));
    }

    void mergingWordingsKeepsWhatWasToStay()
    {
        Rig r({{Action::Forget, 10, QStringLiteral("Chat")}});
        r.copy(QStringLiteral("Hello"), QStringLiteral("Editor"));
        r.copy(QStringLiteral("hello"), QStringLiteral("Chat"));
        r.copy(QStringLiteral("Bye"), QStringLiteral("Chat"));
        r.copy(QStringLiteral("bye"), QStringLiteral("Chat"));
        r.t.repo->setIgnoreCase(true);
        QCOMPARE(r.t.repo->count(), 2);
        QCOMPARE(r.forgetAt(60), qint64(1));
        QCOMPARE(r.t.repo->recent(5, false).front().content, QStringLiteral("hello"));
    }

    void aPausedQueueKeepsWhatWasToStay()
    {
        Rig r({{Action::Once, 10, QStringLiteral("Chat")}});
        r.pipeline.setPaused(true);
        r.pipeline.process(QStringLiteral("both"), from(QStringLiteral("Editor")));
        r.pipeline.process(QStringLiteral("both"), from(QStringLiteral("Chat")));
        r.pipeline.process(QStringLiteral("chat"), from(QStringLiteral("Chat")));
        r.pipeline.setPaused(false);
        for (const Entry& e : r.t.repo->allEntries()) {
            QCOMPARE(e.pasteOnce, e.content == QStringLiteral("chat"));
        }
    }

    void aCopyThatWillGoLeavesNoHash()
    {
        Rig r({{Action::Forget, 10, QStringLiteral("Chat")}});
        r.t.db.exec("INSERT OR REPLACE INTO meta(key, value) VALUES ('sync_on', '1')");
        r.copy(QStringLiteral("expires"), QStringLiteral("Chat"));
        QCOMPARE(r.forgetAt(60), qint64(1));
        r.t.repo->remove(r.copy(QStringLiteral("deleted by hand"), QStringLiteral("Chat")));
        db::Stmt none(r.t.db, "SELECT count(*) FROM sync_tombstones");
        QVERIFY(none.step());
        QCOMPARE(none.colInt(0), 0);
        none.reset();
        r.t.repo->remove(r.copy(QStringLiteral("an ordinary one"), QStringLiteral("Editor")));
        QVERIFY(none.step());
        QCOMPARE(none.colInt(0), 1);
    }

    void aCopyKeptOnAnotherPcStaysHereToo()
    {
        TestDb other;
        const qint64 there = other.repo->ingest(QStringLiteral("starred there")).id;
        other.repo->setFavorite(there, true);
        sync::Collector collector(*other.repo, {});
        while (!collector.step(sync::kBatch)) {
        }

        Rig r({{Action::Forget, 10, QStringLiteral("Chat")}});
        const qint64 here = r.copy(QStringLiteral("starred there"), QStringLiteral("Chat"));
        QVERIFY(r.t.repo->get(here)->forgets);
        sync::Merger merger(*r.t.repo, {collector.take()}, {});
        while (!merger.step()) {
        }
        QCOMPARE(r.forgetAt(60), qint64(0));
        QVERIFY(r.t.repo->get(here)->favorite);
    }

    // The other PC has not heard of the deletion yet: its file is no wish to keep the text that was copied again here.
    void anOutdatedSyncFileDoesNotCancelTheRule()
    {
        const QString text = QStringLiteral("deleted, then copied from the chat");
        TestDb other;
        other.repo->ingest(text);
        sync::Collector collector(*other.repo, {});
        while (!collector.step(sync::kBatch)) {
        }
        QTest::qWait(5);

        Rig r({{Action::Forget, 10, QStringLiteral("Chat")}});
        r.t.repo->setSyncTracking(true);
        r.t.repo->remove(r.copy(text, QStringLiteral("Editor")));
        const qint64 here = r.copy(text, QStringLiteral("Chat"));
        sync::Merger merger(*r.t.repo, {collector.take()}, {});
        while (!merger.step()) {
        }
        QVERIFY(r.t.repo->get(here)->forgets);
        QCOMPARE(r.forgetAt(60), qint64(1));
    }

    void aCopyThatWillGoIsNotExportedOrSynced()
    {
        Rig r({{Action::Forget, 10, QStringLiteral("Chat")}});
        const qint64 chat = r.copy(QStringLiteral("chat text"), QStringLiteral("Chat"));
        const qint64 plain = r.copy(QStringLiteral("plain text"), QStringLiteral("Editor"));
        const auto list = r.t.repo->syncExportList(100, true, 1024 * 1024);
        QCOMPARE(int(list.size()), 1);
        QCOMPARE(list.front().id, plain);
        QVERIFY(!r.t.repo->syncItem(chat, false));
        QVERIFY(r.t.repo->syncItem(plain, false));
    }

    void aPasswordProgramIsNeverStoredInClear()
    {
        const QList<AppRule> rules = {{Action::Password, 10, QStringLiteral("My Vault")}};
        {
            Rig r(rules);
            QSignalSpy kept(&r.pipeline, &CapturePipeline::passwordStored);
            r.pipeline.process(QStringLiteral("just words"), from(QStringLiteral("My Vault")), QStringLiteral("<b>just words</b>"));
            QCOMPARE(kept.size(), 1);
            const auto rows = r.t.repo->allEntries();
            QCOMPARE(int(rows.size()), 1);
            QVERIFY(rows.front().secret && !rows.front().rich);
            QVERIFY(!rows.front().content.contains(QStringLiteral("words")));
            QCOMPARE(rows.front().note, QStringLiteral("My Vault"));
            r.copy(QStringLiteral("other words"), QStringLiteral("Editor"));
            QCOMPARE(r.t.repo->countSecrets(), 1);
        }
        Rig none(rules, /*masterPassword=*/false); // nowhere to seal it: not kept at all, and the user is told
        QSignalSpy skipped(&none.pipeline, &CapturePipeline::passwordSkipped);
        none.pipeline.process(QStringLiteral("just words"), from(QStringLiteral("My Vault")));
        QCOMPARE(none.t.repo->count(), 0);
        QCOMPARE(skipped.size(), 1);
        none.pipeline.setPasswords(&none.vault, false, QString()); // password copies are off
        none.pipeline.process(QStringLiteral("just words"), from(QStringLiteral("My Vault")));
        QCOMPARE(none.t.repo->count(), 0);
    }

    void aNewPasswordCanReplaceTheOneWithItsName()
    {
        Rig r({});
        Config cfg;
        cfg.hideOnFocusLoss = false;
        ui::PopupWindow popup(*r.t.repo, cfg);
        int questions = 0;
        bool replace = false;
        QString name = QStringLiteral("My Bank");
        popup.setNamePrompt([&](QWidget*, const QString&) { return std::optional<QString>(name); });
        popup.setReplacePasswordPrompt([&](QWidget*, const QString& question) {
            ++questions;
            return question.contains(name) && replace;
        });
        const auto copied = [&](const char* text) {
            const qint64 id = r.password(text, QStringLiteral("Firefox"));
            QSignalSpy ended(&popup, &ui::PopupWindow::passwordNameEnded);
            popup.askPasswordNote(id, QStringLiteral("Firefox"));
            [&] { QTRY_COMPARE(ended.size(), 1); }();
            QCoreApplication::processEvents();
            return id;
        };

        const qint64 first = copied("pw-1");
        QCOMPARE(questions, 0); // nothing has this name yet
        r.t.repo->setGroup(first, QStringLiteral("Work"));
        r.t.repo->setFavorite(first, true);
        name = QStringLiteral("my bank"); // letter case does not matter
        replace = true;
        const qint64 second = copied("pw-2");
        QCOMPARE(questions, 1);
        QVERIFY(!r.t.repo->get(first));
        QCOMPARE(r.t.repo->get(second)->group, QStringLiteral("Work")); // takes its place
        QVERIFY(r.t.repo->get(second)->favorite);
        QCOMPARE(r.vault.isUnlocked(), false); // no unlock needed

        // The old one had no group: the new one keeps its own, so the history limit can't take it.
        const qint64 unfiled = r.password("pw-x", QStringLiteral("Lone"));
        const qint64 successor = r.password("pw-y", QStringLiteral("Firefox"));
        r.t.repo->setGroup(unfiled, QString());
        r.t.repo->takePlaceOf(successor, unfiled);
        QCOMPARE(r.t.repo->get(successor)->group, QStringLiteral("Passwords"));
        r.t.repo->remove(unfiled);
        r.t.repo->remove(successor);

        QVERIFY(popup.undoPending());
        popup.consumePasteOnce(r.t.repo->ingest(QStringLiteral("123456")).id); // does not take the password's Undo away
        QVERIFY(popup.undoPending());
        QVERIFY(r.t.repo->search(QStringLiteral("123456")).empty());
        QVERIFY(popup.undoPasteOnce());
        QCOMPARE(r.t.repo->countSecrets(), 2); // the old one is back, the new one stays
        const auto code = r.t.repo->search(QStringLiteral("123456"));
        QCOMPARE(int(code.size()), 1); // and so is the code
        r.t.repo->remove(code.front().id);

        const qint64 third = copied("pw-3"); // two have the name already: the user keeps several
        QCOMPARE(questions, 1);
        QVERIFY(r.t.repo->get(second) && r.t.repo->get(third));

        name = QStringLiteral("Mail");
        copied("pw-4");
        replace = false;
        copied("pw-5");
        QCOMPARE(questions, 2);
        QCOMPARE(r.t.repo->countSecrets(), 5); // kept both
        name.clear(); // nothing typed: the suggested name is shared by many, so no question
        copied("pw-6");
        copied("pw-7");
        QCOMPARE(questions, 2);
    }
};

QTEST_MAIN(TestAppRules)
#include "tst_apprules.moc"
