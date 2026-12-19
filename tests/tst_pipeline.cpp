#include "CapturePipeline.h"
#include "PasswordVault.h"
#include "TestDb.h"

#include <QLoggingCategory>
#include <QSignalSpy>
#include <QTest>

using clipitto::CapturePipeline;
using clipitto::ClipFilter;


namespace {

// A stored picture as the capture side would hand it over (the bytes needn't decode here).
clipitto::ImageClip fakeImage(int n, int w = 800, int h = 600)
{
    clipitto::ImageClip clip;
    clip.png = QByteArray("PNG-") + QByteArray::number(n) + QByteArray(64, 'x');
    clip.thumbnail = QByteArray("THUMB-") + QByteArray::number(n);
    clip.width = w;
    clip.height = h;
    clip.pixelHash = QStringLiteral("hash%1").arg(n);
    return clip;
}

QStringList g_log;

void collectLog(QtMsgType, const QMessageLogContext&, const QString& message)
{
    g_log << message;
}

} // namespace

class TestPipeline : public QObject {
    Q_OBJECT

private slots:
    void whileHeldOnlyPasswordCopiesAreRecorded()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 4096);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        p.setPasswords(&vault, true, QString());
        bool held = true;
        p.setHold([&held] { return held; });

        p.process(QStringLiteral("gg wp"), {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->count(), 0); // an ordinary copy during a game is not recorded
        // A picture would be dropped too, so the backends are told not to read one: unless one of our own may come back,
        // which the filter has to see, or the user sent it.
        QVERIFY(!p.wantsImages());
        p.filter().noteOwnImage(fakeImage(3).pixelHash, /*pendingClear=*/true);
        QVERIFY(p.wantsImages());
        p.processImage(fakeImage(4), {}); // another picture: the held one is over
        QTRY_VERIFY(!p.wantsImages()); // once its echo can no longer come either (a second)
        QCOMPARE(t.repo->countImages(), 0);
        p.setSentByUser(true);
        QVERIFY(p.wantsImages());
        p.setSentByUser(false);

        p.process(QStringLiteral("hunter2"),
                  {QStringLiteral("text/plain"), QStringLiteral("x-kde-passwordManagerHint")});
        QCOMPARE(t.repo->countSecrets(), 1); // a password manager's copy is kept as always

        p.setSentByUser(true); // from the phone: kept even during a game
        p.process(QStringLiteral("from my phone"), {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->recent(10, false).front().content, QStringLiteral("from my phone"));
        p.setSentByUser(false);

        held = false;
        p.process(QStringLiteral("after the game"), {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->recent(10, false).front().content, QStringLiteral("after the game"));
    }

    void keepsTheFormattedVersionOnlyWhenItHasFormatting()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 4096);
        const QStringList plain{QStringLiteral("text/plain"), QStringLiteral("text/html")};

        p.process(QStringLiteral("bold word"), plain, QStringLiteral("<b>bold</b> word"));
        const auto bold = t.repo->recent(10, false);
        QCOMPARE(bold.size(), 1);
        QVERIFY(bold.front().rich);
        QCOMPARE(t.repo->richText(bold.front().id), QStringLiteral("<b>bold</b> word"));

        // A browser's wrapper around plain text says nothing more than the text.
        p.process(QStringLiteral("only text"), plain, QStringLiteral("<span style=\"color: red\">only text</span>"));
        QVERIFY(!t.repo->recent(10, false).front().rich);

        // The same text copied again, now without formatting: the newest copy decides.
        p.process(QStringLiteral("bold word"), {QStringLiteral("text/plain")});
        for (const auto& e : t.repo->recent(10, false)) {
            QVERIFY2(!e.rich, qPrintable(e.content));
        }
    }

    void aKeyOrTokenNeverGetsAFormattedVersion()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 4096);
        p.setDetectSecrets(true); // no master password: the copy is stored as before, but plain
        const QString token = QStringLiteral("ghp_0123456789abcdefghijklmnopqrstuvwxyzAB");
        p.process(token, {QStringLiteral("text/html")}, QStringLiteral("<b>") + token + QStringLiteral("</b>"));
        QVERIFY(!t.repo->recent(10, false).front().rich);
        // HTML for another copy than the text is not kept.
        p.process(QStringLiteral("first copy here"), {}, QStringLiteral("<b>some other copy entirely</b>"));
        QVERIFY(!t.repo->recent(10, false).front().rich);
    }

    void keepsNoFormattedVersionWhenTurnedOffOrTooLarge()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 64);
        p.process(QStringLiteral("big"), {}, QStringLiteral("<b>") + QString(200, QLatin1Char('x')) + QStringLiteral("</b>"));
        QVERIFY(!t.repo->recent(10, false).front().rich); // over max_item_bytes, like the text itself
        p.setKeepFormatting(false);
        p.process(QStringLiteral("off"), {}, QStringLiteral("<b>off</b>"));
        QVERIFY(!t.repo->recent(10, false).front().rich);
    }

    void storesAcceptedText()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        QSignalSpy stored(&p, &CapturePipeline::stored);

        p.process(QStringLiteral("hello"), {QStringLiteral("text/plain")});
        QCOMPARE(stored.size(), 1);
        QCOMPARE(stored.at(0).at(1).toBool(), true);
        QCOMPARE(t.repo->count(), 1);

        p.process(QStringLiteral("hello"), {});
        QCOMPARE(stored.size(), 2);
        QCOMPARE(stored.at(1).at(1).toBool(), false); // dedupe bump
        QCOMPARE(t.repo->count(), 1);
    }

    void storesPicturesWithinTheirLimits()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        p.setImageLimits(2, 1000);
        QSignalSpy stored(&p, &CapturePipeline::stored);
        QSignalSpy rejected(&p, &CapturePipeline::rejected);

        for (int i = 0; i < 3; ++i) {
            p.processImage(fakeImage(i), {QStringLiteral("image/png")});
        }
        QCOMPARE(stored.size(), 3);
        QCOMPARE(t.repo->countImages(), 2); // pruned to the image limit

        clipitto::ImageClip big = fakeImage(9);
        big.png = QByteArray(1001, 'x');
        p.processImage(big, {});
        p.processImage(fakeImage(8), {QStringLiteral("image/png"), QStringLiteral("x-kde-passwordManagerHint")});
        QCOMPARE(rejected.size(), 2);
        QCOMPARE(rejected.at(0).at(0).value<ClipFilter::Verdict>(), ClipFilter::Verdict::TooLarge);
        QCOMPARE(rejected.at(1).at(0).value<ClipFilter::Verdict>(), ClipFilter::Verdict::Sensitive);

        // Our own pasted picture coming back is not a new copy.
        p.filter().noteOwnImage(fakeImage(7).pixelHash);
        p.processImage(fakeImage(7), {});
        QCOMPARE(rejected.size(), 3);
        QCOMPARE(rejected.at(2).at(0).value<ClipFilter::Verdict>(), ClipFilter::Verdict::OwnWrite);

        // 0 = pictures off: nothing is stored, nothing reported.
        QVERIFY(p.wantsImages());
        p.setImageLimits(0, 1000);
        QVERIFY(!p.wantsImages());
        p.processImage(fakeImage(20), {});
        QCOMPARE(t.repo->countImages(), 2);
        QCOMPARE(rejected.size(), 3);
    }

    void rejectsFilteredText()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 8);
        QSignalSpy rejected(&p, &CapturePipeline::rejected);

        p.process(QStringLiteral("   "), {});
        p.process(QStringLiteral("way too long"), {});
        p.process(QStringLiteral("pw"), {QStringLiteral("x-kde-passwordManagerHint")});
        QCOMPARE(rejected.size(), 3);
        QCOMPARE(t.repo->count(), 0);
    }

    void copiesThatLookLikeSecretsBecomePasswordsOnlyWhenPasswordsAreKept()
    {
        const QString token = QStringLiteral("ghp_0123456789abcdefghijklmnopqrstuvwxyzAB");
        {   // No master password: nothing changes, it is an ordinary copy.
            TestDb t;
            CapturePipeline p(*t.repo, 100, 1024);
            p.setDetectSecrets(true);
            p.process(token, {QStringLiteral("text/plain")});
            QCOMPARE(t.repo->count(), 1);
            QCOMPARE(t.repo->countSecrets(), 0);
        }
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        p.setPasswords(&vault, true, QString());
        p.setDetectSecrets(true);
        p.process(token, {QStringLiteral("text/plain")});
        p.process(QStringLiteral("4111 1111 1111 1111"), {QStringLiteral("text/plain")});
        p.process(QStringLiteral("just a sentence"), {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->countSecrets(), 2);
        QCOMPARE(t.repo->count(), 3);
        QVERIFY(t.repo->search(QStringLiteral("GitHub token")).size() == 1); // named by its kind
        QVERIFY(t.repo->search(QStringLiteral("ghp_0123")).empty()); // never in the index
        // Off: stored as plain text again.
        p.setDetectSecrets(false);
        p.process(QStringLiteral("AKIAIOSFODNN7EXAMPLE"), {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->countSecrets(), 2);
        QCOMPARE(t.repo->count(), 4);
    }

    void copiesThatLookLikeGeneratedPasswordsAreKeptOnlyWhenAskedAndPossible()
    {
        const QString pw = QStringLiteral("k9#Vf2!qLm8@Zp");
        {   // No master password: an ordinary copy even when the setting is on.
            TestDb t;
            CapturePipeline p(*t.repo, 100, 1024);
            p.setDetectPasswords(true);
            p.process(pw, {QStringLiteral("text/plain")});
            QCOMPARE(t.repo->count(), 1);
            QCOMPARE(t.repo->countSecrets(), 0);
        }
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        p.setPasswords(&vault, true, QString());
        p.setDetectSecrets(true);
        // Off by default, even with detect_secrets on.
        p.process(pw, {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->countSecrets(), 0);
        p.setDetectPasswords(true);
        p.process(QStringLiteral("Tr0ub4dor&3x"), {QStringLiteral("text/plain")});
        p.process(QStringLiteral("correct-horse-battery"), {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->countSecrets(), 1);
        QCOMPARE(t.repo->count(), 3);
        QCOMPARE(t.repo->search(QStringLiteral("Looks like a password")).size(), size_t(1)); // the note says why
        QVERIFY(t.repo->search(QStringLiteral("Tr0ub4dor")).empty()); // never in the index
    }

    void userPasswordRulesKeepMatchingCopiesAsPasswords()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        p.setPasswords(&vault, true, QString());
        clipitto::PasswordRule rule;
        rule.minLength = 6;
        rule.maxLength = 10;
        rule.lower = 3;
        rule.digits = 2;
        rule.digitsAtEnd = true;
        p.setPasswordRules({rule});
        p.process(QStringLiteral("abcd12"), {QStringLiteral("text/plain")}); // fits
        p.process(QStringLiteral("abcd1x"), {QStringLiteral("text/plain")}); // one digit, not at the end
        p.process(QStringLiteral("abcdefghijk12"), {QStringLiteral("text/plain")}); // too long
        QCOMPARE(t.repo->countSecrets(), 1);
        QCOMPARE(t.repo->count(), 3);
        QVERIFY(t.repo->search(QStringLiteral("abcd12")).empty()); // never in the index
        p.setPasswordRules({});
        p.process(QStringLiteral("zxcv34"), {QStringLiteral("text/plain")});
        QCOMPARE(t.repo->countSecrets(), 1);
    }

    void markedCopiesBecomeSealedPasswords()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        p.setPasswords(&vault, true, QString());
        QVERIFY(p.keepsPasswords());
        QSignalSpy stored(&p, &CapturePipeline::stored);
        const QStringList marked = {QStringLiteral("text/plain"), QStringLiteral("x-kde-passwordManagerHint"),
                                    ClipFilter::sourceMimeType(QStringLiteral("KeePassXC"))};

        p.process(QStringLiteral("hunter2"), marked);
        QCOMPARE(stored.size(), 1);
        const auto e = t.repo->get(stored.at(0).at(0).toLongLong());
        QVERIFY(e && e->secret);
        QCOMPARE(e->note, QStringLiteral("KeePassXC")); // where it was copied from
        QCOMPARE(e->content, clipitto::db::Repository::secretLabel());
        QVERIFY(!t.repo->sealedSecret(e->id).contains("hunter2"));
        QVERIFY(t.repo->search(QStringLiteral("hunter2")).empty());

        // Copied again: the same entry. Unlocked, it opens to the password.
        p.process(QStringLiteral("hunter2"), marked);
        QCOMPARE(stored.at(1).at(1).toBool(), false);
        QCOMPARE(t.repo->countSecrets(), 1);
        QVERIFY(vault.unlockWithKey(clipitto::PasswordVault::deriveKey("master", *vault.stored())));
        QCOMPARE(vault.open(t.repo->sealedSecret(e->id)).value_or(QByteArray()), QByteArrayLiteral("hunter2"));

        // Into the Passwords group when asked; no source: no note.
        p.setPasswords(&vault, true, QStringLiteral("Passwords"));
        p.process(QStringLiteral("other"), {QStringLiteral("ExcludeClipboardContentFromMonitorProcessing")});
        const auto grouped = t.repo->get(stored.last().at(0).toLongLong());
        QCOMPARE(grouped->group, QStringLiteral("Passwords"));
        QVERIFY(grouped->note.isEmpty());

        // Our own pasted password coming back is not stored again.
        p.filter().noteOwnWrite(QStringLiteral("hunter2"));
        const auto before = stored.size();
        p.process(QStringLiteral("hunter2"), marked);
        QCOMPARE(stored.size(), before);

        // Paused (history being converted): sealed now, stored on resume.
        p.setPaused(true);
        p.process(QStringLiteral("while paused"), marked);
        QCOMPARE(t.repo->countSecrets(), 2);
        p.setPaused(false);
        QCOMPARE(t.repo->countSecrets(), 3);
    }

    void markedCopiesKeepTheSizeLimit()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 16);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("m", {64, 1}));
        p.setPasswords(&vault, true, QString());
        QSignalSpy rejected(&p, &CapturePipeline::rejected);
        p.process(QString(17, QLatin1Char('x')), {QStringLiteral("x-kde-passwordManagerHint")});
        QCOMPARE(rejected.size(), 1);
        QCOMPARE(rejected.at(0).at(0).value<ClipFilter::Verdict>(), ClipFilter::Verdict::TooLarge);
        QCOMPARE(t.repo->countSecrets(), 0);
    }

    void aNewPasswordIsAnnouncedOnceWithItsSource()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        vault.setMatchCost({64, 1});
        p.setPasswords(&vault, true, QString());
        QSignalSpy announced(&p, &CapturePipeline::passwordStored);
        const QStringList marked = {QStringLiteral("x-kde-passwordManagerHint"),
                                    ClipFilter::sourceMimeType(QStringLiteral("Safari"))};

        p.process(QStringLiteral("pw-one"), marked);
        QCOMPARE(announced.size(), 1);
        QCOMPARE(announced.at(0).at(1).toString(), QStringLiteral("Safari"));
        QVERIFY(t.repo->get(announced.at(0).at(0).toLongLong())->secret);

        p.process(QStringLiteral("pw-one"), marked); // the same password again: not new
        QCOMPARE(announced.size(), 1);
        p.process(QStringLiteral("pw-two"), {QStringLiteral("x-kde-passwordManagerHint")}); // no source
        QCOMPARE(announced.size(), 2);
        QVERIFY(announced.at(1).at(1).toString().isEmpty());
        p.process(QStringLiteral("not a password"), {});
        QCOMPARE(announced.size(), 2);
    }

    // The log says that a password was copied and what became of it, never the password or its note.
    void aPasswordCopyIsLoggedWithoutThePasswordOrItsNote()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 64);
        clipitto::PasswordVault vault;
        vault.load(clipitto::PasswordVault::create("master", {64, 1}));
        vault.setMatchKey(QByteArray(32, 'm'));
        vault.setMatchCost({64, 1});
        clipitto::PasswordVault noMasterPassword;
        const QString password = QStringLiteral("zqxw-secret");
        const QStringList marked = {QStringLiteral("x-kde-passwordManagerHint"),
                                    ClipFilter::sourceMimeType(QStringLiteral("ZqxwManager"))};

        g_log.clear();
        QLoggingCategory::setFilterRules(QStringLiteral("clipitto.*=true"));
        const QtMessageHandler old = qInstallMessageHandler(collectLog);
        p.process(password, marked); // password copies are off
        p.setPasswords(&noMasterPassword, true, QString());
        p.process(password, marked);
        p.setPasswords(&vault, true, QString());
        p.process(password, marked);
        p.process(password, marked); // the same one again
        p.process(password + QString(100, QLatin1Char('x')), marked);
        p.process(QString(), marked);
        qInstallMessageHandler(old);
        QLoggingCategory::setFilterRules(QString());

        QCOMPARE(g_log, (QStringList{QStringLiteral("password copied: not kept, password copies are off"),
                                     QStringLiteral("password copied: not kept, no master password is set"),
                                     QStringLiteral("password copied: kept, encrypted"),
                                     QStringLiteral("password copied: already kept"),
                                     QStringLiteral("password copied: not kept, too large"),
                                     QStringLiteral("password copied: not kept, it had no text")}));
    }

    void markedCopiesWithoutAMasterPasswordAreDropped()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        QSignalSpy rejected(&p, &CapturePipeline::rejected);
        QSignalSpy skipped(&p, &CapturePipeline::passwordSkipped);
        const QStringList marked = {QStringLiteral("x-kde-passwordManagerHint")};

        p.process(QStringLiteral("pw"), marked); // passwords not kept: as before, silently
        QCOMPARE(rejected.size(), 1);
        QCOMPARE(skipped.size(), 0);

        clipitto::PasswordVault vault; // no master password set
        p.setPasswords(&vault, true, QString());
        QVERIFY(!p.keepsPasswords());
        p.process(QString(), marked); // backends don't read the text then
        QCOMPARE(rejected.size(), 2);
        QCOMPARE(skipped.size(), 1);
        QCOMPARE(t.repo->count(), 0);

        // Turned off in the settings: dropped, no notice.
        vault.load(clipitto::PasswordVault::create("m", {64, 1}));
        p.setPasswords(&vault, false, QString());
        p.process(QStringLiteral("pw"), marked);
        QCOMPARE(skipped.size(), 1);
        QCOMPARE(t.repo->count(), 0);
    }

    void prunesToLimitOnInsert()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 10, 1024);
        const auto fav = t.repo->ingest(QStringLiteral("keep me")).id;
        t.repo->setFavorite(fav, true);

        for (int i = 0; i < 25; ++i) {
            p.process(QStringLiteral("clip %1").arg(i), {});
        }
        QCOMPARE(t.repo->countUnsaved(), 10);
        QVERIFY(t.repo->get(fav));
        QCOMPARE(t.repo->recent(1, true).front().content, QStringLiteral("clip 24"));
    }

    void setLimitsAppliesToNextInsert()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        for (int i = 0; i < 20; ++i) {
            p.process(QStringLiteral("clip %1").arg(i), {});
        }
        p.setLimits(5, 4);
        p.process(QStringLiteral("toolong"), {}); // rejected by the new byte limit, so no prune yet
        QCOMPARE(t.repo->countUnsaved(), 20);
        p.process(QStringLiteral("new"), {});
        QCOMPARE(t.repo->countUnsaved(), 5);
    }

    void pausedClipsWaitAndAreStoredOnResume()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        QSignalSpy stored(&p, &CapturePipeline::stored);
        p.setPaused(true);
        p.process(QStringLiteral("first"), {});
        p.process(QStringLiteral("second"), {});
        p.process(QStringLiteral("first"), {}); // again: one entry, moved to the end
        p.process(QStringLiteral("   "), {}); // still filtered while paused
        QCOMPARE(t.repo->count(), 0);
        QCOMPARE(stored.size(), 0);

        p.setPaused(false);
        QCOMPARE(t.repo->count(), 2);
        QCOMPARE(stored.size(), 2);
        QCOMPARE(t.repo->recent(1, false).front().content, QStringLiteral("first"));
    }

    void pausedBufferIsBounded()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 10, 1024);
        p.setPaused(true);
        for (int i = 0; i < 50; ++i) {
            p.process(QStringLiteral("clip %1").arg(i), {});
        }
        p.setPaused(false);
        QCOMPARE(t.repo->count(), 10);
        QCOMPARE(t.repo->recent(1, false).front().content, QStringLiteral("clip 49"));
    }

    void ignoresOwnWrites()
    {
        TestDb t;
        CapturePipeline p(*t.repo, 100, 1024);
        p.filter().noteOwnWrite(QStringLiteral("from popup"));
        p.process(QStringLiteral("from popup"), {});
        QCOMPARE(t.repo->count(), 0);
    }
};

QTEST_GUILESS_MAIN(TestPipeline)
#include "tst_pipeline.moc"
