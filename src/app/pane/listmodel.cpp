#include "pane/listmodel.h"

#include "jobs/format.h"

#include "core/admin.h"
#include "core/match.h"
#include "core/sort.h"
#include "uris.h"

#include <QDateTime>
#include <QLocale>
#include <QMimeData>
#include <QRegularExpression>
#include <QTimer>
#include <algorithm>

#include <malloc.h>

ListModel::ListModel(core::DirSizePool* sizes, core::Thumbnailer* thumbs, QObject* parent)
    : QAbstractTableModel(parent)
    , resortTimer_(new QTimer(this))
    , meta_(new core::MetadataQuery(this))
    , sizer_(new core::DirSizer(sizes, this))
    , thumbs_(thumbs)
{
    resortTimer_->setSingleShot(true);
    resortTimer_->setInterval(300);
    connect(resortTimer_, &QTimer::timeout, this, &ListModel::resortNeeded);
    connect(meta_, &core::MetadataQuery::result, this, &ListModel::onMetadata);
    connect(sizer_, &core::DirSizer::result, this, &ListModel::onDirSize);
    connect(thumbs_, &core::Thumbnailer::ready, this, &ListModel::onThumbnail);
    connect(thumbs_, &core::Thumbnailer::failed, this, [this](const QString& uri) {
        const QByteArray name = thumbPending_.take(uri);
        if (!name.isEmpty())
            thumbCache_.insert(name, QIcon());  // remembered as "none"
    });
}

void ListModel::setThumbnails(bool on)
{
    if (on == thumbnails_)
        return;
    thumbnails_ = on;
    thumbCache_.clear();
    thumbPending_.clear();
    rowsRepaint();
}

QIcon ListModel::thumbnail(const core::Entry& entry, const core::Metadata& meta) const
{
    const auto it = thumbCache_.constFind(entry.name);
    if (it != thumbCache_.cend())
        return it.value();
    if (meta.contentType.isEmpty() || !thumbs_->supports(meta.contentType))
        return {};
    const QString uri = dir_.child(entry.name).uri();
    if (thumbPending_.contains(uri))
        return {};
    const QString path = thumbs_->request(uri, meta.contentType, core::Thumbnailer::Flavor::Normal,
                                          entry.symlink ? 0 : meta.modified);  // a link's time is not its target's
    if (path.isEmpty()) {
        thumbPending_.insert(uri, entry.name);
        return {};
    }
    const QIcon icon(path);
    thumbCache_.insert(entry.name, icon);
    return icon;
}

void ListModel::onThumbnail(const QString& uri, const QString& path)
{
    const QByteArray name = thumbPending_.take(uri);
    if (name.isEmpty())
        return;
    thumbCache_.insert(name, QIcon(path));
    const int row = rowOf(name);
    if (row >= 0)
        Q_EMIT dataChanged(index(row, NameColumn), index(row, NameColumn));
}

void ListModel::reset(const core::Location& dir, bool again)
{
    if (!again)
        held_ = {};
    else if (!expanded_.isEmpty())
        holdNested();  // none: a reload of a reload, what is held stays
    beginResetModel();
    dir_ = dir;
    freshSizes_ = true;
    std::vector<core::Entry>().swap(entries_);  // clear() would keep capacity
    std::vector<quint32>().swap(rows_);
    std::vector<quint8>().swap(marked_);
    markedCount_ = 0;
    rowOfName_.clear();
    expanded_.clear();
    metaCache_.clear();
    metaPending_.clear();
    dirCache_.clear();
    dirPending_.clear();
    thumbCache_.clear();
    thumbPending_.clear();
    ++metaGeneration_;
    meta_->cancelAll();
    sizer_->cancelAll();
    endResetModel();
    // Hand freed pages back so memory after leaving a big folder reflects
    // what is still held, not what glibc keeps around.
    malloc_trim(0);
}

void ListModel::append(std::vector<core::Entry> batch)
{
    if (batch.empty())
        return;
    // A batch on its own: folder values are mostly unknown while the
    // load streams, the full sort in finishLoad has them.
    core::sortEntries(batch, sortBy_, sortAscending_, {}, &ids_);

    // A filter kept over a reload holds for the rows that stream in too;
    // their order by rank waits for finishLoad, like the sort.
    const QString filter = filter_.toCaseFolded();
    std::vector<quint32> added;
    const auto base = static_cast<quint32>(entries_.size());
    for (quint32 i = 0; i < batch.size(); ++i)
        if ((showHidden_ || !batch[i].hidden)
            && (filter.isEmpty() || core::matchRank(batch[i].display.toCaseFolded(), filter) >= 0))
            added.push_back(base + i);
    entries_.insert(entries_.end(), std::make_move_iterator(batch.begin()),
                    std::make_move_iterator(batch.end()));
    marked_.resize(entries_.size(), 0);
    if (added.empty())
        return;

    const int first = static_cast<int>(rows_.size());
    beginInsertRows({}, first, first + static_cast<int>(added.size()) - 1);
    for (quint32 idx : added) {
        rowOfName_.insert(entries_[idx].name, static_cast<int>(rows_.size()));
        rows_.push_back(idx);
    }
    endInsertRows();
}

void ListModel::presetMetadata(const QByteArray& name, const core::Metadata& meta)
{
    metaCache_.insert(name, meta);
}

void ListModel::presetDirCount(const QByteArray& name, quint64 direct)
{
    core::DirSize d;
    d.ok = d.complete = true;
    d.direct = direct;
    dirCache_.insert(name, d);
}

void ListModel::finishLoad()
{
    beginResetModel();
    releaseNested();
    sortEntries();
    marked_.assign(entries_.size(), 0);  // sorted entries: marks are restored by name
    markedCount_ = 0;
    rebuildRows();
    endResetModel();
    Q_EMIT marksChanged();
    requestSortValues();
    // The batches and the outgrown vector buffers are garbage now; hand
    // their pages back so a big folder's footprint is what it holds.
    malloc_trim(0);
}

void ListModel::setShowHidden(bool on)
{
    if (on == showHidden_)
        return;
    showHidden_ = on;
    beginResetModel();
    rebuildRows();
    endResetModel();
    requestSortValues();
}

void ListModel::setRecursiveSizes(bool on)
{
    if (on == recursive_)
        return;
    recursive_ = on;
    pauseWork();
    if (!on) {
        // Finished walks keep their direct count and drop the rest, so
        // the folder shows what the plain mode would have found.
        for (auto& d : dirCache_)
            d.recursive = false;
    }
    rowsRepaint();
    if (sortBy_ == core::SortBy::Size || sortBy_ == core::SortBy::Items) {
        resortTimer_->start();  // the folder values changed meaning
        requestSortValues();
    }
}

void ListModel::requestSize(int row)
{
    const core::Entry& e = entryAt(row);
    if (!e.isDir())
        return;
    const auto have = dirCache_.constFind(e.name);
    if (have != dirCache_.cend() && (have->recursive || have->link))
        return;  // a link to a folder is never walked: its count is all there is
    if (dirPending_.value(e.name, false))
        return;
    dirPending_.insert(e.name, true);
    sizer_->request(dir_, e.name, metaGeneration_, true, true);  // asked for by hand: walked now
}

void ListModel::pauseWork()
{
    sizer_->cancelAll();
    dirPending_.clear();
    for (auto it = dirCache_.begin(); it != dirCache_.end();) {
        if (it->complete)
            ++it;
        else
            it = dirCache_.erase(it);
    }
}


void ListModel::rebuildRows()
{
    rows_.clear();
    rowOfName_.clear();
    const QString filter = filter_.toCaseFolded();
    std::vector<quint32> later[2];
    for (quint32 i = 0; i < entries_.size(); ++i) {
        if (!showHidden_ && entries_[i].hidden)
            continue;
        if (filter.isEmpty()) {
            rows_.push_back(i);
            continue;
        }
        const int rank = core::matchRank(entries_[i].display.toCaseFolded(), filter);
        if (rank == 0)
            rows_.push_back(i);
        else if (rank > 0)
            later[rank - 1].push_back(i);
    }
    for (const auto& group : later)
        rows_.insert(rows_.end(), group.begin(), group.end());
    for (quint32 row = 0; row < rows_.size(); ++row)
        rowOfName_.insert(entries_[rows_[row]].name, static_cast<int>(row));
}

void ListModel::setFilter(const QString& text)
{
    if (text == filter_)
        return;
    filter_ = text;
    beginResetModel();
    rebuildRows();
    endResetModel();
    // Marks on rows the filter hides still count; the status says so.
    Q_EMIT marksChanged();
}

bool ListModel::filteredOut(const QByteArray& name) const
{
    if (filter_.isEmpty() || rowOfName_.contains(name))
        return false;
    return std::ranges::any_of(entries_, [&](const core::Entry& e) { return e.name == name && (showHidden_ || !e.hidden); });
}

Qt::ItemFlags ListModel::flags(const QModelIndex& index) const
{
    if (!index.isValid())
        return Qt::ItemIsDropEnabled;  // empty space: into this folder
    Qt::ItemFlags f = QAbstractTableModel::flags(index) | Qt::ItemIsDragEnabled;
    const int column = index.column();
    if (column == NameColumn
        || ((column == PermissionsColumn || column == OwnerColumn) && entryAt(index.row()).mode != 0))
        f |= Qt::ItemIsEditable;
    if (entryAt(index.row()).isDir())
        f |= Qt::ItemIsDropEnabled;
    return f;
}

QStringList ListModel::mimeTypes() const
{
    return {QStringLiteral("text/uri-list"), QStringLiteral("x-special/gnome-copied-files")};
}

std::vector<core::Location> ListModel::dragLocations(int row) const
{
    std::vector<core::Location> out;
    if (markedCount_ > 0) {
        for (quint32 idx : rows_)
            if (marked_[idx])
                out.push_back(dir_.child(entries_[idx].name));
    } else if (row >= 0 && row < rowCount()) {
        out.push_back(dir_.child(entryAt(row).name));
    }
    return out;
}

QMimeData* ListModel::mimeData(const QModelIndexList& indexes) const
{
    return uris::make(dragLocations(indexes.isEmpty() ? -1 : indexes.first().row()), false);
}

bool ListModel::canDropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex&) const
{
    return uris::holdsFiles(data);
}

bool ListModel::dropMimeData(const QMimeData* data, Qt::DropAction action, int, int, const QModelIndex& parent)
{
    std::vector<core::Location> sources;
    bool cut = false;
    if (!uris::read(data, &sources, &cut))
        return false;
    core::Location target = dir_;
    if (parent.isValid() && entryAt(parent.row()).isDir())
        target = dir_.child(entryAt(parent.row()).name);
    for (const core::Location& s : sources)
        if (s == target || s.parent() == target)
            return false;  // onto itself or where it already is
    Q_EMIT dropRequested(sources, target, action == Qt::MoveAction);
    return true;
}

void ListModel::renameInPlace(const QByteArray& name, const QByteArray& newName, const QString& display)
{
    for (quint32 i = 0; i < entries_.size(); ++i) {
        core::Entry& e = entries_[i];
        if (e.name != name)
            continue;
        const int row = rowOf(name);
        e.name = newName;
        e.display = e.display.left(e.display.lastIndexOf(QLatin1Char('/')) + 1) + display;  // a Find row keeps its path
        core::computeSortKey(e);
        metaCache_.remove(name);
        metaPending_.remove(name);
        dirCache_.remove(name);
        dirPending_.remove(name);
        if (row >= 0) {
            rowOfName_.remove(name);
            rowOfName_.insert(newName, row);
            Q_EMIT dataChanged(index(row, 0), index(row, ColumnCount - 1));
        }
        return;
    }
}

int ListModel::rowOf(const QByteArray& name) const
{
    return rowOfName_.value(name, -1);
}

int ListModel::hiddenCount() const
{
    int n = 0;
    for (const auto& e : entries_)
        n += e.hidden ? 1 : 0;
    return n;
}

int ListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int ListModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant ListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount())
        return {};
    const core::Entry& e = entryAt(index.row());

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case NameColumn:
            // A filter lists what it finds inside expanded folders flat:
            // such a row says where it is.
            if (!expanded_.isEmpty() && !filter_.isEmpty())
                if (const qsizetype slash = e.name.lastIndexOf('/'); slash >= 0)
                    return QString(QString::fromUtf8(e.name.left(slash + 1)) + e.display);
            return e.display;
        case SizeColumn: {
            if (e.isDir()) {
                const core::DirSize* d = dirSize(e);
                if (!d || !d->ok || !d->recursive)
                    return {};
                return jobfmt::bytes(d->bytes);
            }
            return jobfmt::bytes(e.size);
        }
        case ItemsColumn: {
            if (!e.isDir())
                return {};
            const core::DirSize* d = dirSize(e);
            if (!d || !d->ok)
                return {};
            return QLocale().toString(static_cast<qint64>(d->recursive ? d->total() : d->direct));
        }
        case ModifiedColumn:
            if (e.modified == 0)
                return {};  // the backend did not say
            return QDateTime::fromSecsSinceEpoch(e.modified).toString("yyyy-MM-dd HH:mm");
        case PermissionsColumn:
        case OwnerColumn:
            return attributeText(e, index.column(), false);
        case ExtColumn:
            return core::extensionOf(e).toString();
        default:
            return {};
        }
    case Qt::EditRole:
        if (index.column() == PermissionsColumn || index.column() == OwnerColumn)
            return attributeText(e, index.column(), true);
        // The name alone: a Find row shows its path below the root.
        return index.column() == NameColumn ? QVariant(e.display.mid(e.display.lastIndexOf(QLatin1Char('/')) + 1)) : QVariant();
    case Qt::DecorationRole:
        if (index.column() == NameColumn)
            return icon(e);
        return {};
    case Qt::TextAlignmentRole:
        if (columns::spec(index.column()).rightAligned)
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        return {};
    case IsDirRole:
        return e.isDir();
    case DepthRole:
        return expanded_.isEmpty() || !filter_.isEmpty() ? -1 : static_cast<int>(e.name.count('/'));
    case ExpandedRole:
        return expanded_.contains(e.name);
    case PartialRole: {
        if (!e.isDir() || (index.column() != SizeColumn && index.column() != ItemsColumn))
            return false;
        const auto it = dirCache_.constFind(e.name);
        return it != dirCache_.cend() && !it->complete;
    }
    default:
        return {};
    }
}

QVariant ListModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    return columns::label(section);
}

const core::Metadata* ListModel::metadata(const core::Entry& entry) const
{
    const auto it = metaCache_.constFind(entry.name);
    if (it != metaCache_.cend())
        return &it.value();
    if (!metaPending_.contains(entry.name)) {
        metaPending_.insert(entry.name);
        meta_->request(dir_, entry.name, metaGeneration_);
    }
    return nullptr;
}

bool ListModel::walksHere() const
{
    // An administrator tab is the local disk read as root: the sizes
    // asked for with Ctrl+F5 are walked there too. The item counts
    // that come unasked are not: each goes through the admin daemon,
    // and once its authorisation has lapsed a mere repaint would put
    // up the password dialog.
    return dir_.isNative() || (recursive_ && core::admin::isAdmin(dir_));
}

const core::DirSize* ListModel::dirSize(const core::Entry& entry) const
{
    const auto it = dirCache_.constFind(entry.name);
    const core::DirSize* have = it != dirCache_.cend() ? &it.value() : nullptr;
    if (have && (have->recursive || !recursive_ || have->link))
        return have;
    // Automatic work stays on local filesystems (rule 9); F3 may still
    // ask for a remote folder explicitly.
    if (!walksHere())
        return have;
    const auto pending = dirPending_.constFind(entry.name);
    if (pending == dirPending_.cend() || (recursive_ && !pending.value())) {
        dirPending_.insert(entry.name, recursive_);
        sizer_->request(dir_, entry.name, metaGeneration_, recursive_, freshSizes_);
    }
    return have;
}

void ListModel::onDirSize(quint64 generation, const QByteArray& name, const core::DirSize& size)
{
    if (generation != metaGeneration_)
        return;
    if (size.complete)
        dirPending_.remove(name);
    const auto have = dirCache_.constFind(name);
    if (have != dirCache_.cend() && have->recursive && !size.recursive)
        return;  // a count that arrived after the walk; the walk wins
    dirCache_.insert(name, size);
    const int row = rowOf(name);
    if (row >= 0)
        Q_EMIT dataChanged(index(row, SizeColumn), index(row, ItemsColumn));
    if (size.complete && sortNeedsFolders())
        resortTimer_->start();
}

QIcon ListModel::icon(const core::Entry& entry) const
{
    if (entry.isDir())
        return themeIcon({QStringLiteral("folder")});
    const core::Metadata* m = metadata(entry);
    if (!m || m->iconNames.isEmpty())
        return themeIcon({QStringLiteral("text-x-generic")});
    if (thumbnails_) {
        const QIcon thumb = thumbnail(entry, *m);
        if (!thumb.isNull())
            return thumb;
    }
    return themeIcon(m->iconNames);
}

QIcon ListModel::themeIcon(const QStringList& names) const
{
    const QString key = names.join(QLatin1Char(','));
    const auto it = iconCache_.constFind(key);
    if (it != iconCache_.cend())
        return it.value();
    QIcon icon;
    for (const QString& n : names) {
        if (QIcon::hasThemeIcon(n)) {
            icon = QIcon::fromTheme(n);
            break;
        }
    }
    if (icon.isNull())
        icon = QIcon::fromTheme(QStringLiteral("text-x-generic"));
    iconCache_.insert(key, icon);
    return icon;
}

void ListModel::onMetadata(quint64 generation, const QByteArray& name, const core::Metadata& meta)
{
    if (generation != metaGeneration_)
        return;
    metaPending_.remove(name);
    metaCache_.insert(name, meta);
    const int row = rowOf(name);
    if (row >= 0)
        Q_EMIT dataChanged(index(row, 0), index(row, ColumnCount - 1));
}
