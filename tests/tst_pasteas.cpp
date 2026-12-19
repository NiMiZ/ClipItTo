#include "PasteAs.h"

#include <QSet>
#include <QTest>

using namespace clipitto::pasteas;

class TestPasteAs : public QObject {
    Q_OBJECT

private:
    static QStringList ids(const QList<Choice>& c)
    {
        QStringList out;
        for (const Choice& x : c) {
            out << (x.shown ? x.id : QLatin1Char('-') + x.id);
        }
        return out;
    }

private slots:
    void idsAreUniqueAndStable()
    {
        for (const QList<Item>& items : {textItems(), pictureItems()}) {
            QSet<QString> seen;
            for (const Item& i : items) {
                QVERIFY(!i.id.isEmpty());
                QVERIFY(!seen.contains(i.id));
                seen.insert(i.id);
            }
        }
        const QList<Item> text = textItems();
        QCOMPARE(text.first().id, QStringLiteral("smart")); // what fits the copy: only offered for a link, a path, a sum…
        QCOMPARE(text.at(1).id, QStringLiteral("upper"));
        QCOMPARE(text.at(text.size() - 7).id, QStringLiteral("layout"));
        QCOMPARE(text.at(text.size() - 6).id, QStringLiteral("translate"));
        QCOMPARE(text.at(text.size() - 5).id, QStringLiteral("rich")); // offered only for a copy that has a formatted version
        QCOMPARE(text.at(text.size() - 4).id, QStringLiteral("number")); // offered only for a copy that is a number
        QCOMPARE(text.at(text.size() - 3).id, QStringLiteral("edit"));
        QCOMPARE(text.at(text.size() - 2).id, QStringLiteral("type")); // offered only where keys can be sent
        QCOMPARE(text.last().id, QStringLiteral("once")); // Paste once, a toggle
        QCOMPARE(text.size(), 21);
        QCOMPARE(pictureItems().size(), 5);
        QCOMPARE(pictureItems().last().id, QStringLiteral("once"));
    }

    void emptySettingIsTheDefault()
    {
        const QList<Item> items = textItems();
        QCOMPARE(resolve(QString(), items).size(), items.size());
        QVERIFY(resolve(QStringLiteral("  "), items).first() == (Choice{QStringLiteral("smart"), true}));
        QCOMPARE(serialize(resolve(QString(), items), items), QString());
        // Only unknown ids: also the default.
        QCOMPARE(serialize(resolve(QStringLiteral("nope,zzz"), items), items), QString());
    }

    void orderHidingAndNewItems()
    {
        const QList<Item> items = pictureItems();
        const QList<Choice> c = resolve(QStringLiteral("pic_paste, -pic_text,bogus,pic_paste"), items);
        QCOMPARE(ids(c), (QStringList{"pic_paste", "-pic_text", "pic_changed", "pic_translate", "once"}));
        QCOMPARE(shownIds(QStringLiteral("pic_paste,-pic_text"), items),
                 (QStringList{"pic_paste", "pic_changed", "pic_translate", "once"}));
        QCOMPARE(serialize(c, items), QStringLiteral("pic_paste,-pic_text,pic_changed,pic_translate,once"));
        QVERIFY(resolve(serialize(c, items), items) == c); // round trip
    }

    void everythingHidden()
    {
        const QList<Item> items = pictureItems();
        QList<Choice> c = resolve(QString(), items);
        for (Choice& x : c) {
            x.shown = false;
        }
        const QString s = serialize(c, items);
        QVERIFY(!s.isEmpty());
        QVERIFY(shownIds(s, items).isEmpty());
    }

    void mnemonicsStayUnique()
    {
        QCOMPARE(uniqueMnemonics({"&Alpha", "B&eta", "&aardvark", "plain", "Tr&ee"}),
                 (QStringList{"&Alpha", "B&eta", "aardvark", "plain", "Tree"}));
        QCOMPARE(plain(QStringLiteral("Tran&slate && more")), QStringLiteral("Translate & more"));
    }
};

QTEST_GUILESS_MAIN(TestPasteAs)
#include "tst_pasteas.moc"
