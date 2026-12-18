#include "core/sort.h"

#include "core/gobject.h"
#include "core/unixattrs.h"

#include <QString>

#include <algorithm>
#include <cstring>

namespace core {

void computeSortKey(Entry& entry)
{
    const QByteArray utf8 = entry.display.toUtf8();
    GStr key(g_utf8_collate_key_for_filename(utf8.constData(), utf8.size()));
    entry.sortKey = QByteArray(key.get());
}

namespace {

bool nameLess(const Entry& a, const Entry& b)
{
    const int c = std::strcmp(a.sortKey.constData(), b.sortKey.constData());
    if (c != 0)
        return c < 0;
    return a.name < b.name;
}

} // namespace

void sortByName(std::vector<Entry>& entries, bool ascending)
{
    std::sort(entries.begin(), entries.end(), [ascending](const Entry& a, const Entry& b) {
        if (a.isDir() != b.isDir())
            return a.isDir();
        return ascending ? nameLess(a, b) : nameLess(b, a);
    });
}

namespace {

// -1, 0, 1 on the sort value alone; name ties are broken by the caller.
// Folders without a value compare after those with one, whatever the
// direction, so the unknown ones do not jump to the top on a reverse.
template <typename Value>
int compareValue(const Value& a, const Value& b, bool ascending)
{
    if (a == b)
        return 0;
    return (a < b) == ascending ? -1 : 1;
}

} // namespace

QStringView extensionOf(const Entry& entry)
{
    if (entry.isDir())
        return {};
    // A Find row is a path below the root: the name is its last part.
    const QStringView name = QStringView(entry.display).mid(entry.display.lastIndexOf(QLatin1Char('/')) + 1);
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    return dot <= 0 ? QStringView() : name.mid(dot + 1);
}

void sortEntries(std::vector<Entry>& entries, SortBy by, bool ascending,
                 const QHash<QByteArray, quint64>& folderValues, IdNames* names)
{
    if (by == SortBy::Name) {
        sortByName(entries, ascending);
        return;
    }
    auto folderValue = [&folderValues](const Entry& e, quint64* value) {
        const auto it = folderValues.constFind(e.name);
        if (it == folderValues.cend())
            return false;
        *value = it.value();
        return true;
    };
    std::sort(entries.begin(), entries.end(), [&](const Entry& a, const Entry& b) {
        if (a.isDir() != b.isDir())
            return a.isDir();
        int c = 0;
        if (by == SortBy::Modified) {
            c = compareValue(a.modified, b.modified, ascending);
        } else if (by == SortBy::Permissions) {
            c = compareValue(a.mode & 07777u, b.mode & 07777u, ascending);
        } else if (by == SortBy::Extension) {
            const int order = extensionOf(a).compare(extensionOf(b), Qt::CaseInsensitive);
            c = order == 0 ? 0 : (order < 0) == ascending ? -1 : 1;
        } else if (by == SortBy::Owner) {
            // Most rows share an owner: the names are asked for only
            // where the ids differ.
            if (a.uid != b.uid)
                c = names ? compareValue(names->user(a.uid), names->user(b.uid), ascending)
                          : compareValue(a.uid, b.uid, ascending);
            if (c == 0 && a.gid != b.gid)
                c = names ? compareValue(names->group(a.gid), names->group(b.gid), ascending)
                          : compareValue(a.gid, b.gid, ascending);
        } else if (a.isDir()) {
            quint64 va = 0, vb = 0;
            const bool ha = folderValue(a, &va), hb = folderValue(b, &vb);
            if (ha != hb)
                return ha;
            if (ha)
                c = compareValue(va, vb, ascending);
        } else if (by == SortBy::Size) {
            c = compareValue(a.size, b.size, ascending);
        }
        if (c != 0)
            return c < 0;
        return ascending ? nameLess(a, b) : nameLess(b, a);
    });
}

const char* sortName(SortBy by)
{
    switch (by) {
    case SortBy::Size: return "size";
    case SortBy::Modified: return "modified";
    case SortBy::Items: return "items";
    case SortBy::Permissions: return "permissions";
    case SortBy::Owner: return "owner";
    case SortBy::Extension: return "extension";
    case SortBy::Name: break;
    }
    return "name";
}

SortBy sortFromName(const QString& name)
{
    for (SortBy by : {SortBy::Size, SortBy::Modified, SortBy::Items, SortBy::Permissions, SortBy::Owner, SortBy::Extension})
        if (name == QLatin1String(sortName(by)))
            return by;
    return SortBy::Name;
}

} // namespace core
