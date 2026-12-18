// ListModel, the folders expanded in place. The entries stay one flat
// vector (rule 2): what is inside a folder is named by its path below
// the folder shown and sorted to stand right behind it.
#include "pane/listmodel.h"

#include <QHash>

namespace {

QByteArray parentOf(const QByteArray& name)
{
    const qsizetype slash = name.lastIndexOf('/');
    return slash < 0 ? QByteArray() : name.left(slash);
}

} // namespace

// The sort ordered all entries as if they were siblings, which puts any
// two that are in their right order. Kept per folder, that order is
// then laid out folder by folder.
void ListModel::nest()
{
    QHash<QByteArray, std::vector<quint32>> inside;
    std::vector<quint32> top;
    for (quint32 i = 0; i < entries_.size(); ++i) {
        const QByteArray& name = entries_[i].name;
        if (const qsizetype slash = name.lastIndexOf('/'); slash >= 0)
            inside[name.left(slash)].push_back(i);
        else
            top.push_back(i);
    }
    std::vector<core::Entry> out;
    out.reserve(entries_.size());
    const auto lay = [&](const auto& self, const std::vector<quint32>& group) -> void {
        for (quint32 idx : group) {
            out.push_back(std::move(entries_[idx]));
            if (!out.back().isDir())
                continue;
            if (const auto it = inside.constFind(out.back().name); it != inside.cend())
                self(self, it.value());
        }
    };
    lay(lay, top);
    entries_.swap(out);
}

// Takes away what is below parent: all of it, or all but what stands
// under an entry of the same name that stays.
void ListModel::dropBelow(const QByteArray& parent, const QSet<QByteArray>* staying)
{
    const QByteArray prefix = parent + '/';
    const auto goes = [&](const QByteArray& name) {
        if (!name.startsWith(prefix))
            return false;
        const qsizetype next = name.indexOf('/', prefix.size());
        // A direct entry is replaced by the listing; a deeper one stays
        // with the folder it is in, if the listing still has that.
        return next < 0 || !staying || !staying->contains(name.left(next));
    };
    for (const core::Entry& e : entries_)
        if (goes(e.name)) {
            metaCache_.remove(e.name);
            metaPending_.remove(e.name);
            dirCache_.remove(e.name);
            dirPending_.remove(e.name);
            thumbCache_.remove(e.name);
        }
    std::erase_if(entries_, [&](const core::Entry& e) { return goes(e.name); });
    // An open folder directly below stays open when the listing has it.
    const auto closes = [&](const QByteArray& name) {
        if (!name.startsWith(prefix))
            return false;
        const qsizetype next = name.indexOf('/', prefix.size());
        return !staying || !staying->contains(next < 0 ? name : name.left(next));
    };
    for (auto it = expanded_.begin(); it != expanded_.end();)
        it = closes(*it) ? expanded_.erase(it) : std::next(it);
}

void ListModel::rebuildKeepingMarks(const std::function<void()>& change)
{
    const QSet<QByteArray> marks = markedCount_ > 0 ? markedNames() : QSet<QByteArray>();
    beginResetModel();
    change();
    sortEntries();
    marked_.assign(entries_.size(), 0);
    markedCount_ = 0;
    rebuildRows();
    endResetModel();
    applyMarks(marks);  // also tells the status when one went with its row
    Q_EMIT marksChanged();
    requestSortValues();
}

bool ListModel::setChildren(const QByteArray& parent, std::vector<core::Entry> children)
{
    const bool there = std::any_of(entries_.cbegin(), entries_.cend(),
                                   [&](const core::Entry& e) { return e.isDir() && e.name == parent; });
    if (!there)
        return false;
    rebuildKeepingMarks([&] {
        QSet<QByteArray> staying;
        for (const core::Entry& e : children)
            if (e.isDir())
                staying.insert(e.name);
        dropBelow(parent, &staying);
        expanded_.insert(parent);
        entries_.insert(entries_.end(), std::make_move_iterator(children.begin()), std::make_move_iterator(children.end()));
    });
    return true;
}

void ListModel::removeChildren(const QByteArray& parent)
{
    if (!expanded_.contains(parent))
        return;
    rebuildKeepingMarks([&] {
        dropBelow(parent, nullptr);
        expanded_.remove(parent);
    });
}

QList<QByteArray> ListModel::expandedFolders() const
{
    QList<QByteArray> out = expanded_.values();
    std::sort(out.begin(), out.end());
    return out;
}

void ListModel::holdNested()
{
    held_.expanded = expanded_.values();
    held_.entries.clear();
    for (core::Entry& e : entries_)
        if (e.name.contains('/'))
            held_.entries.push_back(std::move(e));  // the reset that follows drops the husks
}

void ListModel::releaseNested()
{
    Held held = std::move(held_);
    held_ = {};
    if (held.expanded.isEmpty())
        return;
    // A folder is open again when it is still a folder here and the one
    // it is in is open: parents first.
    std::sort(held.expanded.begin(), held.expanded.end());
    QSet<QByteArray> folders;
    for (const core::Entry& e : entries_)
        if (e.isDir())
            folders.insert(e.name);
    for (const core::Entry& e : held.entries)
        if (e.isDir())
            folders.insert(e.name);
    for (const QByteArray& path : held.expanded) {
        const QByteArray parent = parentOf(path);
        if (folders.contains(path) && (parent.isEmpty() || expanded_.contains(parent)))
            expanded_.insert(path);
    }
    for (core::Entry& e : held.entries)
        if (expanded_.contains(parentOf(e.name)))
            entries_.push_back(std::move(e));
}

int ListModel::deepestLevel() const
{
    qsizetype deepest = 0;
    for (const QByteArray& folder : expanded_)
        deepest = std::max(deepest, folder.count('/') + 1);
    return static_cast<int>(deepest);
}
