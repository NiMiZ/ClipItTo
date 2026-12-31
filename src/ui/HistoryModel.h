#pragma once

#include "Config.h"
#include "Entry.h"

#include <QAbstractItemModel>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace clipitto::ui {

// One-line preview of clipboard content: whitespace (including newlines) collapsed, capped.
QString previewText(const QString& content, int maxChars = 300);

// The first `count` non-blank lines, each squeezed and capped; a trailing "…" on the last
// one means there is more.
QStringList previewLines(const QString& content, int count, int maxChars = 300);

// Compact age: "now", "5m", "3h", "2d", then a short date.
QString relativeTime(const QDateTime& then, const QDateTime& now);

// What the popup lists, as a tree:
//   Groups                (when there are groups or favorites; collapsed by default)
//     ★ Favorites         (always first: starred copies that are in no group)
//       <copy>
//     Work                (group: its sub-groups first, then its copies, starred first)
//       Servers
//         <copy>
//       <copy>
//   PINNED                (section header, inert)
//     <copy> ...          (sections are flat: their copies are top-level rows)
//   RECENT
//   <copy> ...
class HistoryModel : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Role {
        TitleRole = Qt::UserRole + 1, // note if set, else the (first line of the) content
        PreviewRole, // further lines, '\n'-separated; empty if there are none
        FavoriteRole,
        GroupRole,
        IdRole, // 0 for non-copies
        IsHeaderRole,
        LastUsedRole,
        KindRole, // int(Kind)
        PathRole, // group path (groups, and copies inside the group tree)
        CountRole, // copies in a group and its sub-groups
        HasNoteRole, // the title is the user's note (drawn bold), not the content
        PinnedRole,
        ThumbnailRole, // QPixmap for a picture copy, null otherwise
        IsImageRole, // bool: a picture copy. Asked for every row when the list is laid out, so nothing is decoded for it
        SecretRole, // a password copy: shown hidden (●●●●) unless revealed
        ColorRole, // QColor when the copy's text is one colour (#rrggbb, rgb(...)); invalid otherwise
        FilesRole, // QStringList of paths when the copy's text is a list of files; empty otherwise
        AutoFiledRole, // bool: put in its group automatically (auto grouping), shown as an "auto" tag
        PasteOnceRole, // bool: marked "Paste once" (forgotten after its paste), shown as a "once" tag
        ForgetsRole, // bool: removes itself after a while (app_rules), shown as a "forgets" tag
        SnippetRole, // bool: its placeholders are filled in when pasted, shown as a "snippet" tag
        QuickNumberRole, // int: 1..9 for a copy quick paste reaches, 0 otherwise
        QuickColumnRole, // bool: this row keeps room for the number, so that titles line up
    };

    // What a hidden password shows instead of its text.
    static QString hiddenPassword() { return QStringLiteral("●●●●●●●●"); }

    enum class Kind { Header, Entry, GroupsRoot, Group, Favorites };

    // The Favorites node's path: never a real group path (those have no leading '/').
    static QString favoritesPath() { return QStringLiteral("/favorites"); }
    static QString thumbnailKey(const QString& contentHash) { return QStringLiteral("clipitto-thumb-") + contentHash; } // in QPixmapCache

    struct Section {
        QString header; // empty: no header row
        std::vector<Entry> entries;
        bool recent = false; // the Recent list, where Delete only takes a filed copy off the list
    };

    struct GroupData {
        QString path;
        int clipCount = 0; // direct copies
        int starredCount = 0; // of those
    };
    // Reads the copies directly in a group: starred, then newest first. nullopt: they could not be read.
    using GroupReader = std::function<std::optional<std::vector<Entry>>(const QString& path)>;

    explicit HistoryModel(QObject* parent = nullptr);
    ~HistoryModel() override;

    // 1 squeezes the whole text onto one line; more shows that many lines per copy.
    void setPreviewLines(int lines);
    int previewLineCount() const { return m_previewLines; }

    // Replaces everything. With no groups and no favorites there is no Groups row.
    // A group's copies are read only when they are needed (the group is opened, a copy in it is looked for): most
    // groups stay closed, and their copies can be many and long.
    void setContent(std::vector<Section> sections, const std::vector<GroupData>& groups = {},
                    const std::vector<Entry>& favorites = {}, GroupReader readGroup = {});

    // After setContent: `more` is called when the user reaches the end of the list, and brings the copies that follow with
    // addEntries(), at once or later. Empty: the list is complete. Not through canFetchMore: Qt's views would also ask by
    // themselves, while they are laid out and until the window is full.
    void setMore(std::function<void()> more) { m_more = std::move(more); }
    void loadMore();
    void addEntries(const std::vector<Entry>& entries); // to the last section

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    bool hasChildren(const QModelIndex& parent = {}) const override;
    bool canFetchMore(const QModelIndex& parent) const override; // a group whose copies were not read yet
    void fetchMore(const QModelIndex& parent) override; // the tree view calls it when it opens the group
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    Kind kindAt(const QModelIndex& index) const;
    const Entry* entryAt(const QModelIndex& index) const; // nullptr for anything but a copy
    QString pathAt(const QModelIndex& index) const;
    bool isRecent(const QModelIndex& index) const; // a row of the Recent list: not Pinned, a group or a search result
    bool isExpandable(const QModelIndex& index) const; // a group (Favorites, the Groups row) with children

    QModelIndex groupsRoot() const; // invalid when there are no groups
    QModelIndex findGroup(const QString& path) const;
    QModelIndex firstEntry() const; // first copy in the sections
    // The first copy of that kind in the sections (pinned / in a group / unsaved), else the
    // first copy: where the selection starts (start_focus).
    QModelIndex firstEntry(StartFocus focus) const;
    // Quick paste: numbers the first `count` copies of `from` (nullopt: of the list as it is, for search results), in the
    // order they are shown. Goes with the content: setContent() starts without numbers.
    void setQuickNumbers(int count, std::optional<QuickPasteFrom> from);
    QModelIndex quickEntry(int number) const; // invalid when no copy has that number
    // Shows a password copy's text in place of ●●●● (wherever it is listed); an empty text
    // hides it again. clearRevealed() hides every one and wipes the texts.
    void setRevealed(qint64 id, const QString& text);
    void clearRevealed();
    bool hasRevealed() const { return m_revealedCount > 0; }

    // A copy by id: in the sections first, else in Favorites and the groups read so far. With `groupPath`: in that
    // group only, which is read for it.
    QModelIndex findEntry(qint64 id, const QString& groupPath = {});

private:
    struct Node;
    void appendEntries(Node* node, const std::vector<Entry>& entries, bool recent);
    Node* nodeFor(const QModelIndex& index) const;
    QModelIndex indexFor(const Node* node) const;
    std::unique_ptr<Node> makeEntryNode(const Entry& entry, Node* parent) const;

    template <typename F>
    void forEachEntryNode(Node* node, const F& visit);
    void readStarredGroups(Node* node, int& wanted);

    std::unique_ptr<Node> m_root;
    GroupReader m_readGroup;
    std::function<void()> m_more;
    std::vector<Node*> m_quick; // the numbered copies, number 1 first
    bool m_quickInTree = false; // they are in the group tree (starred), not in the sections
    int m_previewLines = 1;
    int m_revealedCount = 0;
};

} // namespace clipitto::ui
