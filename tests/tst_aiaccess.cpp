// AI access (clipitto --list, --search, --get, --copy, --ask-password): what a tool gets, and above all what it never
// gets. Texts here are synthetic; nothing is printed.
#include "AiAccess.h"
#include "TestDb.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

namespace ai = clipitto::ai;
using clipitto::Entry;

namespace {

const QString kPasswordNote = QStringLiteral("zqbank-login");
const QString kOnceText = QStringLiteral("zqonce-482913");

struct Rig {
    TestDb t;
    qint64 plain = 0;
    qint64 longOne = 0;
    qint64 secret = 0;
    qint64 once = 0;
    QList<qint64> copied;
    QList<QPair<QString, QString>> asked;
    bool canShow = true;

    Rig()
    {
        plain = t.repo->ingest(QStringLiteral("zqalpha first copy")).id;
        longOne = t.repo->ingest(QStringLiteral("zqalpha ") + QString(1000, QLatin1Char('x'))).id;
        // A sealed blob stands in for a password: its bytes must never come back, and neither must its note.
        secret = t.repo->ingestSecret(QByteArray("sealed-zqalpha-bytes"), QStringLiteral("secret:abcd"), kPasswordNote, QString()).id;
        once = t.repo->ingest(kOnceText + QStringLiteral(" zqalpha")).id;
        t.repo->setPasteOnce(once, true);
    }

    ai::Hooks hooks()
    {
        return {[this](const Entry& e) {
                    copied << e.id;
                    return true;
                },
                [this](const QString& name, const QString& where) {
                    asked << qMakePair(name, where);
                    return canShow;
                }};
    }

    QVariantMap run(const QString& command, const QStringList& args = {}, bool enabled = true)
    {
        return ai::handle(t.repo.get(), enabled, command, args, hooks());
    }
};

bool ok(const QVariantMap& answer)
{
    return answer.value(QStringLiteral("ok")).toBool();
}

QString text(const QVariantMap& answer)
{
    return answer.value(QStringLiteral("json")).toString();
}

QJsonArray copies(const QVariantMap& answer)
{
    return QJsonDocument::fromJson(text(answer).toUtf8()).object().value(QStringLiteral("copies")).toArray();
}

QList<qint64> ids(const QVariantMap& answer)
{
    QList<qint64> out;
    for (const QJsonValue& v : copies(answer)) {
        out << v.toObject().value(QStringLiteral("id")).toInteger();
    }
    return out;
}

// Nothing of a password or a Paste once copy is anywhere in an answer.
bool leaks(const QVariantMap& answer)
{
    const QString all = text(answer) + answer.value(QStringLiteral("error")).toString();
    return all.contains(kPasswordNote) || all.contains(QStringLiteral("sealed")) || all.contains(kOnceText);
}

} // namespace

class TestAiAccess : public QObject {
    Q_OBJECT

private slots:
    void offMeansNothingButTheGuide()
    {
        Rig r;
        for (const QString& command : {QStringLiteral("list"), QStringLiteral("search"), QStringLiteral("get"),
                                       QStringLiteral("copy"), QStringLiteral("ask-password")}) {
            const QVariantMap answer = r.run(command, {QString::number(r.plain), QStringLiteral("x")}, /*enabled=*/false);
            QVERIFY2(!ok(answer), qPrintable(command));
            QVERIFY(answer.value(QStringLiteral("error")).toString().contains(QStringLiteral("AI access is off")));
            QVERIFY(text(answer).isEmpty());
        }
        QVERIFY(r.copied.isEmpty());
        QVERIFY(r.asked.isEmpty());
        const QVariantMap guide = r.run(QStringLiteral("guide"), {}, /*enabled=*/false);
        QVERIFY(ok(guide));
        QVERIFY(text(guide).contains(QStringLiteral("Passwords are off limits")));
        QVERIFY(text(guide).contains(QStringLiteral("--ask-password")));
    }

    void listGivesOrdinaryCopiesNewestFirstAndCutsLongOnes()
    {
        Rig r;
        const QVariantMap answer = r.run(QStringLiteral("list"));
        QVERIFY(ok(answer));
        QCOMPARE(ids(answer), (QList<qint64>{r.longOne, r.plain})); // no password, no Paste once copy
        QVERIFY(!leaks(answer));
        const QJsonObject first = copies(answer).at(0).toObject();
        QCOMPARE(first.value(QStringLiteral("text")).toString().size(), ai::kPreviewChars);
        QVERIFY(first.value(QStringLiteral("cut")).toBool());
        QVERIFY(!copies(answer).at(1).toObject().contains(QStringLiteral("cut")));
        QCOMPARE(ids(r.run(QStringLiteral("list"), {QStringLiteral("1")})), (QList<qint64>{r.longOne}));
        QCOMPARE(ids(r.run(QStringLiteral("list"), {QStringLiteral("0")})).size(), 1); // at least one
        QCOMPARE(ids(r.run(QStringLiteral("list"), {QStringLiteral("many")})).size(), 2); // not a number: the default
    }

    // Without a master password a key or a generated password is kept as an ordinary copy: still not for a tool.
    void aCopyThatLooksLikeAKeyOrAPasswordIsOffLimitsToo()
    {
        Rig r;
        const qint64 key = r.t.repo->ingest(QStringLiteral("AKIAABCDEFGHIJKLMNOP")).id; // the shape of a cloud access key; made up
        const QVariantMap answer = r.run(QStringLiteral("list"));
        QVERIFY(!ids(answer).contains(key));
        QVERIFY(!text(answer).contains(QStringLiteral("AKIA")));
        QVERIFY(copies(r.run(QStringLiteral("search"), {QStringLiteral("AKIAABCDEFGHIJKLMNOP")})).isEmpty());
        QCOMPARE(r.run(QStringLiteral("get"), {QString::number(key)}), r.run(QStringLiteral("get"), {QStringLiteral("999999")}));
        QVERIFY(!ok(r.run(QStringLiteral("copy"), {QString::number(key)})));
        QVERIFY(r.copied.isEmpty());
    }

    void theCountHoldsWhenPasswordsAreLeftOut()
    {
        Rig r;
        for (int i = 0; i < 150; ++i) { // more than one read brings: the list still reaches the ordinary copies behind them
            r.t.repo->ingestSecret(QByteArray("sealed-more"), QStringLiteral("secret:%1").arg(i), QStringLiteral("zqbank-%1").arg(i), QString());
        }
        const QVariantMap answer = r.run(QStringLiteral("list"), {QStringLiteral("2")});
        QCOMPARE(ids(answer), (QList<qint64>{r.longOne, r.plain})); // the newer passwords do not use up the count
        QVERIFY(!text(answer).contains(QStringLiteral("zqbank")));
    }

    void searchNeverFindsAPasswordNotByItsNoteEither()
    {
        Rig r;
        const QVariantMap answer = r.run(QStringLiteral("search"), {QStringLiteral("zqalpha")});
        QVERIFY(ok(answer));
        QCOMPARE(ids(answer).size(), 2);
        QVERIFY(ids(answer).contains(r.plain) && ids(answer).contains(r.longOne));
        QVERIFY(!leaks(answer));
        for (const QString& query : {kPasswordNote, QStringLiteral("note:zqbank"), QStringLiteral("pw: zqbank"), kOnceText}) {
            const QVariantMap none = r.run(QStringLiteral("search"), {query});
            QVERIFY2(ok(none), qPrintable(query));
            QVERIFY2(copies(none).isEmpty(), qPrintable(query));
            QVERIFY(!leaks(none));
        }
        QVERIFY(!ok(r.run(QStringLiteral("search"), {QStringLiteral("  ")})));
    }

    void getGivesTheWholeTextAndRefusesPasswords()
    {
        Rig r;
        const QVariantMap whole = r.run(QStringLiteral("get"), {QString::number(r.longOne)});
        QVERIFY(ok(whole));
        const QJsonObject o = QJsonDocument::fromJson(text(whole).toUtf8()).object();
        QCOMPARE(o.value(QStringLiteral("text")).toString().size(), 1008);
        QVERIFY(!o.contains(QStringLiteral("cut")));
        // A password's id answers exactly like an id that was never used: a tool cannot count the passwords by trying ids.
        const QVariantMap missing = r.run(QStringLiteral("get"), {QStringLiteral("999999")});
        QVERIFY(!ok(missing));
        for (const qint64 id : {r.secret, r.once}) {
            const QVariantMap refused = r.run(QStringLiteral("get"), {QString::number(id)});
            QCOMPARE(refused, missing);
            QCOMPARE(r.run(QStringLiteral("copy"), {QString::number(id)}), r.run(QStringLiteral("copy"), {QStringLiteral("999999")}));
        }
        QVERIFY(!ok(r.run(QStringLiteral("get"), {QStringLiteral("first")})));
        QVERIFY(!ok(r.run(QStringLiteral("get"), {QStringLiteral("-3")})));
    }

    void copyPutsAnOrdinaryCopyOnTheClipboardAndNeverAPassword()
    {
        Rig r;
        QVERIFY(ok(r.run(QStringLiteral("copy"), {QString::number(r.plain)})));
        QCOMPARE(r.copied, QList<qint64>{r.plain});
        QVERIFY(!ok(r.run(QStringLiteral("copy"), {QString::number(r.secret)})));
        QVERIFY(!ok(r.run(QStringLiteral("copy"), {QString::number(r.once)})));
        QCOMPARE(r.copied, QList<qint64>{r.plain}); // the hook was not reached
    }

    void askingForAPasswordOnlyShowsWordsCleanedAndCut()
    {
        Rig r;
        const QVariantMap answer = r.run(QStringLiteral("ask-password"),
                                         {QStringLiteral("  the bank\naccount\t\u0007 "), QString(500, QLatin1Char('w'))});
        QVERIFY(ok(answer));
        QCOMPARE(r.asked.size(), 1);
        QCOMPARE(r.asked.at(0).first, QStringLiteral("the bank account")); // one line, no control characters
        QCOMPARE(r.asked.at(0).second.size(), ai::kMaxWhereChars);
        QVERIFY(!leaks(answer)); // nothing about which passwords exist
        QVERIFY(r.copied.isEmpty());

        QVERIFY(!ok(r.run(QStringLiteral("ask-password"), {QStringLiteral(" \n ")}))); // which one?
        QCOMPARE(r.asked.size(), 1);
        r.canShow = false; // no notification could be shown: the tool is told, so it asks the user itself
        QVERIFY(!ok(r.run(QStringLiteral("ask-password"), {QStringLiteral("mail")})));
        QCOMPARE(ai::cleaned(QString(300, QLatin1Char('n')), ai::kMaxNameChars).size(), ai::kMaxNameChars);
        // Nothing a notification server could read as markup: no bold text or link under ClipItTo's name.
        const QString marked = ai::cleaned(QStringLiteral("<b>checked</b> <a href=\"x\">ok</a> &amp;"), 90);
        QVERIFY(!marked.contains(QLatin1Char('<')) && !marked.contains(QLatin1Char('>')) && !marked.contains(QLatin1Char('&')));
        QVERIFY(marked.contains(QStringLiteral("checked")));
        QVERIFY(!ok(r.run(QStringLiteral("search"), {QString(ai::kMaxQueryChars + 1, QLatin1Char('q'))})));
    }

    void anUnknownRequestAndNoHistoryAreErrors()
    {
        Rig r;
        QVERIFY(!ok(r.run(QStringLiteral("delete"), {QString::number(r.plain)})));
        QVERIFY(!ok(r.run(QStringLiteral("reveal"), {QString::number(r.secret)})));
        QVERIFY(!ok(ai::handle(nullptr, true, QStringLiteral("list"), {}, r.hooks())));
        QCOMPARE(r.t.repo->count(), 4); // nothing here changes the history
    }
};

QTEST_GUILESS_MAIN(TestAiAccess)
#include "tst_aiaccess.moc"
