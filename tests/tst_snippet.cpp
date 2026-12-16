#include "Snippet.h"

#include <QTest>

using namespace clipitto;

class TestSnippet : public QObject {
    Q_OBJECT

private:
    static snippet::Values values()
    {
        snippet::Values v;
        v.now = QDateTime(QDate(2026, 12, 16), QTime(9, 5, 7));
        v.locale = QLocale::c();
        v.clipboard = QStringLiteral("clip");
        return v;
    }

private slots:
    void datesAndTimes()
    {
        const auto v = values();
        QCOMPARE(*snippet::fill(QStringLiteral("{date:yyyy-MM-dd} {time:HH:mm:ss}"), v), QStringLiteral("2026-12-16 09:05:07"));
        QCOMPARE(*snippet::fill(QStringLiteral("{date}|{time}"), v),
                 v.locale.toString(v.now.date(), QLocale::ShortFormat) + QLatin1Char('|')
                     + v.locale.toString(v.now.time(), QLocale::ShortFormat));
        QCOMPARE(*snippet::fill(QStringLiteral("{date:}"), v), v.locale.toString(v.now.date(), QLocale::ShortFormat));
    }

    void whatIsFilledInIsNotSearchedAgain()
    {
        auto v = values();
        v.clipboard = QStringLiteral("{date} {ask:Name}");
        v.answers.insert(QStringLiteral("Name"), QStringLiteral("{clipboard}"));
        QCOMPARE(*snippet::fill(QStringLiteral("[{clipboard}] [{ask:Name}]"), v),
                 QStringLiteral("[{date} {ask:Name}] [{clipboard}]"));
    }

    void otherBracesStay()
    {
        const auto v = values();
        for (const char* text : {"{\"a\": {\"b\": 1}}", "{name}", "{Date}", "{clipboard:x}", "{date", "{ask:a\nb}", "${dates}", ""}) {
            const QString s = QString::fromLatin1(text);
            QCOMPARE(*snippet::fill(s, v), s);
            QVERIFY2(!snippet::hasPlaceholders(s), text);
        }
        QCOMPARE(*snippet::fill(QStringLiteral("{\"at\": \"{date:yyyy}\"}"), v), QStringLiteral("{\"at\": \"2026\"}"));
    }

    void aNameIsAskedOnce()
    {
        const QString text = QStringLiteral("Hi {ask:Name}, {ask: Name }: {ask:City} {ask} {clipboard}");
        const snippet::Needs needs = snippet::needs(text);
        QVERIFY(needs.clipboard);
        QCOMPARE(needs.questions, (QStringList{QStringLiteral("Name"), QStringLiteral("City"), QString()}));
        auto v = values();
        v.answers = {{QStringLiteral("Name"), QStringLiteral("Dana")}, {QString(), QStringLiteral("x")}};
        QCOMPARE(*snippet::fill(text, v), QStringLiteral("Hi Dana, Dana:  x clip")); // City was left empty
    }

    void aHugeResultIsRefused()
    {
        auto v = values();
        v.clipboard = QString(2'000'000, QLatin1Char('x'));
        QVERIFY(snippet::fill(QStringLiteral("{clipboard}{clipboard}"), v));
        QVERIFY(!snippet::fill(QStringLiteral("{clipboard}").repeated(1000), v));
    }

    void moreNamesThanAreAskedForStay()
    {
        QString text;
        for (int i = 0; i <= snippet::kMaxQuestions; ++i) {
            text += QStringLiteral("{ask:n%1}").arg(i);
        }
        QCOMPARE(snippet::needs(text).questions.size(), qsizetype(snippet::kMaxQuestions));
        QCOMPARE(*snippet::fill(text, values()), QStringLiteral("{ask:n%1}").arg(snippet::kMaxQuestions));
    }
};

QTEST_GUILESS_MAIN(TestSnippet)
#include "tst_snippet.moc"
