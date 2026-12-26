#include "PasswordMaker.h"

#include <QHash>
#include <QSet>
#include <QTest>

#include <algorithm>

using namespace clipitto::passwordmaker;

class TestPasswordMaker : public QObject {
    Q_OBJECT

private slots:
    void everyChosenKindIsInItAndNoOther()
    {
        const auto has = [](const QString& text, auto test) { return std::any_of(text.cbegin(), text.cend(), test); };
        const auto isSymbol = [](QChar c) { return !c.isLetterOrNumber(); };
        for (const bool digits : {false, true}) {
            for (const bool symbols : {false, true}) {
                for (int i = 0; i < 300; ++i) { // the shortest: where a kind would be missing most often
                    const QString made = make({kMinLength, digits, symbols, true});
                    QCOMPARE(made.size(), kMinLength);
                    QVERIFY(has(made, [](QChar c) { return c.isLower(); }));
                    QVERIFY(has(made, [](QChar c) { return c.isUpper(); }));
                    QCOMPARE(has(made, [](QChar c) { return c.isDigit(); }), digits);
                    QCOMPARE(has(made, isSymbol), symbols);
                    QVERIFY(std::all_of(made.cbegin(), made.cend(), [](QChar c) { return c.unicode() > 32 && c.unicode() < 127; }));
                }
            }
        }
    }

    void lookAlikesOnlyWhenAskedFor()
    {
        const auto any = [](bool lookAlikes) {
            QString all;
            for (int i = 0; i < 200; ++i) {
                all += make({kMaxLength, true, true, lookAlikes});
            }
            return std::any_of(all.cbegin(), all.cend(), [](QChar c) { return QStringLiteral("Il1O0").contains(c); });
        };
        QVERIFY(!any(false));
        QVERIFY(any(true));
    }

    void theLengthIsKeptInItsLimits()
    {
        QCOMPARE(make({20}).size(), 20);
        QCOMPARE(make({1}).size(), kMinLength);
        QCOMPARE(make({100000}).size(), kMaxLength);
    }

    // Not a proof of randomness: it catches a fixed seed, and a character that is never or far too often chosen.
    void everyOneIsDifferentAndEveryCharacterIsUsed()
    {
        QSet<QString> seen;
        QHash<QChar, int> counts;
        for (int i = 0; i < 2000; ++i) {
            const QString made = make({kMaxLength, true, true, true});
            seen.insert(made);
            for (const QChar c : made) {
                ++counts[c];
            }
        }
        QCOMPARE(seen.size(), 2000);
        QCOMPARE(counts.size(), 26 + 26 + 10 + 12);
        const int expected = 2000 * kMaxLength / int(counts.size()); // about 1730; the standard deviation is about 41
        for (const int count : counts) {
            QVERIFY2(std::abs(count - expected) < expected / 4, qPrintable(QString::number(count)));
        }
    }
};

QTEST_GUILESS_MAIN(TestPasswordMaker)
#include "tst_passwordmaker.moc"
