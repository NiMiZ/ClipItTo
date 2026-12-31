#pragma once

#include <QSet>
#include "AutoGroup.h"
#include "Entry.h"
#include "ImageClip.h"
#include "PasswordVault.h"
#include "SearchFilter.h"

#include <QDateTime>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace clipitto::db {

class Db;
class Stmt;

// All clipboard-history queries. Statements are prepared once and reused.
// Expects a connection that has been configured and migrated.
class Repository {
public:
    using Clock = std::function<QDateTime()>;

    struct GroupInfo {
        QString path; // "Work/Servers"
        int clipCount = 0; // clips directly in this group (not in its sub-groups)
        int starredCount = 0; // of those
    };

    struct IngestResult {
        qint64 id;
        bool inserted; // false when an identical clip existed and only last_used was bumped
    };

    // Caps on stars and pins. They only block adding more: existing data over a lowered cap
    // (e.g. favorites_limit reduced in the settings) is kept.
    struct Limits {
        int favorites = 10; // starred copies without a group (the Favorites group)
        int starsPerGroup = 10; // starred copies directly in one group
        int pins = 10;
    };

    // Outcome of a change that a limit can refuse; nothing changed unless Done.
    enum class Change { Done, FavoritesFull, GroupStarsFull, PinsFull };

    enum class SearchMode {
        Auto, // FTS5 trigram for the tokens of >= 3 characters, LIKE for shorter ones
        ForceLike, // for tests: always use the LIKE path
    };

    explicit Repository(Db& db, Clock clock = {});
    ~Repository();
    Repository(const Repository&) = delete;
    Repository& operator=(const Repository&) = delete;

    IngestResult ingest(const QString& text);
    // What capture does for a text copy, as one write: the copy, its formatted version (`html`; empty: none, and one
    // kept from an earlier copy of the same text goes), and the history limit when the copy is new.
    // `marks` are set on a new copy only; one copied again without a time to go is kept from then on.
    IngestResult ingestCopy(const QString& text, const QString& html, int maxUnsaved, const CopyMarks& marks = {});
    // The same picture (same pixels) again only bumps its last_used, like text.
    IngestResult ingestImage(const ImageClip& image);
    // A password copy, already sealed by PasswordVault. `match` ("secret:<hex>") finds the same
    // password again (only last_used is bumped then); empty without the keyring's match key,
    // and then every copy is a new entry. The note and group apply to a new entry only.
    IngestResult ingestSecret(const QByteArray& sealed, const QString& match, const QString& note,
                              const QString& group);
    QByteArray sealedSecret(qint64 id); // empty for other copies
    std::vector<std::pair<qint64, QByteArray>> allSealedSecrets(); // newest first
    std::vector<qint64> secretIds(int limit); // the newest password copies, without reading what they hold
    // Every password copy with its note (empty when it has none), newest first: the password search also looks at notes.
    std::vector<std::pair<qint64, QString>> secretNotes();
    std::optional<Entry> findSecret(const QString& match);
    // "Mark as password": the text is replaced by the sealed copy, and wiped from the file
    // (secure_delete, search index, WAL). Returns the id that holds it: another one when the
    // same password was already kept (this copy is then removed).
    qint64 convertToSecret(qint64 id, const QByteArray& sealed, const QString& match);
    // "Not a password": the copy becomes plain text again. Returns the id that holds it.
    qint64 convertToText(qint64 id, const QString& text);
    qint64 countSecrets();

    // The master password's vault; nullopt until one is set.
    std::optional<PasswordVault::Stored> loadVault();
    void saveVault(const PasswordVault::Stored& stored);
    // A new key pair: every sealed password replaced and the new vault saved, in one
    // transaction; the old blobs are scrubbed from the file afterwards.
    void rekeyVault(const std::vector<std::pair<qint64, QByteArray>>& resealed, const PasswordVault::Stored& stored);
    // Removes the vault and every password copy (a forgotten or removed master password).
    void resetVault();
    // The vault was set up without a master password (a fixed key, so nothing is protected).
    bool vaultOpen();
    void setVaultOpen(bool open);

    static QString secretLabel() { return QStringLiteral("Password"); }

    // The full picture (PNG) of an image entry; empty for text or a missing id.
    QByteArray imageData(qint64 id);
    // The HTML flavour of a text copy with formatting (RichText.h), kept next to its plain text.
    // setRich replaces any earlier one; the copy must exist. richText is empty when there is none.
    void setRich(qint64 id, const QString& html);
    void clearRich(qint64 id);
    void clearAllRich();
    QString richText(qint64 id);

    // Search inside pictures: the text read from a picture (see clip_text). nextPictureToIndex is the newest
    // picture not read yet (0 = none); an empty text records "nothing found". clearPictureText forgets all of it.
    qint64 nextPictureToIndex();
    void setPictureText(qint64 id, const QString& text);
    void clearPictureText();
    qint64 countIndexedPictures();

    void setLimits(const Limits& limits) { m_limits = limits; }
    const Limits& limits() const { return m_limits; }

    // Newest first. With unsavedOnly, pinned, starred and grouped items are excluded; else the
    // filed copies that are on Recent (see takeOffRecent and the hidden-from-Recent groups).
    // With `after`: the copies that follow that place.
    std::vector<Entry> recent(int limit, bool unsavedOnly, const ListPlace& after = {});
    // The copy history: newest (last copied) first, each text once, leaving out pinned copies
    // (the popup lists those above). Filed copies that are on Recent are included.
    std::vector<Entry> recentUnpinned(int limit, const ListPlace& after = {});
    // Takes a filed (starred, pinned or grouped) copy off Recent without unfiling it; copying
    // it again brings it back. Does nothing for an unfiled copy.
    void takeOffRecent(qint64 id);
    // What Recent lists now (unfiled copies, and filed ones that are on it), pinned ones aside:
    // those have their own list.
    qint64 countRecent();
    // Empties Recent: unfiled copies are deleted, starred and grouped ones only leave Recent
    // (pinned copies stay pinned). Returns the number of copies it listed.
    qint64 clearRecent();
    // Copies in a group (and its sub-groups) stay out of Recent. The same for starred copies
    // in no group (Favorites).
    void setGroupHiddenFromRecent(const QString& path, bool hidden);
    bool groupHiddenFromRecent(const QString& path);
    void setFavoritesHiddenFromRecent(bool hidden);
    bool favoritesHiddenFromRecent();
    // Pinned copies in their pinned order.
    std::vector<Entry> pinned(int limit);
    // Starred copies without a group (the Favorites group), newest first.
    std::vector<Entry> favorites();
    // Saved matches first, then by relevance (note > group > content), then recency.
    // Returns nothing for a blank query.
    // With `after`: the matches that follow that place.
    std::vector<Entry> search(const QString& query, int limit = 100, SearchMode mode = SearchMode::Auto, const ListPlace& after = {});
    // The copies the popup lists while the search box is empty: the newest `recentLimit` of Recent, and with `pinnedLimit`
    // the pinned ones above them (Recent leaves those out then).
    std::vector<qint64> listedIds(int recentLimit, std::optional<int> pinnedLimit);
    // search(), filters included, in these copies only.
    std::vector<Entry> searchAmong(const std::vector<qint64>& ids, const QString& query, int limit = 100, const ListPlace& after = {});
    // For when search() found nothing: the copies that hold every word of `query`, where a word of 5 characters or more
    // may be mistyped (NearMatch.h), newest first. Nothing for a query with filters (`is:`, `group:`…) or without such
    // a word. Looks at the kNearCandidates copies that share the most letter groups with the words, and at no more than
    // kNearBudgetChars of text, so it stays quick on a large history: a close match can be missed, never a wrong one shown.
    static constexpr int kNearCandidates = 400;
    static constexpr qint64 kNearBudgetChars = 2'000'000;
    // Only the newest copies (by id) are candidates, kNearWindow of them, or kNearNewest with `newestOnly`: ranking all
    // of a very large history is what takes time (50,000 copies: over 100 ms on the GUI thread on a busy machine).
    static constexpr qint64 kNearWindow = 20000;
    static constexpr qint64 kNearNewest = 5000;
    // With `among`, only these copies.
    std::vector<Entry> searchNear(const QString& query, int limit = 100, bool newestOnly = false,
                                  const std::vector<qint64>* among = nullptr);

    // Regex search (RegexSearch.h): the ids of the copies that pass the ordinary filters and words of `filter`, newest
    // first (one sort, no row data); the caller reads them one by one with get(). Every kind comes back, passwords too:
    // the caller must not look into a password copy's text (its `content` is only a label).
    std::vector<qint64> regexCandidateIds(const SearchFilter& filter);
    // What a regular expression is tried on, without reading the whole copy: its note, its group and the first
    // `maxChars` characters of its text (none for a password copy or a picture's label is as get() gives it).
    struct RegexText {
        QString note;
        QString group;
        QString content;
        bool secret = false;
    };
    std::optional<RegexText> regexText(qint64 id, int maxChars);

    std::optional<Entry> get(qint64 id);
    void touch(qint64 id); // last_used = now
    // Starring counts against the Favorites limit (no group) or the clip's group's limit.
    Change setFavorite(qint64 id, bool favorite);
    // A group path, created if new; empty clears. A starred clip keeps its star, so the
    // target (a group, or Favorites when clearing) must have room for it.
    Change setGroup(qint64 id, const QString& group);
    Change setPinned(qint64 id, bool pinned); // new pins go last
    bool movePinned(qint64 id, int delta); // -1 = up one place; false at either end
    void setNote(qint64 id, const QString& note); // empty clears the note

    enum class ContentChange { Done, Missing, NotText, Empty, TooLarge, Duplicate };
    // Replaces the text of a plain-text copy in place (one transaction): note, group, star, pin,
    // position and last_used stay; the search index and the duplicate hash follow the new text.
    // Refused (nothing changed) when empty, over `maxBytes` of UTF-8, or the same copy as another
    // one (same hash under the ignore-case choice). Pictures and passwords are NotText.
    ContentChange setContent(qint64 id, const QString& text, qint64 maxBytes);
    // The copy with the newest last_used (the top of Recent); nullopt for an empty history.
    std::optional<qint64> newestId();
    void remove(qint64 id);

    // "Show similar copies" (roadmap 22): one page of text copies, newest first, for comparing. Never passwords or
    // pictures (their rows are not read at all). `content` is cut to `maxChars` characters; note, group, star and pin
    // are filled in (they decide what may be deleted). `offset` counts the text copies already read.
    std::vector<Entry> similarPage(int offset, int limit, int maxChars);

    // --- Paste once (roadmap 17)
    // Marks a copy to be forgotten after its paste, or takes the mark off. Not in a backup.
    void setPasteOnce(qint64 id, bool once);
    // Marks a text copy as a snippet (Snippet.h), or takes the mark off; no effect on a picture or a password copy.
    void setSnippet(qint64 id, bool snippet);
    // Everything of a copy, kept in memory for the Undo of a Paste once removal (a password copy only as its sealed
    // blob, never in clear).
    struct Removed {
        Entry entry;
        bool offRecent = false;
        QByteArray png; // a picture
        QByteArray thumbnail;
        QByteArray sealed; // a password copy
        QString html; // the formatted version
        QString forgetAt; // its time to go, as stored; empty: none
    };
    std::optional<Removed> snapshot(qint64 id);
    // The password copies with this note (any letter case), without `except`.
    std::vector<qint64> passwordsNamed(const QString& note, qint64 except);
    // Password copy `id` takes over the star, pin and group of `previous` (its own group stays when that had none).
    // `previous` stays, without its pin; the caller deletes it.
    void takePlaceOf(qint64 id, qint64 previous);
    // Deletes one copy like Clear history does: pages zeroed (secure_delete), search index merged, write-ahead log
    // folded in, so nothing of it is left in the file. False when there was no such copy.
    bool forgetNow(qint64 id);
    // Puts a removed copy back exactly as it was (text or picture, group, note, times), without the once mark.
    // A copy with the same content that was made meanwhile is left as it is (its id is returned).
    qint64 restore(const Removed& removed);
    // Deletes the history: unsaved copies (text and pictures) only, or with `everything` also
    // starred, pinned and grouped ones. Groups themselves stay. Returns the number deleted.
    // `alsoSnapshots` (the panic action, Wipe everything) deletes every snapshot in the same transaction; Clear leaves them.
    qint64 clearHistory(bool everything, bool alsoSnapshots = false);

    // Deletes the oldest unsaved text entries so at most maxUnsaved remain. Returns the number
    // deleted. Images have their own limit (pruneImages).
    qint64 prune(int maxUnsaved);
    // The same for images: at most maxUnsaved unsaved images remain.
    qint64 pruneImages(int maxUnsaved);

    // --- Auto-forget (AutoForget.h). Only unsaved (no pin, star or group), non-password copies are ever touched.
    // Copies whose own time to go (forget_at, a "forget" rule of app_rules) has come, at most `limit`.
    std::vector<qint64> dueToForget(const QDateTime& now, int limit);
    enum class ForgetKind { Any, Text, Picture };
    struct ForgetCandidate {
        qint64 id = 0;
        QString hash; // content_hash: tells an edited copy from the one looked at before
        QString lastUsed; // as stored (ISO, UTC, with ms): parsed only by who needs the time
    };
    // Unsaved, non-password text copies last used before `before`, oldest first (at most `limit`). No text is read.
    std::vector<ForgetCandidate> forgetCandidates(const QDateTime& before, int limit);
    // The text of such a candidate; empty when it is gone, filed or a password copy meanwhile.
    QString forgetText(qint64 id);
    // Deletes, in one transaction, at most `limit` of the unsaved non-password copies last used before `cutoff` of the
    // given kind (oldest first), and the listed copies (if they are still unsaved and not passwords). `*more` says that
    // the limit was reached, so there may be more to do. When nothing more is due: search index merged and the
    // write-ahead log folded in, as clearHistory does, so nothing deleted is left in the file. Returns the number deleted.
    qint64 forget(const std::vector<std::pair<QDateTime, ForgetKind>>& cuts, const std::vector<qint64>& ids, int limit,
                  bool* more);

    // --- Groups: a tree of paths (see GroupPath.h). Parents of a group always exist.
    // Every group path, depth first: parents before children, siblings in the user's order
    // (moveGroup), then by name.
    QStringList groups();
    std::vector<GroupInfo> groupTree(); // same order, with direct clip counts
    std::vector<Entry> groupEntries(const QString& path); // directly in this group; starred, then newest first
    // Moves a group among its siblings (-1 = up one place). False at either end.
    bool moveGroup(const QString& path, int delta);
    QString createGroup(const QString& path); // creates it and its parents; returns the normalized path
    // Renames or moves a group with everything below it. Fails if the target exists or
    // lies inside the group being moved.
    bool renameGroup(const QString& from, const QString& to, QString* error = nullptr);
    // Deletes a group and its sub-groups; their clips stay in the history, ungrouped (starred
    // ones go to Favorites even beyond its limit: limits only block adding more).
    void deleteGroup(const QString& path);

    // --- Backup support
    // Every copy (pictures and passwords as rows without their data), oldest first.
    std::vector<Entry> allEntries();
    // The copy with this content_hash ("secret:<hex>", "image:<hash>", or hashOf(text)).
    void keepForGood(qint64 id); // it no longer removes itself (forget_at)
    std::optional<qint64> findByHash(const QString& contentHash);
    // Sets the times, note, group (created if new) and star of a copy as saved in a backup.
    // Not limited by the star caps: a backup restores what was there.
    void restoreFiling(qint64 id, const QDateTime& created, const QDateTime& lastUsed, const QString& note,
                       const QString& group, bool favorite, bool offRecent = false);
    // Ids of the filed copies that were taken off Recent.
    QSet<qint64> offRecentIds();
    // Puts the group last among its siblings (a restored group arriving after the existing ones).
    void placeGroupLast(const QString& path);

    // --- Sync through a shared folder (Sync.h, docs/sync-design.md)
    // While on, every copy that leaves the history (but a password copy or a Paste once copy) is remembered by its hash
    // in sync_tombstones. remove(), clearRecent() and clearHistory() mark theirs as shared (written to the sync file).
    void setSyncTracking(bool on);
    bool syncTracking();
    // The device's random id, made on first use and kept in the history file.
    QString syncDeviceId();
    struct SyncCopy {
        qint64 id = 0;
        QString hash; // content_hash
        QString lastUsed;
        QString metaChanged; // empty: never filed
        bool image = false;
    };
    // The copies a sync file holds: every saved one, and the newest `maxUnsaved` others. Never a password copy or a
    // Paste once copy; pictures only when `pictures`, and not above `maxPictureBytes` of PNG. Light: no contents.
    std::vector<SyncCopy> syncExportList(int maxUnsaved, bool pictures, qint64 maxPictureBytes);
    struct SyncItem {
        Entry entry;
        QString metaChanged;
        bool offRecent = false;
        QByteArray png; // a picture
    };
    // `withPicture` false: `png` stays empty (the merge compares what a copy is filed as, not its picture).
    std::optional<SyncItem> syncItem(qint64 id, bool withPicture = true);
    // What the last written sync file was made from (Collector::fingerprint), so an unchanged history is not written again.
    QString syncFingerprint();
    // Grows with every row this connection inserts, changes or deletes: the same number means nothing was written.
    qint64 changeCount() const;
    void setSyncFingerprint(const QString& fingerprint);
    int phoneSyncPort(); // where paired phones find this PC (PhoneSync.h); 0: none is paired
    void setPhoneSyncPort(int port);
    struct Tombstone {
        QString hash;
        QString deletedAt;
    };
    // Deletions the user made here that are younger than `since` (ISO time); not those whose copy is back and newer.
    std::vector<Tombstone> syncSharedTombstones(const QString& since);
    // When a copy with this hash left the history here (ISO time); empty when it did not.
    QString syncTombstone(const QString& hash);
    void syncPurgeTombstones(const QString& before);
    // Runs `work` in one transaction in which the filing trigger stands still: what the merge writes (syncAdd,
    // syncSetMeta) keeps the times it is given. Do not call ingestImage/restoreFiling inside (they open a transaction).
    void syncBatch(const std::function<void()>& work);
    // Runs `work` in one transaction: many small writes (deleting a list of copies) become one. All of it is undone
    // when `work` throws. Not around calls that open a transaction themselves (ingestImage, restore, ...).
    void inOneWrite(const std::function<void()>& work);
    // Adds a copy that is not here, with the times and filing of the other device (`image` only for a picture).
    // Returns its id. The pin is not applied: call syncSetMeta.
    qint64 syncAdd(const SyncItem& item, const ImageClip& image);
    // Pin, star, group, note and snippet mark of a copy as one set, with the time of the change; the pin only if the cap allows.
    void syncSetMeta(qint64 id, const QString& note, const QString& group, bool favorite, bool pinned, bool snippet,
                     const QString& metaChanged);
    // Deletes a copy (no scrub: call syncScrub() when a run is done). A local-only tombstone is left.
    bool syncDelete(qint64 id);
    void syncScrub(); // search index merged, log folded in: what was deleted is gone from the file
    // The time of the oldest unsaved copy (empty: none) and how many there are, for the "would be pruned at once" rule.
    std::pair<QString, qint64> syncOldestUnsaved(bool images);

    qint64 count();
    qint64 countUnsaved();
    qint64 countImages();

    // PRAGMA optimize + FTS segment merge; cheap enough for shutdown or a weekly timer.
    void optimize();

    static QString hashOf(const QString& text);

    // With `ignore`, texts that differ only in letter case are one copy (the wording copied
    // last is kept). Changing it re-hashes the history once, merging copies that now match
    // into the most recently used one; the choice is remembered in the history file.
    void setIgnoreCase(bool ignore);
    bool ignoreCase() const { return m_ignoreCase; }
    // The hash that identifies `text` as a copy, under the current choice.
    QString textHash(const QString& text) const;

    // --- Snapshots (roadmap 29, docs/snapshots-design.md): named sets of text copies that keep their own text in the
    // history file (so they are encrypted with it). Never a password copy, picture or Paste once copy.
    static constexpr int kMaxSnapshots = 50;
    static constexpr int kMaxSnapshotItems = 500;
    static constexpr int kMaxSnapshotNameChars = 80;
    static constexpr qint64 kMaxSnapshotItemBytes = 1024 * 1024; // UTF-8 bytes of one copy
    struct SnapshotInfo {
        qint64 id = 0;
        QString name;
        int items = 0;
        QDateTime created;
    };
    enum class SnapshotStatus { Done, NameEmpty, NameTooLong, NameTaken, TooManySnapshots, Missing, Nothing };
    struct SnapshotResult {
        SnapshotStatus status = SnapshotStatus::Nothing;
        qint64 id = 0;
        int saved = 0; // copies newly put in
        int alreadyIn = 0; // the same text was in the snapshot
        int skippedPasswords = 0;
        int skippedPictures = 0;
        int skippedOnce = 0; // Paste once copies, and copies that remove themselves
        int skippedTooLarge = 0; // over kMaxSnapshotItemBytes
        int skippedOverLimit = 0; // beyond kMaxSnapshotItems
        int skippedTotal() const
        {
            return skippedPasswords + skippedPictures + skippedOnce + skippedTooLarge + skippedOverLimit;
        }
    };
    // A new snapshot from these copies in this order (a group's: starred, then newest first). Nothing is created when nothing
    // can be saved (status Nothing, with the counts of what was skipped).
    SnapshotResult createSnapshot(const QString& name, const std::vector<qint64>& ids);
    // From a group and its sub-groups.
    SnapshotResult createSnapshotFromGroup(const QString& name, const QString& group);
    // Adds copies to an existing snapshot (at its end).
    SnapshotResult addToSnapshot(qint64 snapshotId, const std::vector<qint64>& ids);
    std::vector<SnapshotInfo> snapshots(); // newest first
    qint64 countSnapshots();
    SnapshotStatus renameSnapshot(qint64 id, const QString& name);
    bool deleteSnapshot(qint64 id); // pages zeroed, log folded in
    struct SnapshotRestoreOptions {
        bool savedOrder = false; // the first copy of the snapshot ends on top; else the copy made last
        bool intoGroup = false; // new copies and unfiled existing ones join a group named after the snapshot
    };
    struct SnapshotRestoreResult {
        bool ok = false;
        int added = 0;
        int alreadyThere = 0; // moved to the top, not duplicated
        int filed = 0; // copies put in the group
        QString group;
    };
    SnapshotRestoreResult restoreSnapshot(qint64 id, const SnapshotRestoreOptions& options);

    // --- Auto grouping (AutoGroup.h). Learning happens in setGroup, only while `on` (auto_group).
    struct AutoExamples {
        QString group;
        int examples = 0;
    };
    void setAutoGrouping(bool on);
    bool autoGrouping() const { return m_autoGrouping; }
    // Counts the times what was learned was forgotten or a group deleted: an answer computed before is stale.
    quint64 autoForgets() const { return m_autoForgets; }
    // What was learned, as an immutable snapshot (cached until something changes); the first call
    // also reads the copies already in groups as examples. Safe to use from another thread.
    std::shared_ptr<const autogroup::Model> autoModel();
    // Files a copy in a group automatically (tagged "auto"). Only when the copy is a plain text one that is
    // still unsaved (no group, star or pin) and the group exists; never creates a group. True when filed.
    bool setAutoGroup(qint64 id, const QString& group);
    std::vector<AutoExamples> autoExamples(); // groups with examples, by name
    // "Forget what was learned": all examples gone; filed copies stay where they are.
    void forgetAutoLearned();

    // With `perNote`, the same password under a different note is another copy; otherwise it
    // is the same copy whatever its note.
    void setSecretsPerNote(bool perNote) { m_secretsPerNote = perNote; }
    // Whether a password copy with this match (and, per note, this note) is kept already.
    bool hasSecret(const QString& match, const QString& note);
    // Every password copy with this match, newest first.
    std::vector<Entry> findSecrets(const QString& match);

private:
    QString now(); // strictly increasing, so ordering by last_used never ties within a process
    std::vector<Entry> collect(Stmt& stmt);
    bool m_scrubOwed = false; // forget() deleted in steps: the last one merges the index and folds the log
    bool checkpoint(); // WAL folded in and truncated; false if a reader kept it busy
    void scrub(); // after removing text: search index merged, WAL folded in
    void loadImageDetails(Entry& entry);
    std::vector<Entry> searchLike(const QStringList& tokens, int limit, const ListPlace& after);
    std::vector<Entry> searchIndexed(const QStringList& longTokens, const QStringList& shortTokens, int limit, const ListPlace& after);
    std::vector<Entry> searchPictureText(const QStringList& tokens, int limit, const ListPlace& after);
    static std::vector<Entry> mergeNewest(std::vector<Entry> a, std::vector<Entry> b, int limit);
    std::vector<Entry> searchFiltered(const SearchFilter& filter, int limit, const ListPlace& after);
    static void filterWhere(const SearchFilter& filter, QStringList& where, QStringList& binds);
    Stmt& likeStatement(int tokenCount);
    Stmt& indexedStatement(int shortCount);
    int starsIn(const QString& group); // "" = Favorites (starred, no group)
    Change roomForStar(const QString& group);
    void learn(const QString& group, const QString& text, int delta); // delta < 0 unlearns
    void ensureAutoSeeded();
    SnapshotResult storeInSnapshot(qint64 snapshotId, const std::vector<qint64>& ids);
    static QString cleanSnapshotName(const QString& name, SnapshotStatus* status);

    Db& m_db;
    Clock m_clock;
    Limits m_limits;
    bool m_ignoreCase = false;
    bool m_secretsPerNote = false;
    bool m_autoGrouping = false;
    quint64 m_autoForgets = 0;
    std::shared_ptr<const autogroup::Model> m_autoModel;
    QDateTime m_lastStamp;
    std::unique_ptr<Stmt> m_ingest;
    std::unique_ptr<Stmt> m_ingestImage;
    std::unique_ptr<Stmt> m_ingestSecret;
    std::unique_ptr<Stmt> m_imageDetails;
    std::unique_ptr<Stmt> m_recentAll;
    std::unique_ptr<Stmt> m_recentUnsaved;
    std::unique_ptr<Stmt> m_recentUnpinned;
    std::unique_ptr<Stmt> m_pinned;
    std::unique_ptr<Stmt> m_get;
    std::unique_ptr<Stmt> m_regexText;
    std::unique_ptr<Stmt> m_setRich;
    std::unique_ptr<Stmt> m_clearRich;
    std::unique_ptr<Stmt> m_pruneImages;
    std::unique_ptr<Stmt> m_findSecrets;
    std::unique_ptr<Stmt> m_touch;
    std::unique_ptr<Stmt> m_setFavorite;
    std::unique_ptr<Stmt> m_setGroup;
    std::unique_ptr<Stmt> m_setNote;
    std::unique_ptr<Stmt> m_remove;
    std::unique_ptr<Stmt> m_prune;
    std::unique_ptr<Stmt> m_count;
    std::unique_ptr<Stmt> m_countUnsaved;
    std::unordered_map<int, std::unique_ptr<Stmt>> m_likeByTokenCount;
    std::unordered_map<int, std::unique_ptr<Stmt>> m_indexedByShortCount;
};

} // namespace clipitto::db
