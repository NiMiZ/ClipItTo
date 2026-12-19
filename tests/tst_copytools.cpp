// The small text tools behind the 1.7.0 menu items: what fits a copy (SmartActions), comparing two copies (TextDiff)
// and the typing-mistake match of search (NearMatch).
#include "NearMatch.h"
#include "SmartActions.h"
#include "TextDiff.h"

#include <QTest>

using namespace clipitto;
using Kind = smart::Action::Kind;

class TestCopyTools : public QObject {
    Q_OBJECT

private:
    static QList<Kind> kinds(const QString& text)
    {
        QList<Kind> out;
        for (const smart::Action& a : smart::actionsFor(text)) {
            out << a.kind;
        }
        return out;
    }

private slots:
    void aLinkAnAddressAndAPath()
    {
        const auto link = smart::actionsFor(QStringLiteral("  https://example.org/a?b=1  "));
        QCOMPARE(link.size(), 1);
        QCOMPARE(link[0], (smart::Action{Kind::OpenLink, QStringLiteral("https://example.org/a?b=1")}));
        QCOMPARE(smart::actionsFor(QStringLiteral("someone@example.org")),
                 (QList<smart::Action>{{Kind::WriteMail, QStringLiteral("someone@example.org")}}));
        QCOMPARE(kinds(QStringLiteral("C:\\work\\notes.txt")), QList<Kind>{Kind::OpenFolder});
        QCOMPARE(kinds(QStringLiteral("/home/me/notes.txt")), QList<Kind>{Kind::OpenFolder});
        // A path on another computer is never looked at: that would sign in to the server the text names.
        QVERIFY(kinds(QStringLiteral("\\\\server\\share\\notes.txt")).isEmpty());
        QVERIFY(kinds(QStringLiteral("//server/share/notes.txt")).isEmpty());
    }

    // Only the web is ever opened: a copy must not be able to start a program or a script through this menu.
    void nothingButTheWebIsOpened()
    {
        for (const char* text : {"javascript:alert(1)", "file:///C:/Windows/system32/calc.exe", "ms-settings:privacy",
                                 "ftp://example.org/a", "http://", "https:// example.org", "see https://example.org",
                                 "a@b", "two words@example.org", "a%0D%0ABcc%3Ax@example.org", "a@example.org?bcc=x@example.org",
                                 "plain words", ""}) {
            const QList<Kind> found = kinds(QString::fromLatin1(text));
            QVERIFY2(!found.contains(Kind::OpenLink) && !found.contains(Kind::WriteMail), text);
        }
        QVERIFY(kinds(QStringLiteral("https://example.org\nhttps://example.net")).isEmpty()); // one line only
        QVERIFY(kinds(QString(smart::kMaxChars + 1, QLatin1Char('1'))).isEmpty());
    }

    void aColourIsWrittenTheOtherWay()
    {
        QCOMPARE(smart::actionsFor(QStringLiteral("#ff8800")),
                 (QList<smart::Action>{{Kind::PasteColor, QStringLiteral("rgb(255, 136, 0)")}}));
        QCOMPARE(smart::actionsFor(QStringLiteral("rgb(255, 136, 0)")),
                 (QList<smart::Action>{{Kind::PasteColor, QStringLiteral("#ff8800")}}));
        QVERIFY(kinds(QStringLiteral("#ff880080")).isEmpty()); // with transparency: no single other spelling
    }

    void sums_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("result"); // empty: not a sum
        QTest::newRow("times") << "12*1.17" << "14.04";
        QTest::newRow("spaces") << " 2 + 3 * 4 " << "14";
        QTest::newRow("parentheses") << "(2+3)*4" << "20";
        QTest::newRow("division") << "10/4" << "2.5";
        QTest::newRow("minus with spaces") << "10 - 4" << "6";
        QTest::newRow("negative") << "-3*2" << "-6";
        QTest::newRow("thirds") << "1/3" << "0.3333333333";
        QTest::newRow("float noise") << "0.1+0.2" << "0.3";
        QTest::newRow("large") << "123456789*1000" << "123456789000";
        QTest::newRow("a number alone") << "42" << "";
        QTest::newRow("a date") << "19/12/2026" << "";
        QTest::newRow("an iso date") << "2026-12-19" << "";
        QTest::newRow("a phone number") << "03-555-1234" << "";
        QTest::newRow("a range") << "5-3" << "";
        QTest::newRow("by zero") << "1/0" << "";
        QTest::newRow("words") << "2 apples + 3" << "";
        QTest::newRow("open parenthesis") << "(2+3" << "";
        QTest::newRow("two operators") << "2**3" << "";
        QTest::newRow("a version") << "1.2.3+4" << "";
        QTest::newRow("empty") << "" << "";
    }

    void sums()
    {
        QFETCH(QString, text);
        QFETCH(QString, result);
        const std::optional<double> value = smart::calculate(text);
        QCOMPARE(value.has_value(), !result.isEmpty());
        if (value) {
            QCOMPARE(smart::formatNumber(*value), result);
            QVERIFY(kinds(text).contains(Kind::PasteResult));
        }
    }

    void deepParenthesesDoNotRunAway()
    {
        QVERIFY(!smart::calculate(QString(150, QLatin1Char('(')) + QStringLiteral("1+1") + QString(150, QLatin1Char(')'))));
    }

    void compareMarksTheLinesThatDiffer()
    {
        using Row = textdiff::Row;
        const auto rows = textdiff::compare(QStringLiteral("a\nb\nc\nd"), QStringLiteral("a\nx\nc\nd\ne"));
        QVERIFY(rows.has_value());
        QCOMPARE(*rows, (QList<Row>{{Row::Kind::Same, QStringLiteral("a")},
                                    {Row::Kind::Left, QStringLiteral("b")},
                                    {Row::Kind::Right, QStringLiteral("x")},
                                    {Row::Kind::Same, QStringLiteral("c")},
                                    {Row::Kind::Same, QStringLiteral("d")},
                                    {Row::Kind::Right, QStringLiteral("e")}}));
        const textdiff::Counts counts = textdiff::count(*rows);
        QCOMPARE(counts.same, 3);
        QCOMPARE(counts.left, 1);
        QCOMPARE(counts.right, 2);
    }

    void compareIgnoresTheKindOfLineEnd()
    {
        const auto rows = textdiff::compare(QStringLiteral("one\r\ntwo\r\n"), QStringLiteral("one\ntwo"));
        QVERIFY(rows.has_value());
        QCOMPARE(textdiff::count(*rows).same, 2);
        QCOMPARE(textdiff::count(*rows).left + textdiff::count(*rows).right, 0);
        QVERIFY(textdiff::compare(QString(), QString())->isEmpty());
        QCOMPARE(textdiff::count(*textdiff::compare(QString(), QStringLiteral("only\nright"))).right, 2);
    }

    void compareRefusesWhatIsTooLong()
    {
        QStringList lines;
        for (int i = 0; i <= textdiff::kMaxLines; ++i) {
            lines << QString::number(i);
        }
        QVERIFY(!textdiff::compare(lines.join(QLatin1Char('\n')), QStringLiteral("a")));
        lines.removeLast();
        QVERIFY(textdiff::compare(lines.join(QLatin1Char('\n')), QStringLiteral("a")).has_value());
    }

    void nearMatch_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("word");
        QTest::addColumn<int>("edits");
        QTest::addColumn<bool>("found");
        QTest::newRow("exact") << "please receive this" << "receive" << 1 << true;
        QTest::newRow("swapped") << "please receive this" << "recieve" << 1 << true;
        QTest::newRow("wrong letter") << "please receive this" << "recexve" << 1 << true;
        QTest::newRow("missing letter") << "please receive this" << "receve" << 1 << true;
        QTest::newRow("extra letter") << "please receive this" << "receeive" << 1 << true;
        QTest::newRow("case") << "Please RECEIVE this" << "recieve" << 1 << true;
        QTest::newRow("two mistakes, one allowed") << "please receive this" << "rexexve" << 1 << false;
        QTest::newRow("two mistakes, two allowed") << "please receive this" << "rexexve" << 2 << true;
        QTest::newRow("another word") << "please deliver this" << "recieve" << 1 << false;
        QTest::newRow("no mistakes allowed") << "please receive this" << "recieve" << 0 << false;
        QTest::newRow("empty text") << "" << "recieve" << 1 << false;
        QTest::newRow("empty word") << "text" << "" << 1 << false;
        QTest::newRow("hebrew") << "שלום עולם וברכה" << "עולמ" << 1 << true;
    }

    void nearMatch()
    {
        QFETCH(QString, text);
        QFETCH(QString, word);
        QFETCH(int, edits);
        QFETCH(bool, found);
        QCOMPARE(nearmatch::containsNear(text, word, edits), found);
    }

    void shortWordsAreNotForgiven()
    {
        QCOMPARE(nearmatch::editsAllowed(4), 0);
        QCOMPARE(nearmatch::editsAllowed(5), 1);
        QCOMPARE(nearmatch::editsAllowed(8), 1);
        QCOMPARE(nearmatch::editsAllowed(9), 2);
        QCOMPARE(nearmatch::editsAllowed(nearmatch::kMaxWordChars + 1), 0);
        QVERIFY(!nearmatch::containsNear(QString(40, QLatin1Char('a')), QString(nearmatch::kMaxWordChars + 1, QLatin1Char('a')), 2));
    }
};

QTEST_GUILESS_MAIN(TestCopyTools)
#include "tst_copytools.moc"
