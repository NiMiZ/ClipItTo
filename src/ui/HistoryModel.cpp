#include "HistoryModel.h"

#include "GroupPath.h"
#include "PasswordVault.h"
#include "Previews.h"

#include <QColor>
#include <QStringList>
#include <QHash>
#include <QLocale>
#include <QPixmap>
#include <QPixmapCache>

#include <optional>

namespace clipitto::ui {

QString previewText(const QString& content, int maxChars)
{
    // Look at a bounded prefix so huge clips don't cost a full scan per repaint.
    QString text = content.left(maxChars * 2).simplified();
    if (text.size() > maxChars) {
        text.truncate(maxChars);
        text += QChar(0x2026); // …
    }
    return text;
}

QStringList previewLines(const QString& content, int count, int maxChars)
{
    QStringList lines;
    bool more = false;
    // Bounded prefix again: enough for `count` long lines plus one to detect "more".
    const QString prefix = content.left((count + 1) * maxChars * 2);
    for (const QString& raw : prefix.split(QLatin1Char('\n'))) {
        const QString line = raw.simplified();
        if (line.isEmpty()) {
            continue;
        }
        if (lines.size() == count) {
            more = true;
            break;
        }
        lines << (line.size() > maxChars ? line.left(maxChars) + QChar(0x2026) : line);
    }
    if ((more || prefix.size() < content.size()) && !lines.isEmpty() && !lines.last().endsWith(QChar(0x2026))) {
        lines.last() += QChar(0x2026);
    }
    return lines;
}

QString relativeTime(const QDateTime& then, const QDateTime& now)
{
    if (!then.isValid()) {
        return {};
    }
    const qint64 secs = then.secsTo(now);
    if (secs < 60) {
        return QStringLiteral("now");
    }
    if (secs < 3600) {
        return QStringLiteral("%1m").arg(secs / 60);
    }
    if (secs < 86400) {
        return QStringLiteral("%1h").arg(secs / 3600);
    }
    if (secs < 7 * 86400) {
        return QStringLiteral("%1d").arg(secs / 86400);
    }
    return QLocale().toString(then.toLocalTime().date(), QLocale::ShortFormat);
}

struct HistoryModel::Node {
    Kind kind = Kind::Header;
    QString label; // header text / group leaf name
    QString path; // group path: groups, and copies inside the group tree
    Entry entry;
    QString title;
    QString preview;
    QByteArray thumbnail; // pictures: PNG, decoded when first painted (see ThumbnailRole)
    // Worked out from the text when first asked (every paint asks) and kept while the node lives.
    mutable std::optional<QColor> color;
    mutable std::optional<QStringList> files;
    bool revealed = false; // a password copy whose text is in `preview` for now
    int count = 0;
    int starred = 0; // groups: starred copies directly in it
    bool unread = false; // groups: the copies are not in `children` yet
    int quickNumber = 0;
    Node* parent = nullptr;
    int row = 0;
    std::vector<std::unique_ptr<Node>> children;
    bool recent = false;

    Node* add(std::unique_ptr<Node> child)
    {
        child->parent = this;
        child->row = int(children.size());
        children.push_back(std::move(child));
        return children.back().get();
    }
};

HistoryModel::HistoryModel(QObject* parent) : QAbstractItemModel(parent), m_root(std::make_unique<Node>()) {}

HistoryModel::~HistoryModel() = default;

void HistoryModel::setPreviewLines(int lines)
{
    m_previewLines = qMax(1, lines);
}

std::unique_ptr<HistoryModel::Node> HistoryModel::makeEntryNode(const Entry& entry, Node* parent) const
{
    auto node = std::make_unique<Node>();
    node->kind = Kind::Entry;
    node->entry = entry;
    node->path = parent && (parent->kind == Kind::Group || parent->kind == Kind::Favorites) ? parent->path : QString();
    // Precomputed once per refresh instead of on every paint.
    if (entry.secret) {
        // Title: the note (by default the app it was copied from), else "Password"; the
        // password itself only ever as ●●●● here (see setRevealed).
        node->title = entry.note.isEmpty() ? entry.content : entry.note;
        node->preview = hiddenPassword();
        return node;
    }
    if (entry.image) {
        // Title: the note if there is one, else the label ("Image 1920×1080"); with a note,
        // the label follows as the preview.
        node->title = entry.note.isEmpty() ? entry.content : entry.note;
        node->preview = entry.note.isEmpty() ? QString() : entry.content;
        node->thumbnail = entry.thumbnail;
        return node;
    }
    if (m_previewLines == 1) {
        node->title = entry.note.isEmpty() ? previewText(entry.content) : entry.note;
        node->preview = entry.note.isEmpty() ? QString() : previewText(entry.content);
    } else {
        QStringList lines = previewLines(entry.content, m_previewLines);
        if (entry.note.isEmpty()) {
            node->title = lines.isEmpty() ? QString() : lines.takeFirst();
        } else {
            node->title = entry.note;
        }
        node->preview = lines.join(QLatin1Char('\n'));
    }
    return node;
}

void HistoryModel::setContent(std::vector<Section> sections, const std::vector<GroupData>& groupList,
                              const std::vector<Entry>& favorites, GroupReader readGroup)
{
    clearRevealed(); // wipes revealed passwords; a refresh hides them again
    beginResetModel();
    m_quick.clear();
    m_root = std::make_unique<Node>();
    m_readGroup = std::move(readGroup);
    m_more = {};

    if (!groupList.empty() || !favorites.empty()) {
        auto rootNode = std::make_unique<Node>();
        rootNode->kind = Kind::GroupsRoot;
        rootNode->label = tr("Groups");
        Node* root = m_root->add(std::move(rootNode));

        // Favorites always comes first, even when empty, so its place never moves.
        auto favoritesNode = std::make_unique<Node>();
        favoritesNode->kind = Kind::Favorites;
        favoritesNode->label = tr("Favorites");
        favoritesNode->path = favoritesPath();
        Node* favoritesGroup = root->add(std::move(favoritesNode));
        for (const Entry& e : favorites) {
            favoritesGroup->add(makeEntryNode(e, favoritesGroup));
        }
        favoritesGroup->count = int(favorites.size());
        root->count += favoritesGroup->count;

        // Parents come before children (sorted paths), so each parent node already exists.
        QHash<QString, Node*> byPath;
        for (const GroupData& g : groupList) {
            const QString parentPath = groups::parent(g.path);
            Node* parent = parentPath.isEmpty() ? root : byPath.value(parentPath, root);
            auto node = std::make_unique<Node>();
            node->kind = Kind::Group;
            node->label = groups::leaf(g.path);
            node->path = g.path;
            node->starred = g.starredCount;
            node->unread = g.clipCount > 0 && m_readGroup;
            Node* group = parent->add(std::move(node));
            byPath.insert(g.path, group);
            for (Node* n = group; n; n = n->parent) { // counts roll up to every ancestor
                n->count += g.clipCount;
            }
        }
    }

    for (Section& section : sections) {
        if (!section.header.isEmpty()) {
            auto header = std::make_unique<Node>();
            header->kind = Kind::Header;
            header->label = section.header;
            m_root->add(std::move(header));
        }
        for (const Entry& e : section.entries) {
            m_root->add(makeEntryNode(e, m_root.get()))->recent = section.recent;
        }
    }
    endResetModel();
}

void HistoryModel::loadMore()
{
    if (const auto more = m_more) { // a copy: it may set another one
        more();
    }
}

void HistoryModel::addEntries(const std::vector<Entry>& entries)
{
    appendEntries(m_root.get(), entries, !m_root->children.empty() && m_root->children.back()->recent);
}

void HistoryModel::appendEntries(Node* node, const std::vector<Entry>& entries, bool recent)
{
    if (entries.empty()) {
        return;
    }
    const int first = int(node->children.size());
    beginInsertRows(indexFor(node), first, first + int(entries.size()) - 1);
    for (const Entry& e : entries) {
        node->add(makeEntryNode(e, node))->recent = recent;
    }
    endInsertRows();
}

HistoryModel::Node* HistoryModel::nodeFor(const QModelIndex& index) const
{
    return index.isValid() ? static_cast<Node*>(index.internalPointer()) : m_root.get();
}

QModelIndex HistoryModel::indexFor(const Node* node) const
{
    return node && node != m_root.get() ? createIndex(node->row, 0, const_cast<Node*>(node)) : QModelIndex();
}

QModelIndex HistoryModel::index(int row, int column, const QModelIndex& parent) const
{
    const Node* p = nodeFor(parent);
    if (column != 0 || row < 0 || row >= int(p->children.size())) {
        return {};
    }
    return createIndex(row, 0, p->children[std::size_t(row)].get());
}

QModelIndex HistoryModel::parent(const QModelIndex& child) const
{
    return child.isValid() ? indexFor(nodeFor(child)->parent) : QModelIndex();
}

int HistoryModel::rowCount(const QModelIndex& parent) const
{
    return parent.column() > 0 ? 0 : int(nodeFor(parent)->children.size());
}

int HistoryModel::columnCount(const QModelIndex&) const
{
    return 1;
}

bool HistoryModel::hasChildren(const QModelIndex& parent) const
{
    return canFetchMore(parent) || rowCount(parent) > 0;
}

bool HistoryModel::canFetchMore(const QModelIndex& parent) const
{
    return nodeFor(parent)->unread;
}

void HistoryModel::fetchMore(const QModelIndex& parent)
{
    Node* group = nodeFor(parent);
    if (!group->unread) {
        return;
    }
    const auto entries = m_readGroup(group->path);
    if (!entries) {
        return; // opening the group again tries again
    }
    group->unread = false;
    appendEntries(group, *entries, /*recent=*/false); // after the sub-groups
}

QVariant HistoryModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const Node* n = nodeFor(index);
    switch (role) {
    case KindRole:
        return int(n->kind);
    case IsHeaderRole:
        return n->kind == Kind::Header;
    case PathRole:
        return n->path;
    case CountRole:
        return n->count;
    case IdRole:
        return n->kind == Kind::Entry ? n->entry.id : qint64(0);
    default:
        break;
    }
    if (n->kind != Kind::Entry) {
        return role == Qt::DisplayRole || role == TitleRole ? QVariant(n->label) : QVariant();
    }
    const Entry& e = n->entry;
    switch (role) {
    case Qt::DisplayRole:
    case TitleRole:
        return n->title;
    case PreviewRole:
        return n->preview;
    case Qt::ToolTipRole:
        // Pictures show a preview instead; passwords never show their text in a tooltip.
        // Escaped: Qt shows a tooltip that looks like HTML as rich text, and a copied <img> would then be loaded
        // (from a network share, on hover).
        // pre-wrap keeps spaces and indentation, and long lines still wrap.
        return e.image || e.secret
            ? QVariant()
            : QVariant(QStringLiteral("<p style='white-space:pre-wrap'>%1</p>").arg(e.content.left(2000).toHtmlEscaped()));
    case SecretRole:
        return e.secret;
    case ColorRole: {
        if (e.image || e.secret) {
            return QColor();
        }
        if (!n->color) {
            const auto c = preview::colorOf(e.content);
            n->color = c ? QColor(c->r, c->g, c->b, c->a) : QColor();
        }
        return *n->color;
    }
    case FilesRole:
        if (e.image || e.secret) {
            return QStringList();
        }
        if (!n->files) {
            n->files = preview::filePaths(e.content);
        }
        return *n->files;
    case IsImageRole:
        return !n->thumbnail.isEmpty();
    case AutoFiledRole:
        return e.autoFiled && !e.group.isEmpty();
    case PasteOnceRole:
        return e.pasteOnce;
    case ForgetsRole:
        return e.forgets;
    case SnippetRole:
        return e.snippet;
    case QuickNumberRole:
        return n->quickNumber;
    case QuickColumnRole:
        return !m_quick.empty() && m_quickInTree == (n->parent != m_root.get());
    case FavoriteRole:
        return e.favorite;
    case HasNoteRole:
        return !e.note.isEmpty();
    case PinnedRole:
        return e.pinned();
    case ThumbnailRole: {
        if (n->thumbnail.isEmpty()) {
            return QPixmap();
        }
        // Decoded only for rows that get painted, and kept across refreshes.
        const QString key = thumbnailKey(e.contentHash);
        QPixmap pixmap;
        if (!QPixmapCache::find(key, &pixmap)) {
            pixmap.loadFromData(n->thumbnail, "PNG");
            QPixmapCache::insert(key, pixmap);
        }
        return pixmap;
    }
    case GroupRole:
        return e.group;
    case LastUsedRole:
        return e.lastUsed;
    default:
        return {};
    }
}

template <typename F>
void HistoryModel::forEachEntryNode(Node* node, const F& visit)
{
    for (const auto& child : node->children) {
        if (child->kind == Kind::Entry) {
            visit(child.get());
        }
        forEachEntryNode(child.get(), visit);
    }
}

void HistoryModel::setRevealed(qint64 id, const QString& text)
{
    forEachEntryNode(m_root.get(), [&](Node* n) {
        if (n->entry.id != id || !n->entry.secret) {
            return;
        }
        if (n->revealed) {
            PasswordVault::wipe(n->preview);
            --m_revealedCount;
        }
        n->revealed = !text.isEmpty();
        // On its one line, exactly as typed (spaces kept); line breaks shown as ⏎.
        n->preview = n->revealed ? QString(text).replace(QLatin1Char('\n'), QStringLiteral("⏎")) : hiddenPassword();
        m_revealedCount += n->revealed ? 1 : 0;
        const QModelIndex index = indexFor(n);
        emit dataChanged(index, index, {PreviewRole});
    });
}

void HistoryModel::clearRevealed()
{
    if (m_revealedCount == 0) {
        return;
    }
    forEachEntryNode(m_root.get(), [&](Node* n) {
        if (n->revealed) {
            PasswordVault::wipe(n->preview);
            n->preview = hiddenPassword();
            n->revealed = false;
            const QModelIndex index = indexFor(n);
            emit dataChanged(index, index, {PreviewRole});
        }
    });
    m_revealedCount = 0;
}

Qt::ItemFlags HistoryModel::flags(const QModelIndex& index) const
{
    if (!index.isValid() || nodeFor(index)->kind == Kind::Header) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

HistoryModel::Kind HistoryModel::kindAt(const QModelIndex& index) const
{
    return index.isValid() ? nodeFor(index)->kind : Kind::Header;
}

const Entry* HistoryModel::entryAt(const QModelIndex& index) const
{
    const Node* n = index.isValid() ? nodeFor(index) : nullptr;
    return n && n->kind == Kind::Entry ? &n->entry : nullptr;
}

QString HistoryModel::pathAt(const QModelIndex& index) const
{
    return index.isValid() ? nodeFor(index)->path : QString();
}

bool HistoryModel::isRecent(const QModelIndex& index) const
{
    return index.isValid() && nodeFor(index)->recent;
}

bool HistoryModel::isExpandable(const QModelIndex& index) const
{
    const Kind kind = kindAt(index);
    return (kind == Kind::GroupsRoot || kind == Kind::Group || kind == Kind::Favorites) && hasChildren(index);
}

QModelIndex HistoryModel::groupsRoot() const
{
    for (const auto& child : m_root->children) {
        if (child->kind == Kind::GroupsRoot) {
            return indexFor(child.get());
        }
    }
    return {};
}

QModelIndex HistoryModel::findGroup(const QString& path) const
{
    const QModelIndex root = groupsRoot();
    if (path.isEmpty() || !root.isValid()) {
        return root;
    }
    if (path == favoritesPath()) {
        for (const auto& child : nodeFor(root)->children) {
            if (child->kind == Kind::Favorites) {
                return indexFor(child.get());
            }
        }
        return {};
    }
    // Walk down level by level.
    const Node* node = nodeFor(root);
    for (const QString& level : path.split(groups::kSeparator)) {
        const Node* next = nullptr;
        for (const auto& child : node->children) {
            if (child->kind == Kind::Group && child->label == level) {
                next = child.get();
                break;
            }
        }
        if (!next) {
            return {};
        }
        node = next;
    }
    return indexFor(node);
}

QModelIndex HistoryModel::firstEntry() const
{
    for (const auto& child : m_root->children) {
        if (child->kind == Kind::Entry) {
            return indexFor(child.get());
        }
    }
    return {};
}

QModelIndex HistoryModel::firstEntry(StartFocus focus) const
{
    if (focus == StartFocus::Unsaved) {
        // The top of Recent, saved or not: after the Pinned section when there is one (a second
        // header). Search results have no headers and are newest first, so the top one is it.
        int headers = 0;
        for (const auto& child : m_root->children) {
            if (child->kind == Kind::Header) {
                ++headers;
            } else if (child->kind == Kind::Entry && headers != 1) {
                return indexFor(child.get());
            }
        }
        return firstEntry();
    }
    for (const auto& child : m_root->children) {
        if (child->kind != Kind::Entry) {
            continue;
        }
        if (focus == StartFocus::Pinned ? child->entry.pinned() : !child->entry.group.isEmpty()) {
            return indexFor(child.get());
        }
    }
    return firstEntry();
}

// Reads the groups that hold the next `wanted` starred copies, in the order they are shown.
void HistoryModel::readStarredGroups(Node* node, int& wanted)
{
    for (std::size_t i = 0; i < node->children.size() && wanted > 0; ++i) {
        Node* child = node->children[i].get();
        if (child->kind == Kind::Favorites) {
            wanted -= int(child->children.size());
        } else if (child->kind == Kind::Group) {
            readStarredGroups(child, wanted); // its sub-groups come before its own copies
            if (child->starred > 0 && wanted > 0) {
                fetchMore(indexFor(child));
                wanted -= child->starred;
            }
        }
    }
}

void HistoryModel::setQuickNumbers(int count, std::optional<QuickPasteFrom> from)
{
    for (Node* n : m_quick) {
        n->quickNumber = 0;
    }
    m_quick.clear();
    m_quickInTree = from == QuickPasteFrom::Starred;
    const auto number = [&](Node* n) {
        if (int(m_quick.size()) < count) {
            m_quick.push_back(n);
            n->quickNumber = int(m_quick.size());
        }
    };
    if (m_quickInTree) {
        const QModelIndex root = groupsRoot(); // Favorites first, then the groups, as listed
        if (root.isValid()) {
            int wanted = count;
            readStarredGroups(nodeFor(root), wanted);
            forEachEntryNode(nodeFor(root), [&](Node* n) {
                if (n->entry.favorite) {
                    number(n);
                }
            });
        }
    } else {
        // Recent is the last section when there are two; with one header (nothing in Recent) the list is only Pinned.
        std::size_t start = 0;
        int headers = 0;
        if (from == QuickPasteFrom::Latest) {
            for (std::size_t i = 0; i < m_root->children.size(); ++i) {
                if (m_root->children[i]->kind == Kind::Header) {
                    start = i;
                    ++headers;
                }
            }
        }
        for (std::size_t i = start; headers != 1 && i < m_root->children.size(); ++i) {
            Node* n = m_root->children[i].get();
            if (n->kind == Kind::Entry && (from != QuickPasteFrom::Pinned || n->entry.pinned())) {
                number(n);
            }
        }
    }
    emit layoutChanged(); // the column may come or go on every row
}

QModelIndex HistoryModel::quickEntry(int number) const
{
    return number >= 1 && number <= int(m_quick.size()) ? indexFor(m_quick[std::size_t(number - 1)]) : QModelIndex();
}

QModelIndex HistoryModel::findEntry(qint64 id, const QString& groupPath)
{
    if (groupPath.isEmpty()) {
        for (const auto& child : m_root->children) {
            if (child->kind == Kind::Entry && child->entry.id == id) {
                return indexFor(child.get());
            }
        }
    } else if (const QModelIndex group = findGroup(groupPath); group.isValid()) {
        fetchMore(group);
    }
    // Depth-first through the group tree.
    std::vector<const Node*> stack;
    const QModelIndex root = groupsRoot();
    if (root.isValid()) {
        stack.push_back(nodeFor(root));
    }
    while (!stack.empty()) {
        const Node* node = stack.back();
        stack.pop_back();
        for (const auto& child : node->children) {
            if (child->kind == Kind::Entry && child->entry.id == id
                && (groupPath.isEmpty() || child->path == groupPath)) {
                return indexFor(child.get());
            }
            if (child->kind == Kind::Group || child->kind == Kind::Favorites) {
                stack.push_back(child.get());
            }
        }
    }
    return {};
}

} // namespace clipitto::ui
