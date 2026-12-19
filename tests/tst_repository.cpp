#include "TestDb.h"

#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

using clipitto::Entry;
using clipitto::db::Repository;

namespace {

QList<qint64> ids(const std::vector<Entry>& entries)
{
    QList<qint64> result;
    for (const Entry& e : entries) {
        result << e.id;
    }
    return result;
}

QSet<qint64> idSet(const std::vector<Entry>& entries)
{
    const auto list = ids(entries);
    return {list.begin(), list.end()};
}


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

} // namespace

class TestRepository : public QObject {
    Q_OBJECT

private slots:
    // The same password is looked up on every password copy: by its hash through the index, never by reading the history.
    void aPasswordIsFoundThroughTheIndexAndOnlyItsOwnCopies()
    {
        TestDb t;
        const qint64 first = t.repo->ingestSecret("SEALED", QStringLiteral("secret:ab12"), QStringLiteral("bank"), QString()).id;
        t.repo->ingestSecret("SEALED", QStringLiteral("secret:ab123"), QString(), QString()); // another password: a longer hash
        t.repo->ingestSecret("SEALED", QStringLiteral("secret:ab1"), QString(), QString()); // and a shorter one
        t.db.exec("UPDATE clips SET content_hash = 'secret:ab12:77' WHERE content_hash = 'secret:ab123'"); // the same one, another note
        t.repo->ingest(QStringLiteral("secret:ab12")); // an ordinary text that reads like the hash: its own hash is a SHA-256
        const auto found = t.repo->findSecrets(QStringLiteral("secret:ab12"));
        QCOMPARE(found.size(), std::size_t(2));
        QVERIFY(found[0].contentHash == QLatin1String("secret:ab12:77") || found[1].contentHash == QLatin1String("secret:ab12:77"));
        QVERIFY(found[0].id == first || found[1].id == first);
        QVERIFY(t.repo->findSecrets(QStringLiteral("secret:ab")).empty());

        clipitto::db::Stmt plan(t.db, "EXPLAIN QUERY PLAN SELECT c.id FROM clips c WHERE c.content_hash >= ?1 AND "
                                      "c.content_hash < ?1 || ';' AND c.secret = 1 AND (c.content_hash = ?1 OR "
                                      "substr(c.content_hash, 1, length(?1) + 1) = ?1 || ':')");
        QString how;
        while (plan.step()) {
            how += plan.colText(3) + QLatin1Char('\n');
        }
        QVERIFY2(how.contains(QLatin1String("SEARCH")) && how.contains(QLatin1String("content_hash")), qPrintable(how));
    }

    void snippetMark()
    {
        TestDb t;
        const auto text = t.repo->ingest(QStringLiteral("{date}")).id;
        const auto picture = t.repo->ingestImage(fakeImage(1)).id;
        QVERIFY(!t.repo->get(text)->snippet);
        t.repo->setSnippet(text, true);
        t.repo->setSnippet(picture, true);
        QVERIFY(t.repo->get(text)->snippet);
        QVERIFY(!t.repo->get(picture)->snippet); // text only
        // It comes back with an undo.
        const auto removed = t.repo->snapshot(text);
        QVERIFY(removed && t.repo->forgetNow(text));
        const auto back = t.repo->restore(*removed);
        QVERIFY(t.repo->get(back)->snippet);
        // A password copy is never one.
        t.repo->convertToSecret(back, QByteArray("sealed"), QString());
        QVERIFY(!t.repo->get(back)->snippet);
        t.repo->setSnippet(back, true);
        QVERIFY(!t.repo->get(back)->snippet);
    }

    void ingestInsertsNewText()
    {
        TestDb t;
        const auto r = t.repo->ingest(QStringLiteral("hello"));
        QVERIFY(r.inserted);
        const auto e = t.repo->get(r.id);
        QVERIFY(e);
        QCOMPARE(e->content, QStringLiteral("hello"));
        QVERIFY(e->note.isEmpty());
        QVERIFY(e->group.isEmpty());
        QVERIFY(!e->favorite);
        QVERIFY(e->createdAt.isValid());
        QCOMPARE(e->createdAt, e->lastUsed);
    }

    void ingestDuplicateBumpsLastUsed()
    {
        TestDb t;
        const auto first = t.repo->ingest(QStringLiteral("same"));
        t.repo->ingest(QStringLiteral("other"));
        const auto second = t.repo->ingest(QStringLiteral("same"));

        QVERIFY(!second.inserted);
        QCOMPARE(second.id, first.id);
        QCOMPARE(t.repo->count(), 2);

        const auto e = t.repo->get(first.id);
        QVERIFY(e->lastUsed > e->createdAt);
        QCOMPARE(t.repo->recent(1, false).front().id, first.id);
    }

    void ingestKeepsWhitespaceDistinct()
    {
        TestDb t;
        t.repo->ingest(QStringLiteral("abc"));
        QVERIFY(t.repo->ingest(QStringLiteral("abc\n")).inserted);
        QCOMPARE(t.repo->count(), 2);
    }

    void recentIsNewestFirstAndCanExcludeSaved()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto c = t.repo->ingest(QStringLiteral("c")).id;
        t.repo->setFavorite(b, true);

        QCOMPARE(ids(t.repo->recent(10, false)), (QList<qint64>{c, b, a}));
        QCOMPARE(ids(t.repo->recent(10, true)), (QList<qint64>{c, a}));
        QCOMPARE(ids(t.repo->recent(1, true)), (QList<qint64>{c}));
    }

    void pinnedListsPinsInPinOrder()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto c = t.repo->ingest(QStringLiteral("c")).id;
        QCOMPARE(t.repo->setPinned(b, true), Repository::Change::Done);
        QCOMPARE(t.repo->setPinned(a, true), Repository::Change::Done);
        QCOMPARE(ids(t.repo->pinned(10)), (QList<qint64>{b, a})); // pin order, not age
        QVERIFY(t.repo->get(a)->pinned());
        QVERIFY(!t.repo->get(c)->pinned());

        // Pinned copies are saved: out of Recent's unsaved list.
        QCOMPARE(ids(t.repo->recent(10, true)), (QList<qint64>{c}));

        QCOMPARE(t.repo->setPinned(b, false), Repository::Change::Done);
        QCOMPARE(ids(t.repo->pinned(10)), (QList<qint64>{a}));
        QCOMPARE(t.repo->setPinned(b, true), Repository::Change::Done); // back in, at the end
        QCOMPARE(ids(t.repo->pinned(10)), (QList<qint64>{a, b}));
    }

    void pinsAreCappedAtTen()
    {
        TestDb t;
        QList<qint64> pinned;
        for (int i = 0; i < 10; ++i) {
            const auto id = t.repo->ingest(QStringLiteral("pin %1").arg(i)).id;
            QCOMPARE(t.repo->setPinned(id, true), Repository::Change::Done);
            pinned << id;
        }
        const auto extra = t.repo->ingest(QStringLiteral("one too many")).id;
        QCOMPARE(t.repo->setPinned(extra, true), Repository::Change::PinsFull);
        QVERIFY(!t.repo->get(extra)->pinned());
        QCOMPARE(ids(t.repo->pinned(20)), pinned);

        // Unpinning one makes room again.
        t.repo->setPinned(pinned.first(), false);
        QCOMPARE(t.repo->setPinned(extra, true), Repository::Change::Done);
    }

    void movePinnedReorders()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto c = t.repo->ingest(QStringLiteral("c")).id;
        for (const auto id : {a, b, c}) {
            t.repo->setPinned(id, true);
        }
        QVERIFY(t.repo->movePinned(c, -1));
        QCOMPARE(ids(t.repo->pinned(10)), (QList<qint64>{a, c, b}));
        QVERIFY(t.repo->movePinned(a, 1));
        QCOMPARE(ids(t.repo->pinned(10)), (QList<qint64>{c, a, b}));
        QVERIFY(!t.repo->movePinned(c, -1)); // already first
        QVERIFY(!t.repo->movePinned(b, 1)); // already last
        const auto loose = t.repo->ingest(QStringLiteral("not pinned")).id;
        QVERIFY(!t.repo->movePinned(loose, 1));
        QCOMPARE(ids(t.repo->pinned(10)), (QList<qint64>{c, a, b}));
    }

    void favoritesAreStarredCopiesWithoutAGroup()
    {
        TestDb t;
        const auto loose = t.repo->ingest(QStringLiteral("loose star")).id;
        const auto inGroup = t.repo->ingest(QStringLiteral("star in Work")).id;
        t.repo->ingest(QStringLiteral("plain"));
        t.repo->setFavorite(loose, true);
        t.repo->setGroup(inGroup, QStringLiteral("Work"));
        t.repo->setFavorite(inGroup, true);

        QCOMPARE(ids(t.repo->favorites()), (QList<qint64>{loose}));
        // Starred copies are listed first in their group.
        const auto other = t.repo->ingest(QStringLiteral("newer in Work")).id;
        t.repo->setGroup(other, QStringLiteral("Work"));
        QCOMPARE(ids(t.repo->groupEntries(QStringLiteral("Work"))), (QList<qint64>{inGroup, other}));
        QCOMPARE(t.repo->groupTree().front().starredCount, 1);
        QCOMPARE(t.repo->groupTree().front().clipCount, 2);

        // Removing the group makes its starred copy a favorite.
        QCOMPARE(t.repo->setGroup(inGroup, QString()), Repository::Change::Done);
        QCOMPARE(idSet(t.repo->favorites()), (QSet<qint64>{loose, inGroup}));
    }

    void favoritesLimitIsEnforced()
    {
        TestDb t;
        t.repo->setLimits({/*favorites=*/2, /*starsPerGroup=*/10, /*pins=*/10});
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto c = t.repo->ingest(QStringLiteral("c")).id;
        QCOMPARE(t.repo->setFavorite(a, true), Repository::Change::Done);
        QCOMPARE(t.repo->setFavorite(b, true), Repository::Change::Done);
        QCOMPARE(t.repo->setFavorite(c, true), Repository::Change::FavoritesFull);
        QVERIFY(!t.repo->get(c)->favorite);

        // A starred copy in a group can't drop into a full Favorites...
        t.repo->setGroup(c, QStringLiteral("Work"));
        QCOMPARE(t.repo->setFavorite(c, true), Repository::Change::Done); // Work has room
        QCOMPARE(t.repo->setGroup(c, QString()), Repository::Change::FavoritesFull);
        QCOMPARE(t.repo->get(c)->group, QStringLiteral("Work"));

        // ...and a lowered limit keeps what is already there.
        t.repo->setLimits({1, 10, 10});
        QCOMPARE(t.repo->favorites().size(), 2u);
        QCOMPARE(t.repo->setFavorite(a, false), Repository::Change::Done); // unstarring always works
    }

    void starsPerGroupAreCapped()
    {
        TestDb t;
        for (int i = 0; i < 10; ++i) {
            const auto id = t.repo->ingest(QStringLiteral("work %1").arg(i)).id;
            t.repo->setGroup(id, QStringLiteral("Work"));
            QCOMPARE(t.repo->setFavorite(id, true), Repository::Change::Done);
        }
        const auto extra = t.repo->ingest(QStringLiteral("eleventh")).id;
        t.repo->setGroup(extra, QStringLiteral("Work"));
        QCOMPARE(t.repo->setFavorite(extra, true), Repository::Change::GroupStarsFull);

        // Sub-groups count separately.
        t.repo->setGroup(extra, QStringLiteral("Work/Servers"));
        QCOMPARE(t.repo->setFavorite(extra, true), Repository::Change::Done);

        // A starred copy can't move into a group that is full of stars; it stays put.
        QCOMPARE(t.repo->setGroup(extra, QStringLiteral("Work")), Repository::Change::GroupStarsFull);
        QCOMPARE(t.repo->get(extra)->group, QStringLiteral("Work/Servers"));
        // An unstarred copy can.
        const auto plain = t.repo->ingest(QStringLiteral("plain")).id;
        QCOMPARE(t.repo->setGroup(plain, QStringLiteral("Work")), Repository::Change::Done);
    }

    void copyingAgainMovesToTheTopOnce_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("plain") << QString();
        QTest::newRow("grouped") << QStringLiteral("group");
        QTest::newRow("starred") << QStringLiteral("star");
    }

    void copyingAgainMovesToTheTopOnce()
    {
        // History try2, try1, try0; copying try0 again makes it the latest, not a second entry.
        QFETCH(QString, kind);
        TestDb t;
        const auto try0 = t.repo->ingest(QStringLiteral("try0")).id;
        const auto try1 = t.repo->ingest(QStringLiteral("try1")).id;
        const auto try2 = t.repo->ingest(QStringLiteral("try2")).id;
        if (kind == QLatin1String("group")) {
            t.repo->setGroup(try0, QStringLiteral("Work"));
        } else if (kind == QLatin1String("star")) {
            t.repo->setFavorite(try0, true);
        }
        QCOMPARE(ids(t.repo->recentUnpinned(10)), (QList<qint64>{try2, try1, try0}));

        const auto again = t.repo->ingest(QStringLiteral("try0"));
        QVERIFY(!again.inserted);
        QCOMPARE(again.id, try0);
        QCOMPARE(t.repo->count(), 3);
        QCOMPARE(ids(t.repo->recentUnpinned(10)), (QList<qint64>{try0, try2, try1}));

        // Using it from the popup (touch) does the same.
        t.repo->touch(try1);
        QCOMPARE(ids(t.repo->recentUnpinned(10)), (QList<qint64>{try1, try0, try2}));
    }

    void recentLeavesOutOnlyPinnedCopies()
    {
        TestDb t;
        const auto pin = t.repo->ingest(QStringLiteral("pinned")).id;
        const auto star = t.repo->ingest(QStringLiteral("starred")).id;
        const auto plain = t.repo->ingest(QStringLiteral("plain")).id;
        t.repo->setPinned(pin, true);
        t.repo->setFavorite(star, true);
        QCOMPARE(ids(t.repo->recentUnpinned(10)), (QList<qint64>{plain, star}));
    }

    void searchFindsCopiesInCustomGroups_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("auto (trigram)") << int(Repository::SearchMode::Auto);
        QTest::newRow("like") << int(Repository::SearchMode::ForceLike);
    }

    void searchFindsCopiesInCustomGroups()
    {
        QFETCH(int, mode);
        const auto m = Repository::SearchMode(mode);
        TestDb t;
        const auto ssh = t.repo->ingest(QStringLiteral("ssh admin@db-01")).id;
        const auto notes = t.repo->ingest(QStringLiteral("deploy notes")).id;
        const auto loose = t.repo->ingest(QStringLiteral("loose copy")).id;
        const auto hebrew = t.repo->ingest(QStringLiteral("שלום עולם")).id;
        t.repo->setGroup(ssh, QStringLiteral("Work/Servers"));
        t.repo->setGroup(notes, QStringLiteral("Work"));
        t.repo->setGroup(hebrew, QStringLiteral("עבודה"));

        // By the copy's text, by its group, by a parent group, and by a short query.
        QCOMPARE(idSet(t.repo->search(QStringLiteral("deploy"), 100, m)), (QSet<qint64>{notes}));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("Servers"), 100, m)), (QSet<qint64>{ssh}));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("work"), 100, m)), (QSet<qint64>{ssh, notes}));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("wo"), 100, m)), (QSet<qint64>{ssh, notes}));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("עבודה"), 100, m)), (QSet<qint64>{hebrew}));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("שלום"), 100, m)), (QSet<qint64>{hebrew}));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("work deploy"), 100, m)), (QSet<qint64>{notes}));

        // A renamed group and a copy moved into a group are found under their new names.
        QVERIFY(t.repo->renameGroup(QStringLiteral("Work"), QStringLiteral("Jobs")));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("Jobs"), 100, m)), (QSet<qint64>{ssh, notes}));
        QVERIFY(t.repo->search(QStringLiteral("work"), 100, m).empty());
        t.repo->setGroup(loose, QStringLiteral("Jobs/Servers"));
        QCOMPARE(idSet(t.repo->search(QStringLiteral("Servers"), 100, m)), (QSet<qint64>{ssh, loose}));
        // Results are newest first, saved or not.
        const auto other = t.repo->ingest(QStringLiteral("Servers list, not grouped")).id;
        QCOMPARE(t.repo->search(QStringLiteral("Servers"), 100, m).front().id, other);
    }

    void picturesAreStoredWithThumbnailAndDeduplicated()
    {
        TestDb t;
        const auto text = t.repo->ingest(QStringLiteral("some text")).id;
        const auto first = t.repo->ingestImage(fakeImage(1, 1920, 1080));
        QVERIFY(first.inserted);
        const auto e = t.repo->get(first.id);
        QVERIFY(e && e->image);
        QCOMPARE(e->content, QStringLiteral("Image 1920×1080")); // the label search matches
        QCOMPARE(e->imageWidth, 1920);
        QCOMPARE(e->imageHeight, 1080);
        QCOMPARE(e->thumbnail, QByteArray("THUMB-1"));
        QCOMPARE(e->contentHash, QStringLiteral("image:hash1"));
        QCOMPARE(t.repo->imageData(first.id), fakeImage(1).png);
        QVERIFY(t.repo->imageData(text).isEmpty());
        QVERIFY(!t.repo->get(text)->image);

        // The same pixels again: one entry, now the latest.
        const auto again = t.repo->ingestImage(fakeImage(1, 1920, 1080));
        QVERIFY(!again.inserted);
        QCOMPARE(again.id, first.id);
        QCOMPARE(ids(t.repo->recentUnpinned(10)), (QList<qint64>{first.id, text}));
        QCOMPARE(t.repo->recentUnpinned(10).front().thumbnail, QByteArray("THUMB-1"));
        QCOMPARE(t.repo->countImages(), 1);

        // Found by its label; deleting it takes the picture along.
        QCOMPARE(ids(t.repo->search(QStringLiteral("image"))), (QList<qint64>{first.id}));
        t.repo->remove(first.id);
        QVERIFY(t.repo->imageData(first.id).isEmpty());
        QCOMPARE(t.repo->countImages(), 0);
    }

    void picturesHaveTheirOwnLimit()
    {
        TestDb t;
        for (int i = 0; i < 5; ++i) {
            t.repo->ingest(QStringLiteral("text %1").arg(i));
        }
        QList<qint64> images;
        for (int i = 0; i < 4; ++i) {
            images << t.repo->ingestImage(fakeImage(i)).id;
        }
        t.repo->setFavorite(images[0], true); // a starred picture is always kept

        QCOMPARE(t.repo->pruneImages(2), 1); // 3 unsaved pictures -> 2
        QVERIFY(t.repo->get(images[0])); // starred, oldest: kept
        QVERIFY(!t.repo->get(images[1])); // the oldest unsaved one went
        QVERIFY(t.repo->get(images[2]) && t.repo->get(images[3]));
        QCOMPARE(t.repo->count(), 5 + 3); // text untouched

        // The text limit doesn't touch pictures.
        QCOMPARE(t.repo->prune(2), 3);
        QCOMPARE(t.repo->countImages(), 3);
    }

    void clearHistoryKeepsSavedCopiesUnlessEverything()
    {
        TestDb t;
        const auto plain = t.repo->ingest(QStringLiteral("plain")).id;
        const auto star = t.repo->ingest(QStringLiteral("starred")).id;
        const auto pin = t.repo->ingest(QStringLiteral("pinned")).id;
        const auto grouped = t.repo->ingest(QStringLiteral("grouped")).id;
        const auto picture = t.repo->ingestImage(fakeImage(1)).id;
        t.repo->setFavorite(star, true);
        t.repo->setPinned(pin, true);
        t.repo->setGroup(grouped, QStringLiteral("Work"));
        t.repo->createGroup(QStringLiteral("Empty"));

        QCOMPARE(t.repo->clearHistory(false), 2); // the plain text and the picture
        QVERIFY(!t.repo->get(plain) && !t.repo->get(picture));
        QVERIFY(t.repo->imageData(picture).isEmpty());
        QCOMPARE(idSet(t.repo->recent(10, false)), (QSet<qint64>{star, pin, grouped}));
        QVERIFY(t.repo->search(QStringLiteral("plain")).empty()); // gone from the search index too

        QCOMPARE(t.repo->clearHistory(true), 3);
        QCOMPARE(t.repo->count(), 0);
        QCOMPARE(t.repo->groups(), (QStringList{"Empty", "Work"})); // groups stay, empty
    }

    void clearedTextLeavesNothingInTheSearchIndex()
    {
        // The index's own storage, not search results (those join clips and would hide it).
        const auto indexHolds = [](TestDb& t, const QByteArray& fragment) {
            clipitto::db::Stmt s(t.db, "SELECT block FROM clips_fts_data");
            while (s.step()) {
                if (s.colBlob(0).contains(fragment)) {
                    return true;
                }
            }
            return false;
        };
        TestDb t;
        t.repo->ingest(QStringLiteral("zqxwvu cleared secret"));
        const auto kept = t.repo->ingest(QStringLiteral("kjhgfd kept")).id;
        t.repo->setFavorite(kept, true);
        QVERIFY(indexHolds(t, "zqx"));

        t.repo->clearHistory(false);
        QVERIFY(!indexHolds(t, "zqx"));
        QVERIFY(!indexHolds(t, "vu "));
        QCOMPARE(t.repo->search(QStringLiteral("kjhgfd")).size(), 1u); // the starred copy is still searchable

        // Deleting one copy removes its text from the index too (secure-delete).
        const auto single = t.repo->ingest(QStringLiteral("ppoiuy single")).id;
        QVERIFY(indexHolds(t, "poi"));
        t.repo->remove(single);
        QVERIFY(!indexHolds(t, "poi"));

        // Everything: a note that is a single trigram starting with a character no other term
        // starts with (so stored literally, not prefix-compressed) goes too.
        t.repo->setNote(kept, QStringLiteral("~~~"));
        QVERIFY(indexHolds(t, "~~~"));
        t.repo->clearHistory(true);
        QVERIFY(!indexHolds(t, "~~~"));
        QVERIFY(t.repo->search(QStringLiteral("kjhgfd")).empty());
        t.repo->ingest(QStringLiteral("after clearing"));
        QCOMPARE(t.repo->search(QStringLiteral("clearing")).size(), 1u); // the index still works
    }

    // --- Password copies ----------------------------------------------------------------

    void secretsAreStoredSealedWithALabel()
    {
        TestDb t;
        const auto r = t.repo->ingestSecret("SEALED-1", QStringLiteral("secret:aa"), QStringLiteral("Firefox"),
                                            QString());
        QVERIFY(r.inserted);
        const auto e = t.repo->get(r.id);
        QVERIFY(e);
        QVERIFY(e->secret);
        QCOMPARE(e->content, Repository::secretLabel());
        QCOMPARE(e->note, QStringLiteral("Firefox"));
        QVERIFY(e->group.isEmpty());
        QCOMPARE(t.repo->sealedSecret(r.id), QByteArray("SEALED-1"));
        QVERIFY(t.repo->sealedSecret(t.repo->ingest(QStringLiteral("text")).id).isEmpty());
        QCOMPARE(t.repo->countSecrets(), 1);

        // The same password again only moves it up; its note and sealed copy stay.
        t.repo->ingest(QStringLiteral("newer"));
        const auto again = t.repo->ingestSecret("SEALED-2", QStringLiteral("secret:aa"), QStringLiteral("Chrome"),
                                                QStringLiteral("Passwords"));
        QCOMPARE(again.id, r.id);
        QVERIFY(!again.inserted);
        QCOMPARE(t.repo->recent(1, false).front().id, r.id);
        QCOMPARE(t.repo->get(r.id)->note, QStringLiteral("Firefox"));
        QCOMPARE(t.repo->sealedSecret(r.id), QByteArray("SEALED-1"));

        // Without a match key every copy is new.
        const auto a = t.repo->ingestSecret("S", QString(), QString(), QStringLiteral("Passwords"));
        const auto b = t.repo->ingestSecret("S", QString(), QString(), QString());
        QVERIFY(a.inserted && b.inserted && a.id != b.id);
        QCOMPARE(t.repo->get(a.id)->group, QStringLiteral("Passwords"));
        QVERIFY(t.repo->groups().contains(QStringLiteral("Passwords")));
        QCOMPARE(t.repo->allSealedSecrets().size(), 3u);
        QCOMPARE(t.repo->allSealedSecrets().front().first, b.id); // newest first

        QCOMPARE(t.repo->findSecret(QStringLiteral("secret:aa"))->id, r.id);
        QVERIFY(!t.repo->findSecret(QStringLiteral("secret:bb")));
        QVERIFY(!t.repo->findSecret(QString()));

        // Search finds passwords by note and group, never by what they hold.
        QCOMPARE(t.repo->search(QStringLiteral("Firefox")).size(), 1u);
        t.repo->remove(r.id);
        QVERIFY(t.repo->sealedSecret(r.id).isEmpty()); // went with its row
    }

    void markingAsPasswordWipesTheText()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("history.db"));
        const auto fileHolds = [&](const QByteArray& needle) {
            for (const QString& name : {path, path + QStringLiteral("-wal")}) {
                QFile f(name);
                if (f.open(QIODevice::ReadOnly) && f.readAll().contains(needle)) {
                    return true;
                }
            }
            return false;
        };
        {
            clipitto::db::Db db(path);
            clipitto::db::configureConnection(db);
            clipitto::db::migrate(db);
            Repository repo(db);
            const auto id = repo.ingest(QStringLiteral("zqxw-hunter2-mkr")).id;
            repo.setNote(id, QStringLiteral("bank"));
            QVERIFY(fileHolds("zqxw-hunter2-mkr"));

            QCOMPARE(repo.convertToSecret(id, "SEALED", QStringLiteral("secret:cc")), id);
            const auto e = repo.get(id);
            QVERIFY(e->secret);
            QCOMPARE(e->note, QStringLiteral("bank")); // note kept
            QCOMPARE(e->content, Repository::secretLabel());
            QVERIFY(repo.search(QStringLiteral("hunter2")).empty());
            QVERIFY(!fileHolds("zqxw-hunter2-mkr"));
            QVERIFY(!fileHolds("hunter2"));

            // Marking a copy of a password that is already kept merges them.
            const auto dup = repo.ingest(QStringLiteral("other copy")).id;
            QCOMPARE(repo.convertToSecret(dup, "SEALED-AGAIN", QStringLiteral("secret:cc")), id);
            QVERIFY(!repo.get(dup));

            // And back to text.
            QCOMPARE(repo.convertToText(id, QStringLiteral("plain again")), id);
            QVERIFY(!repo.get(id)->secret);
            QCOMPARE(repo.get(id)->content, QStringLiteral("plain again"));
            QVERIFY(repo.sealedSecret(id).isEmpty());
            QCOMPARE(repo.search(QStringLiteral("plain again")).size(), 1u);
            // ... merged when that text is already a copy.
            const auto twin = repo.ingest(QStringLiteral("twin")).id;
            const auto sealed = repo.ingestSecret("S", QString(), QString(), QString()).id;
            QCOMPARE(repo.convertToText(sealed, QStringLiteral("twin")), twin);
            QVERIFY(!repo.get(sealed));
        }
    }

    void vaultIsStoredAndResetRemovesEveryPassword()
    {
        TestDb t;
        QVERIFY(!t.repo->loadVault());
        clipitto::PasswordVault::Stored stored;
        stored.salt = QByteArray(16, 's');
        stored.kdfBlocks = 64;
        stored.kdfPasses = 1;
        stored.publicKey = QByteArray(32, 'p');
        stored.wrappedSecret = QByteArray(72, 'w');
        t.repo->saveVault(stored);
        auto loaded = t.repo->loadVault();
        QVERIFY(loaded);
        QCOMPARE(loaded->salt, stored.salt);
        QCOMPARE(loaded->kdfBlocks, 64u);
        QCOMPARE(loaded->wrappedSecret, stored.wrappedSecret);
        QVERIFY(loaded->helloWrapped.isEmpty());
        stored.helloWrapped = QByteArray(72, 'h');
        t.repo->saveVault(stored); // replaces the one row
        QCOMPARE(t.repo->loadVault()->helloWrapped, stored.helloWrapped);

        const auto pw = t.repo->ingestSecret("S", QStringLiteral("secret:dd"), QString(), QStringLiteral("Passwords")).id;
        const auto text = t.repo->ingest(QStringLiteral("kept text")).id;
        t.repo->resetVault();
        QVERIFY(!t.repo->loadVault());
        QVERIFY(!t.repo->get(pw)); // even saved (grouped) passwords go
        QVERIFY(t.repo->get(text));
        QCOMPARE(t.repo->countSecrets(), 0);
    }

    void groupsKeepTheUsersOrder()
    {
        TestDb t;
        for (const char* path : {"Beta", "alpha", "Gamma", "Beta/Two", "Beta/One"}) {
            t.repo->createGroup(QString::fromUtf8(path));
        }
        // By name until the user orders them; parents before children.
        QCOMPARE(t.repo->groups(),
                 (QStringList{"alpha", "Beta", "Beta/One", "Beta/Two", "Gamma"}));

        QVERIFY(t.repo->moveGroup(QStringLiteral("Gamma"), -1));
        QCOMPARE(t.repo->groups(), (QStringList{"alpha", "Gamma", "Beta", "Beta/One", "Beta/Two"}));
        QVERIFY(t.repo->moveGroup(QStringLiteral("Gamma"), -1));
        QVERIFY(!t.repo->moveGroup(QStringLiteral("Gamma"), -1)); // first already
        QVERIFY(t.repo->moveGroup(QStringLiteral("Beta/One"), 1)); // within its parent only
        QVERIFY(!t.repo->moveGroup(QStringLiteral("Beta/One"), 1));
        QCOMPARE(t.repo->groups(), (QStringList{"Gamma", "alpha", "Beta", "Beta/Two", "Beta/One"}));

        // A new group goes after the ordered ones; groupTree has the same order.
        t.repo->createGroup(QStringLiteral("Aardvark"));
        QCOMPARE(t.repo->groups(), (QStringList{"Gamma", "alpha", "Beta", "Beta/Two", "Beta/One", "Aardvark"}));
        QCOMPARE(t.repo->groupTree().front().path, QStringLiteral("Gamma"));

        // Renaming in place keeps the place; moving to another parent goes last there.
        QVERIFY(t.repo->renameGroup(QStringLiteral("alpha"), QStringLiteral("Alpha")));
        QCOMPARE(t.repo->groups().at(1), QStringLiteral("Alpha"));
        QVERIFY(t.repo->renameGroup(QStringLiteral("Gamma"), QStringLiteral("Beta/Gamma")));
        QCOMPARE(t.repo->groups(), (QStringList{"Alpha", "Beta", "Beta/Two", "Beta/One", "Beta/Gamma", "Aardvark"}));
    }

    void sameMillisecondWritesStillOrder()
    {
        TestDb t;
        const QDateTime frozen = t.clock;
        Repository repo(t.db, [frozen] { return frozen; }); // every reading is the same instant
        const auto a = repo.ingest(QStringLiteral("a")).id;
        const auto b = repo.ingest(QStringLiteral("b")).id;
        QCOMPARE(repo.recent(1, false).front().id, b);
        repo.touch(a);
        QCOMPARE(repo.recent(1, false).front().id, a);
    }

    void touchMovesEntryToTop()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        t.repo->ingest(QStringLiteral("b"));
        t.repo->touch(a);
        QCOMPARE(t.repo->recent(1, false).front().id, a);
    }

    void setContentEditsInPlace()
    {
        TestDb t;
        const auto older = t.repo->ingest(QStringLiteral("older one")).id;
        const auto id = t.repo->ingest(QStringLiteral("kubectl get pods")).id;
        t.repo->ingest(QStringLiteral("newest"));
        t.repo->setNote(id, QStringLiteral("pods"));
        t.repo->setGroup(id, QStringLiteral("Work"));
        t.repo->setFavorite(id, true);
        const auto before = *t.repo->get(id);
        const auto order = [&] {
            QList<qint64> ids;
            for (const auto& e : t.repo->recent(10, false)) {
                ids.append(e.id);
            }
            return ids;
        };
        const auto orderBefore = order();

        using C = clipitto::db::Repository::ContentChange;
        QCOMPARE(t.repo->setContent(id, QStringLiteral("kubectl get nodes"), 1024), C::Done);
        const auto after = *t.repo->get(id);
        QCOMPARE(after.content, QStringLiteral("kubectl get nodes"));
        QCOMPARE(after.note, QStringLiteral("pods"));
        QCOMPARE(after.group, QStringLiteral("Work"));
        QVERIFY(after.favorite);
        QCOMPARE(after.lastUsed, before.lastUsed);
        QCOMPARE(after.createdAt, before.createdAt);
        QCOMPARE(order(), orderBefore);
        QVERIFY(after.contentHash != before.contentHash);

        // The search index follows, and the duplicate hash: the new text is that copy now.
        QVERIFY(t.repo->search(QStringLiteral("pods")).size() == 1); // still by its note
        QCOMPARE(t.repo->search(QStringLiteral("nodes")).size(), size_t(1));
        QCOMPARE(t.repo->ingest(QStringLiteral("kubectl get nodes")).id, id);
        QVERIFY(t.repo->ingest(QStringLiteral("kubectl get pods")).inserted); // the old text is free again

        // Refusals change nothing.
        QCOMPARE(t.repo->setContent(older, QStringLiteral("  \n"), 1024), C::Empty);
        QCOMPARE(t.repo->setContent(older, QString(2000, QLatin1Char('x')), 1024), C::TooLarge);
        QCOMPARE(t.repo->setContent(older, QStringLiteral("newest"), 1024), C::Duplicate);
        QCOMPARE(t.repo->setContent(9999, QStringLiteral("zzz"), 1024), C::Missing);
        QCOMPARE(t.repo->get(older)->content, QStringLiteral("older one"));
        QCOMPARE(t.repo->setContent(older, QStringLiteral("older one"), 1024), C::Done); // same text: fine

        const auto secret = t.repo->ingestSecret(QByteArray("sealed"), QStringLiteral("secret:a"), QString(), QString()).id;
        QCOMPARE(t.repo->setContent(secret, QStringLiteral("plain"), 1024), C::NotText);
        QCOMPARE(t.repo->get(secret)->content, clipitto::db::Repository::secretLabel());
    }

    void setContentFollowsIgnoreCase()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("Hello")).id;
        const auto b = t.repo->ingest(QStringLiteral("World")).id;
        using C = clipitto::db::Repository::ContentChange;
        QCOMPARE(t.repo->setContent(b, QStringLiteral("hello"), 1024), C::Done); // case differs: another copy
        t.repo->setIgnoreCase(true); // merges them into the most recently used
        QCOMPARE(t.repo->count(), 1);
        const auto c = t.repo->ingest(QStringLiteral("Other")).id;
        QCOMPARE(t.repo->setContent(c, QStringLiteral("HELLO"), 1024), C::Duplicate);
        Q_UNUSED(a);
    }

    void newestIdIsTheTopOfRecent()
    {
        TestDb t;
        QVERIFY(!t.repo->newestId());
        t.repo->ingest(QStringLiteral("a"));
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        QCOMPARE(*t.repo->newestId(), b);
    }

    void groupAndNoteEditing()
    {
        TestDb t;
        const auto id = t.repo->ingest(QStringLiteral("kubectl get pods")).id;

        t.repo->setGroup(id, QStringLiteral("  Commands "));
        t.repo->setNote(id, QStringLiteral("list pods"));
        auto e = t.repo->get(id);
        QCOMPARE(e->group, QStringLiteral("Commands"));
        QCOMPARE(e->note, QStringLiteral("list pods"));
        QCOMPARE(e->displayTitle(), QStringLiteral("list pods"));
        QVERIFY(e->isSaved());

        t.repo->setGroup(id, QStringLiteral("   "));
        t.repo->setNote(id, QString());
        e = t.repo->get(id);
        QVERIFY(e->group.isEmpty());
        QVERIFY(e->note.isEmpty());
        QCOMPARE(e->displayTitle(), QStringLiteral("kubectl get pods"));
        QVERIFY(!e->isSaved());
        QCOMPARE(t.repo->countUnsaved(), 1);
    }

    void recentRulesForFiledCopies()
    {
        TestDb t;
        const auto ids = [&](const std::vector<Entry>& list) {
            QList<qint64> out;
            for (const Entry& e : list) {
                out << e.id;
            }
            return out;
        };
        const auto plain = t.repo->ingest(QStringLiteral("plain")).id;
        const auto grouped = t.repo->ingest(QStringLiteral("grouped")).id;
        const auto deep = t.repo->ingest(QStringLiteral("deep")).id;
        const auto starred = t.repo->ingest(QStringLiteral("starred")).id;
        t.repo->setGroup(grouped, QStringLiteral("Work"));
        t.repo->setGroup(deep, QStringLiteral("Work/Servers"));
        t.repo->setFavorite(starred, true);
        QCOMPARE(t.repo->recentUnpinned(10).size(), 4u); // everything is on Recent by default

        // A group keeps its copies, and those of its sub-groups, out of Recent.
        t.repo->setGroupHiddenFromRecent(QStringLiteral("Work"), true);
        QVERIFY(t.repo->groupHiddenFromRecent(QStringLiteral("Work")));
        QVERIFY(!t.repo->groupHiddenFromRecent(QStringLiteral("Work/Servers")));
        QCOMPARE(ids(t.repo->recentUnpinned(10)), (QList<qint64>{starred, plain}));
        QCOMPARE(ids(t.repo->recent(10, /*unsavedOnly=*/false)), (QList<qint64>{starred, plain}));
        QCOMPARE(t.repo->countRecent(), 2);
        QCOMPARE(t.repo->get(grouped)->group, QStringLiteral("Work")); // still filed
        // A group that starts with the same letters is not below it.
        const auto sibling = t.repo->ingest(QStringLiteral("sibling")).id;
        t.repo->setGroup(sibling, QStringLiteral("Workshop"));
        QVERIFY(ids(t.repo->recentUnpinned(10)).contains(sibling));

        // Favorites is a rule of its own, for starred copies in no group.
        t.repo->setFavoritesHiddenFromRecent(true);
        QVERIFY(t.repo->favoritesHiddenFromRecent());
        QVERIFY(!ids(t.repo->recentUnpinned(10)).contains(starred));
        t.repo->setFavoritesHiddenFromRecent(false);
        QVERIFY(ids(t.repo->recentUnpinned(10)).contains(starred));

        t.repo->setGroupHiddenFromRecent(QStringLiteral("Work"), false);
        QCOMPARE(t.repo->recentUnpinned(10).size(), 5u);

        // A group keeps its rule when renamed, and loses it when deleted.
        t.repo->setGroupHiddenFromRecent(QStringLiteral("Work"), true);
        QVERIFY(t.repo->renameGroup(QStringLiteral("Work"), QStringLiteral("Jobs")));
        QVERIFY(t.repo->groupHiddenFromRecent(QStringLiteral("Jobs")));
        QVERIFY(!ids(t.repo->recentUnpinned(10)).contains(deep));
        t.repo->deleteGroup(QStringLiteral("Jobs"));
        QVERIFY(!t.repo->groupHiddenFromRecent(QStringLiteral("Jobs")));
        QVERIFY(ids(t.repo->recentUnpinned(10)).contains(deep));
    }

    // Deleting a group never leaves its copies to be pruned first: they move to the parent group, or, for a top-level
    // group, to the top of Recent.
    void deletingAGroupKeepsItsCopies()
    {
        TestDb t;
        const auto old = t.repo->ingest(QStringLiteral("old snippet")).id;
        const auto sub = t.repo->ingest(QStringLiteral("sub snippet")).id;
        t.repo->setGroup(old, QStringLiteral("Top"));
        t.repo->setGroup(sub, QStringLiteral("Top/Sub"));
        for (int i = 0; i < 5; ++i) {
            t.repo->ingest(QStringLiteral("newer %1").arg(i));
        }

        t.repo->deleteGroup(QStringLiteral("Top/Sub"));
        QCOMPARE(t.repo->get(sub)->group, QStringLiteral("Top")); // still filed

        t.repo->deleteGroup(QStringLiteral("Top"));
        QVERIFY(t.repo->get(old)->group.isEmpty());
        // At the top of Recent now: pruning to 2 keeps them and removes the older unfiled copies.
        t.repo->prune(2);
        QVERIFY(t.repo->get(old));
        QVERIFY(t.repo->get(sub));
    }

    void takingACopyOffRecentKeepsItFiledUntilCopiedAgain()
    {
        TestDb t;
        const auto plain = t.repo->ingest(QStringLiteral("plain")).id;
        const auto grouped = t.repo->ingest(QStringLiteral("grouped")).id;
        t.repo->setGroup(grouped, QStringLiteral("Work"));

        t.repo->takeOffRecent(plain); // not filed: nothing to take off
        QCOMPARE(t.repo->recentUnpinned(10).size(), 2u);

        t.repo->takeOffRecent(grouped);
        QCOMPARE(t.repo->recentUnpinned(10).size(), 1u);
        QCOMPARE(t.repo->get(grouped)->group, QStringLiteral("Work"));
        QCOMPARE(t.repo->groupEntries(QStringLiteral("Work")).size(), 1u);

        t.repo->touch(grouped); // using it does not bring it back...
        QCOMPARE(t.repo->recentUnpinned(10).size(), 1u);
        t.repo->ingest(QStringLiteral("grouped")); // ...copying it again does
        QCOMPARE(t.repo->recentUnpinned(10).size(), 2u);

        // Unfiled, it is an ordinary copy again, whatever was set before.
        t.repo->takeOffRecent(grouped);
        t.repo->setGroup(grouped, QString());
        QCOMPARE(t.repo->recentUnpinned(10).size(), 2u);
    }

    void clearRecentDeletesUnfiledCopiesAndOnlyUnlistsFiledOnes()
    {
        TestDb t;
        const auto grouped = t.repo->ingest(QStringLiteral("grouped")).id;
        const auto starred = t.repo->ingest(QStringLiteral("starred")).id;
        const auto pinned = t.repo->ingest(QStringLiteral("pinned")).id;
        t.repo->ingest(QStringLiteral("one"));
        t.repo->ingest(QStringLiteral("two"));
        t.repo->setGroup(grouped, QStringLiteral("Work"));
        t.repo->setFavorite(starred, true);
        t.repo->setPinned(pinned, true);

        QCOMPARE(t.repo->countRecent(), 4); // the pinned copy is listed above Recent
        QCOMPARE(t.repo->clearRecent(), 4);
        QCOMPARE(t.repo->countRecent(), 0);
        QCOMPARE(t.repo->recentUnpinned(10).size(), 0u);
        QCOMPARE(t.repo->count(), 3);
        QCOMPARE(t.repo->get(grouped)->group, QStringLiteral("Work"));
        QVERIFY(t.repo->get(starred)->favorite);
        QVERIFY(t.repo->get(pinned)->pinned());
        QCOMPARE(t.repo->clearRecent(), 0);
    }

    void ignoringCaseMakesDifferentWordingsOneCopyAndKeepsTheLatest()
    {
        TestDb t;
        const auto first = t.repo->ingest(QStringLiteral("Hello World")).id;
        QVERIFY(t.repo->ingest(QStringLiteral("hello world")).inserted); // case matters by default
        QCOMPARE(t.repo->count(), 2);

        t.repo->setIgnoreCase(true);
        QCOMPARE(t.repo->count(), 1); // merged into the one used last
        QCOMPARE(t.repo->search(QStringLiteral("hello")).front().content, QStringLiteral("hello world"));
        QVERIFY(!t.repo->get(first).has_value());

        const auto again = t.repo->ingest(QStringLiteral("HELLO WORLD"));
        QVERIFY(!again.inserted);
        QCOMPARE(t.repo->count(), 1);
        QCOMPARE(t.repo->get(again.id)->content, QStringLiteral("HELLO WORLD")); // the latest wording
        QCOMPARE(t.repo->recentUnpinned(5).size(), 1u);

        // Off again: wordings that differ in case are different copies from now on.
        t.repo->setIgnoreCase(false);
        QVERIFY(t.repo->ingest(QStringLiteral("hello world")).inserted);
        QCOMPARE(t.repo->count(), 2);
    }

    void turningIgnoreCaseOnKeepsTheFilingOfMergedCopies()
    {
        TestDb t;
        const auto older = t.repo->ingest(QStringLiteral("Kubectl Get Pods")).id;
        t.repo->setNote(older, QStringLiteral("pods"));
        t.repo->setGroup(older, QStringLiteral("Work"));
        t.repo->setFavorite(older, true);
        const auto newer = t.repo->ingest(QStringLiteral("kubectl get pods")).id;

        t.repo->setIgnoreCase(true);
        QCOMPARE(t.repo->count(), 1);
        const auto kept = t.repo->get(newer);
        QVERIFY(kept);
        QCOMPARE(kept->content, QStringLiteral("kubectl get pods"));
        QCOMPARE(kept->note, QStringLiteral("pods"));
        QCOMPARE(kept->group, QStringLiteral("Work"));
        QVERIFY(kept->favorite);

        // Remembered in the history file: a new Repository on it starts in the same mode.
        clipitto::db::Repository again(t.db);
        QVERIFY(again.ignoreCase());
    }

    void thePasswordUnderAnotherNoteIsAnotherCopyOnlyWhenAsked()
    {
        TestDb t;
        const QString match = QStringLiteral("secret:abc");
        const auto first = t.repo->ingestSecret("S1", match, QStringLiteral("KeePassXC"), QString());
        QVERIFY(first.inserted);
        // Default: the same password is one copy whatever the note.
        QVERIFY(!t.repo->ingestSecret("S2", match, QStringLiteral("Bitwarden"), QString()).inserted);
        QCOMPARE(t.repo->countSecrets(), 1);

        t.repo->setSecretsPerNote(true);
        const auto other = t.repo->ingestSecret("S3", match, QStringLiteral("Bitwarden"), QString());
        QVERIFY(other.inserted);
        QCOMPARE(t.repo->countSecrets(), 2);
        QCOMPARE(t.repo->get(other.id)->note, QStringLiteral("Bitwarden"));
        // Same password, same note: still one.
        QVERIFY(!t.repo->ingestSecret("S4", match, QStringLiteral("Bitwarden"), QString()).inserted);
        QVERIFY(!t.repo->ingestSecret("S5", match, QStringLiteral("KeePassXC"), QString()).inserted);
        QCOMPARE(t.repo->countSecrets(), 2);
        QCOMPARE(t.repo->findSecrets(match).size(), 2u); // a whole-password search finds both
        QVERIFY(t.repo->hasSecret(match, QStringLiteral("Bitwarden")));
        QVERIFY(!t.repo->hasSecret(match, QStringLiteral("Other")));

        // Back to the default: the next copy is the same as the newest one, not a third.
        t.repo->setSecretsPerNote(false);
        QVERIFY(!t.repo->ingestSecret("S6", match, QStringLiteral("Third"), QString()).inserted);
        QCOMPARE(t.repo->countSecrets(), 2);
    }

    void groupPathsAreNormalized()
    {
        TestDb t;
        const auto id = t.repo->ingest(QStringLiteral("x")).id;
        t.repo->setGroup(id, QStringLiteral(" Work /  Servers / "));
        QCOMPARE(t.repo->get(id)->group, QStringLiteral("Work/Servers"));
        t.repo->setGroup(id, QStringLiteral("Work \u203A Prod")); // the display separator also works
        QCOMPARE(t.repo->get(id)->group, QStringLiteral("Work/Prod"));
    }

    void creatingAGroupCreatesItsParents()
    {
        TestDb t;
        QCOMPARE(t.repo->createGroup(QStringLiteral("Work/Servers/Prod")), QStringLiteral("Work/Servers/Prod"));
        QCOMPARE(t.repo->groups(), (QStringList{QStringLiteral("Work"), QStringLiteral("Work/Servers"),
                                                QStringLiteral("Work/Servers/Prod")}));
        QVERIFY(t.repo->createGroup(QStringLiteral("  / ")).isEmpty());
        QCOMPARE(t.repo->groups().size(), 3);
    }

    void groupTreeCountsDirectClips()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto c = t.repo->ingest(QStringLiteral("c")).id;
        t.repo->setGroup(a, QStringLiteral("Work"));
        t.repo->setGroup(b, QStringLiteral("Work/Servers"));
        t.repo->setGroup(c, QStringLiteral("Work/Servers"));
        t.repo->createGroup(QStringLiteral("Empty"));

        const auto tree = t.repo->groupTree();
        QCOMPARE(tree.size(), 3u);
        QCOMPARE(tree[0].path, QStringLiteral("Empty"));
        QCOMPARE(tree[0].clipCount, 0);
        QCOMPARE(tree[1].clipCount, 1); // Work: a only, not its sub-group's clips
        QCOMPARE(tree[2].clipCount, 2);
        QCOMPARE(t.repo->groupEntries(tree[1].path).size(), 1u);
        QCOMPARE(t.repo->groupEntries(tree[2].path).size(), 2u);
    }

    void renamingMovesTheWholeSubtree()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto other = t.repo->ingest(QStringLiteral("other")).id;
        t.repo->setGroup(a, QStringLiteral("Work"));
        t.repo->setGroup(b, QStringLiteral("Work/Servers"));
        t.repo->setGroup(other, QStringLiteral("Workshop")); // shares a prefix, must not move

        QVERIFY(t.repo->renameGroup(QStringLiteral("Work"), QStringLiteral("Jobs/Acme")));
        QCOMPARE(t.repo->get(a)->group, QStringLiteral("Jobs/Acme"));
        QCOMPARE(t.repo->get(b)->group, QStringLiteral("Jobs/Acme/Servers"));
        QCOMPARE(t.repo->get(other)->group, QStringLiteral("Workshop"));
        QCOMPARE(t.repo->groups(), (QStringList{QStringLiteral("Jobs"), QStringLiteral("Jobs/Acme"),
                                                QStringLiteral("Jobs/Acme/Servers"), QStringLiteral("Workshop")}));
        // Searching the new name finds clips in the moved sub-group too.
        QCOMPARE(t.repo->search(QStringLiteral("acme")).size(), 2u);
    }

    void renameRefusesConflictsAndCycles()
    {
        TestDb t;
        t.repo->createGroup(QStringLiteral("Work/Servers"));
        t.repo->createGroup(QStringLiteral("Home"));
        QString error;
        QVERIFY(!t.repo->renameGroup(QStringLiteral("Work"), QStringLiteral("Home"), &error));
        QVERIFY(error.contains(QLatin1String("already exists")));
        QVERIFY(!t.repo->renameGroup(QStringLiteral("Work"), QStringLiteral("Work/Servers/Deeper"), &error));
        QVERIFY(error.contains(QLatin1String("into itself")));
        QVERIFY(t.repo->renameGroup(QStringLiteral("Work"), QStringLiteral(" Work ")));
        QCOMPARE(t.repo->groups().size(), 3);
    }

    void deletingAGroupUngroupsItsClips()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto keep = t.repo->ingest(QStringLiteral("keep")).id;
        t.repo->setGroup(a, QStringLiteral("Work"));
        t.repo->setGroup(b, QStringLiteral("Work/Servers"));
        t.repo->setGroup(keep, QStringLiteral("Workshop"));
        t.repo->setFavorite(b, true);

        t.repo->deleteGroup(QStringLiteral("Work"));
        QCOMPARE(t.repo->groups(), QStringList{QStringLiteral("Workshop")});
        QVERIFY(t.repo->get(a)->group.isEmpty());
        QVERIFY(t.repo->get(b)->group.isEmpty());
        QVERIFY(t.repo->get(b)->favorite); // still saved through the favorite flag
        QCOMPARE(t.repo->get(keep)->group, QStringLiteral("Workshop"));
        QCOMPARE(t.repo->count(), 3); // clips are kept
    }

    void groupsAreDistinctAndSorted()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("a")).id;
        const auto b = t.repo->ingest(QStringLiteral("b")).id;
        const auto c = t.repo->ingest(QStringLiteral("c")).id;
        t.repo->setGroup(a, QStringLiteral("work"));
        t.repo->setGroup(b, QStringLiteral("Code"));
        t.repo->setGroup(c, QStringLiteral("work"));
        QCOMPARE(t.repo->groups(), (QStringList{QStringLiteral("Code"), QStringLiteral("work")}));
    }

    void removeDeletesRowAndIndex()
    {
        TestDb t;
        const auto id = t.repo->ingest(QStringLiteral("secret token value")).id;
        QCOMPARE(t.repo->search(QStringLiteral("token")).size(), 1u);
        t.repo->remove(id);
        QVERIFY(!t.repo->get(id));
        QVERIFY(t.repo->search(QStringLiteral("token")).empty());
    }

    void pruneKeepsSavedItems()
    {
        TestDb t;
        t.repo->setLimits({/*favorites=*/50, /*starsPerGroup=*/10, /*pins=*/10});
        for (int i = 0; i < 50; ++i) {
            const auto id = t.repo->ingest(QStringLiteral("saved %1").arg(i)).id;
            if (i < 5) {
                t.repo->setPinned(id, true);
            } else if (i % 2) {
                t.repo->setFavorite(id, true);
            } else {
                t.repo->setGroup(id, QStringLiteral("Snippets"));
            }
        }
        for (int i = 0; i < 1100; ++i) {
            t.repo->ingest(QStringLiteral("item %1").arg(i));
        }

        QCOMPARE(t.repo->prune(1000), 100);
        QCOMPARE(t.repo->countUnsaved(), 1000);
        QCOMPARE(t.repo->count(), 1050);
        QCOMPARE(t.repo->count() - t.repo->countUnsaved(), 50); // pinned, starred and grouped
        QCOMPARE(t.repo->pinned(100).size(), 5u);

        // The oldest unsaved items went first.
        const auto unsaved = t.repo->recent(1000, true);
        QCOMPARE(unsaved.front().content, QStringLiteral("item 1099"));
        QCOMPARE(unsaved.back().content, QStringLiteral("item 100"));
    }

    void pruneUnderLimitIsNoop()
    {
        TestDb t;
        t.repo->ingest(QStringLiteral("a"));
        t.repo->ingest(QStringLiteral("b"));
        QCOMPARE(t.repo->prune(10), 0);
        QCOMPARE(t.repo->count(), 2);
    }

    void searchFiltersNarrowByKindPinStarGroupNoteAndTime()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("alpha budget")).id;
        const auto b = t.repo->ingest(QStringLiteral("beta budget")).id;
        const auto c = t.repo->ingest(QStringLiteral("gamma")).id;
        t.repo->ingestImage(fakeImage(1));
        t.repo->setPinned(a, true);
        t.repo->setFavorite(b, true);
        t.repo->setGroup(b, QStringLiteral("Work/Costs"));
        t.repo->setNote(c, QStringLiteral("remember this"));
        const auto ids = [&t](const char* q) {
            std::vector<qint64> out;
            for (const auto& e : t.repo->search(QString::fromLatin1(q), 50)) {
                out.push_back(e.id);
            }
            std::sort(out.begin(), out.end());
            return out;
        };
        QCOMPARE(ids("pin:"), (std::vector<qint64>{a}));
        QCOMPARE(ids("star:"), (std::vector<qint64>{b}));
        QCOMPARE(ids("group:work"), (std::vector<qint64>{b}));
        QCOMPARE(ids("group:"), (std::vector<qint64>{b}));
        QCOMPARE(ids("note:rememb"), (std::vector<qint64>{c}));
        QCOMPARE(ids("note:"), (std::vector<qint64>{c}));
        QCOMPARE(ids("pin: budget"), (std::vector<qint64>{a})); // filters and words together
        QCOMPARE(ids("text: budget"), (std::vector<qint64>{a, b}));
        QCOMPARE(ids("img:").size(), std::size_t(1));
        QCOMPARE(ids("text:").size(), std::size_t(3));
        // The test clock stands at 2026-01-01 12:00.
        QCOMPARE(ids("since:2026-01-01").size(), std::size_t(4));
        QCOMPARE(ids("since:2026-01-02").size(), std::size_t(0));
        QCOMPARE(ids("today:").size(), std::size_t(0)); // today is later than that
        QCOMPARE(ids("star: gamma").size(), std::size_t(0));
        QCOMPARE(ids("http://nowhere.test").size(), std::size_t(0)); // not a filter
    }

    void searchBlankQueryReturnsNothing()
    {
        TestDb t;
        t.repo->ingest(QStringLiteral("anything"));
        QVERIFY(t.repo->search(QString()).empty());
        QVERIFY(t.repo->search(QStringLiteral("   ")).empty());
    }

    void searchIsNewestFirstSavedOrNot()
    {
        TestDb t;
        const auto saved = t.repo->ingest(QStringLiteral("deploy staging")).id;
        const auto plain = t.repo->ingest(QStringLiteral("deploy production now")).id;
        t.repo->setGroup(saved, QStringLiteral("Commands"));

        QCOMPARE(ids(t.repo->search(QStringLiteral("deploy"))), (QList<qint64>{plain, saved}));
        QCOMPARE(ids(t.repo->search(QStringLiteral("de"))), (QList<qint64>{plain, saved}));
    }

    void searchIsNewestFirstNotByRelevance()
    {
        TestDb t;
        const auto byContent = t.repo->ingest(QStringLiteral("rsync backup script")).id;
        const auto byNote = t.repo->ingest(QStringLiteral("tar czf /tmp/x.tgz ~/docs")).id;
        t.repo->setNote(byNote, QStringLiteral("backup"));
        t.repo->touch(byContent); // most recent: first, although the other matches by note

        QCOMPARE(ids(t.repo->search(QStringLiteral("backup"))), (QList<qint64>{byContent, byNote}));
        QCOMPARE(ids(t.repo->search(QStringLiteral("backup"), 100, Repository::SearchMode::ForceLike)),
                 (QList<qint64>{byContent, byNote}));
    }

    void searchMatchesGroupName()
    {
        TestDb t;
        const auto id = t.repo->ingest(QStringLiteral("ssh -J bastion app")).id;
        t.repo->ingest(QStringLiteral("unrelated"));
        t.repo->setGroup(id, QStringLiteral("Servers"));
        QCOMPARE(ids(t.repo->search(QStringLiteral("servers"))), (QList<qint64>{id}));
    }

    void searchIsCaseInsensitiveSubstring()
    {
        TestDb t;
        const auto id = t.repo->ingest(QStringLiteral("https://github.com/NiMiZ/ClipItTo")).id;
        QCOMPARE(ids(t.repo->search(QStringLiteral("clipitto"))), (QList<qint64>{id}));
        QCOMPARE(ids(t.repo->search(QStringLiteral("HUB.COM"))), (QList<qint64>{id}));
    }

    void searchMultipleTokensAreAnded()
    {
        TestDb t;
        const auto both = t.repo->ingest(QStringLiteral("git push origin main")).id;
        t.repo->ingest(QStringLiteral("git pull"));
        QCOMPARE(ids(t.repo->search(QStringLiteral("push git"))), (QList<qint64>{both}));
        // Mixed short/long tokens use the LIKE path.
        QCOMPARE(ids(t.repo->search(QStringLiteral("git pu"))).size(), 2);
    }

    // Words too short for the index next to longer ones, in any column and order: the same copies as without the index.
    void searchMixesShortAndLongWords()
    {
        TestDb t;
        const auto both = t.repo->ingest(QStringLiteral("docker compose, then git push")).id;
        const auto onlyLong = t.repo->ingest(QStringLiteral("docker compose")).id;
        const auto onlyShort = t.repo->ingest(QStringLiteral("git push")).id;
        const auto inNote = t.repo->ingest(QStringLiteral("docker run")).id;
        t.repo->setNote(inNote, QStringLiteral("GI notes"));
        const auto inGroup = t.repo->ingest(QStringLiteral("docker ps")).id;
        t.repo->setGroup(inGroup, QStringLiteral("Git"));
        const auto percent = t.repo->ingest(QStringLiteral("docker at 5%")).id;
        for (const QString& query : {QStringLiteral("docker gi"), QStringLiteral("gi docker")}) {
            for (const auto mode : {Repository::SearchMode::Auto, Repository::SearchMode::ForceLike}) {
                QCOMPARE(ids(t.repo->search(query, 100, mode)), (QList<qint64>{inGroup, inNote, both}));
            }
            QCOMPARE(ids(t.repo->search(query, 2)), (QList<qint64>{inGroup, inNote})); // the newest ones
        }
        QCOMPARE(ids(t.repo->search(QStringLiteral("docker 5%"))), QList<qint64>{percent}); // % is an ordinary character
        QVERIFY(t.repo->search(QStringLiteral("docker zz")).empty());
        Q_UNUSED(onlyLong);
        Q_UNUSED(onlyShort);
    }

    void searchLimitIsHonored()
    {
        TestDb t;
        for (int i = 0; i < 30; ++i) {
            t.repo->ingest(QStringLiteral("line %1").arg(i));
        }
        QCOMPARE(t.repo->search(QStringLiteral("line"), 5).size(), 5u);
        QCOMPARE(t.repo->search(QStringLiteral("li"), 5).size(), 5u);
    }

    void formattedVersionGoesWithItsCopyAndIsDroppedOnEdit()
    {
        TestDb t;
        const auto a = t.repo->ingest(QStringLiteral("bold word"));
        t.repo->setRich(a.id, QStringLiteral("<b>bold</b> word"));
        QVERIFY(t.repo->get(a.id)->rich);
        QCOMPARE(t.repo->richText(a.id), QStringLiteral("<b>bold</b> word"));
        t.repo->setRich(a.id, QStringLiteral("<i>bold</i> word")); // replaces
        QCOMPARE(t.repo->richText(a.id), QStringLiteral("<i>bold</i> word"));

        // Not in the search index: only the text is searched.
        QVERIFY(t.repo->search(QStringLiteral("<i>"), 10).empty());

        // Editing the text makes the old formatted version wrong: it goes.
        QCOMPARE(t.repo->setContent(a.id, QStringLiteral("changed"), 4096), Repository::ContentChange::Done);
        QVERIFY(!t.repo->get(a.id)->rich);
        QVERIFY(t.repo->richText(a.id).isEmpty());

        // Deleting the copy deletes it too; a missing copy gets nothing.
        const auto b = t.repo->ingest(QStringLiteral("second"));
        t.repo->setRich(b.id, QStringLiteral("<b>second</b>"));
        t.repo->remove(b.id);
        QVERIFY(t.repo->richText(b.id).isEmpty());
        t.repo->setRich(9999, QStringLiteral("<b>nobody</b>"));
        QVERIFY(t.repo->richText(9999).isEmpty());

        const auto c = t.repo->ingest(QStringLiteral("third"));
        t.repo->setRich(c.id, QStringLiteral("<b>third</b>"));
        t.repo->clearAllRich();
        QVERIFY(!t.repo->get(c.id)->rich);
    }

    void searchFindsPicturesByTheTextReadFromThem()
    {
        TestDb t;
        const qint64 shot = t.repo->ingestImage(fakeImage(1)).id;
        const qint64 other = t.repo->ingestImage(fakeImage(2)).id;
        t.repo->ingest(QStringLiteral("a plain text copy about invoices"));
        QCOMPARE(t.repo->nextPictureToIndex(), other); // newest first
        t.repo->setPictureText(other, QString()); // read, nothing found
        QCOMPARE(t.repo->nextPictureToIndex(), shot);
        t.repo->setPictureText(shot, QStringLiteral("Invoice 4711 total due: 120 EUR"));
        QCOMPARE(t.repo->nextPictureToIndex(), qint64(0));
        QCOMPARE(t.repo->countIndexedPictures(), qint64(1));

        auto ids = [&](const QString& q, Repository::SearchMode mode = Repository::SearchMode::Auto) {
            QList<qint64> out;
            for (const Entry& e : t.repo->search(q, 20, mode)) {
                out << e.id;
            }
            return out;
        };
        QVERIFY(ids(QStringLiteral("4711")).contains(shot)); // short: LIKE path
        QVERIFY(ids(QStringLiteral("total due")).contains(shot)); // two words
        QVERIFY(ids(QStringLiteral("invoice"), Repository::SearchMode::ForceLike).contains(shot));
        QVERIFY(!ids(QStringLiteral("invoice")).contains(other));
        QCOMPARE(ids(QStringLiteral("invoice")).size(), 2); // the picture and the text copy, once each
        QVERIFY(ids(QStringLiteral("img: 4711")).contains(shot)); // with a filter
        QVERIFY(!ids(QStringLiteral("text: 4711")).contains(shot));

        t.repo->clearPictureText();
        QVERIFY(!ids(QStringLiteral("4711")).contains(shot));
        QCOMPARE(t.repo->nextPictureToIndex(), other); // read again when the search is turned back on

        t.repo->setPictureText(shot, QStringLiteral("secret words"));
        t.repo->clearHistory(true);
        QCOMPARE(t.repo->countIndexedPictures(), qint64(0)); // went with its picture
    }

    void searchTreatsSyntaxLiterally_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("content");
        QTest::newRow("quote") << QStringLiteral("say \"hi\"") << QStringLiteral("echo say \"hi\" there");
        QTest::newRow("star") << QStringLiteral("a*b") << QStringLiteral("x a*b y");
        QTest::newRow("near") << QStringLiteral("NEAR(") << QStringLiteral("call NEAR( x");
        QTest::newRow("minus") << QStringLiteral("-rf") << QStringLiteral("rm -rf build");
        QTest::newRow("column filter") << QStringLiteral("content:abc") << QStringLiteral("content:abc");
        QTest::newRow("percent") << QStringLiteral("50%") << QStringLiteral("down 50% today");
        QTest::newRow("underscore") << QStringLiteral("a_b") << QStringLiteral("a_b");
        QTest::newRow("backslash") << QStringLiteral("C:\\") << QStringLiteral("C:\\Users");
    }

    void searchTreatsSyntaxLiterally()
    {
        QFETCH(QString, query);
        QFETCH(QString, content);
        TestDb t;
        const auto id = t.repo->ingest(content).id;
        t.repo->ingest(QStringLiteral("decoy axb 50x a-b C:/ NEAR"));
        QCOMPARE(ids(t.repo->search(query)), (QList<qint64>{id}));
        QCOMPARE(ids(t.repo->search(query, 100, Repository::SearchMode::ForceLike)), (QList<qint64>{id}));
    }

    void ftsAndLikeAgree()
    {
        TestDb t;
        const QStringList corpus = {
            QStringLiteral("kubectl rollout restart deploy/api"), QStringLiteral("SELECT * FROM users"),
            QStringLiteral("ssh deploy@10.0.0.1"),                QStringLiteral("Über-schnell café"),
            QStringLiteral("docker compose up -d"),               QStringLiteral("git commit -m 'deploy fix'"),
        };
        for (const QString& text : corpus) {
            t.repo->ingest(text);
        }
        const auto id = t.repo->recent(1, false).front().id;
        t.repo->setNote(id, QStringLiteral("commit with message"));

        for (const QString& q : {QStringLiteral("dep"), QStringLiteral("SEL"), QStringLiteral("café"),
                                 QStringLiteral("com"), QStringLiteral("10.0"), QStringLiteral("ploy res")}) {
            QCOMPARE(idSet(t.repo->search(q)), idSet(t.repo->search(q, 100, Repository::SearchMode::ForceLike)));
        }
    }

    void editedNoteIsSearchable()
    {
        TestDb t;
        const auto id = t.repo->ingest(QStringLiteral("0x7fff5fbff8a8")).id;
        t.repo->setNote(id, QStringLiteral("stack pointer"));
        QCOMPARE(ids(t.repo->search(QStringLiteral("pointer"))), (QList<qint64>{id}));
        t.repo->setNote(id, QStringLiteral("frame base"));
        QVERIFY(t.repo->search(QStringLiteral("pointer")).empty());
        QCOMPARE(ids(t.repo->search(QStringLiteral("frame"))), (QList<qint64>{id}));
    }
};

QTEST_GUILESS_MAIN(TestRepository)
#include "tst_repository.moc"
