// Table model over core's vector<Entry>. Rows are an index vector into the
// entries so hiding and sorting never copy entries, and nothing is
// allocated per row (rule 2). Size, date and icon are fetched when a row
// is first painted and cached by name (rule 1). Folders get their item
// count the same way; with recursive sizes on, a walk instead (rule 9).
#pragma once

#include "core/dirsize.h"
#include "core/entry.h"
#include "core/thumbnails.h"
#include "core/location.h"
#include "core/metadata.h"
#include "core/sort.h"
#include "core/unixattrs.h"
#include "pane/columns.h"

#include <QAbstractTableModel>
#include <QHash>
#include <QIcon>
#include <QSet>
#include <functional>
#include <vector>

class QTimer;

class ListModel : public QAbstractTableModel {
    Q_OBJECT
public:
    using Column = columns::Column;  // the table in columns.h
    using enum columns::Column;
    // PartialRole: a total still being walked. DepthRole: how many
    // folders the row is inside, -1 while the list is flat; ExpandedRole:
    // a folder whose entries follow it.
    enum Role { PartialRole = Qt::UserRole + 1, IsDirRole, DepthRole, ExpandedRole };
    static Column columnOf(core::SortBy by);
    static core::SortBy sortOf(int column);

    ListModel(core::DirSizePool* sizes, core::Thumbnailer* thumbs, QObject* parent = nullptr);

    // A new folder: drops entries and caches. again: the same folder is
    // listed anew, and what is inside its expanded folders is held back
    // to stand under those still there when the load is complete.
    void reset(const core::Location& dir, bool again = false);
    // Appends a batch while loading; the batch is sorted on its own.
    void append(std::vector<core::Entry> batch);
    // Known values for rows no query can answer (archive members).
    void presetMetadata(const QByteArray& name, const core::Metadata& meta);
    void presetDirCount(const QByteArray& name, quint64 direct);
    // The load is complete: one full sort and reset.
    void finishLoad();

    void setShowHidden(bool on);
    bool showHidden() const { return showHidden_; }

    // Folders expanded in place (listmodel_nest.cpp). Their entries are
    // rows like any other, named by their path below the folder shown
    // ("sub/file") and kept right after their folder by every sort.
    // setChildren puts a listing under its folder in place of what was
    // there (false: the folder is no row); removeChildren closes it and
    // all below. One reset each; marks stay with their names.
    bool setChildren(const QByteArray& parent, std::vector<core::Entry> children);
    void removeChildren(const QByteArray& parent);
    bool isExpanded(const QByteArray& name) const { return expanded_.contains(name); }
    bool nested() const { return !expanded_.isEmpty(); }
    QList<QByteArray> expandedFolders() const;  // parents before what is below them
    int deepestLevel() const;  // of a row inside an expanded folder; 0 while the list is flat

    // The order of the rows: one full sort and reset. Folders always
    // come first; under Items, and under Size with recursive sizes on,
    // they take their value from the counts and walks as these complete,
    // and resortNeeded() asks the tab for another sort (coalesced).
    void setSort(core::SortBy by, bool ascending);
    core::SortBy sortBy() const { return sortBy_; }
    bool sortAscending() const { return sortAscending_; }
    void resort();  // the same order again with the values known now; marks stay

    // Quick filter: a row stays when the text matches its name as a
    // subsequence, case-insensitive; prefix matches sort first, then
    // substrings, then the rest, each group in name order.
    void setFilter(const QString& text);
    // The listing that follows the last reset came by itself (the monitor
    // saw a change): totals of its folders may come from the cache. Any
    // other listing was asked for, and walks them anew.
    void trustCachedSizes() { freshSizes_ = false; }
    // The tab is shown again: what pauseWork cancelled and an order by
    // count or size still needs is asked for anew.
    void resumeWork() { requestSortValues(); }
    const QString& filter() const { return filter_; }
    // An entry that would show but for the filter.
    bool filteredOut(const QByteArray& name) const;
    // Marks every visible row whose name matches the glob.
    void markGlob(const QString& pattern, bool on);

    // Recursive sizes and counts for every folder row as it is painted.
    // Off, folders show their direct item count and only an explicit
    // requestSize() (F3) walks a tree.
    void setRecursiveSizes(bool on);
    bool recursiveSizes() const { return recursive_; }
    // Thumbnails from tumbler for rows whose type it supports; the view
    // grows its rows to show them.
    void setThumbnails(bool on);
    core::Thumbnailer* thumbnailer() const { return thumbs_; }
    bool thumbnails() const { return thumbnails_; }
    void requestSize(int row);
    // Whether folder sizes and counts are worked out for this folder
    // on their own: local ones, and administrator tabs when asked for.
    bool walksHere() const;
    // Stops walks and counts in flight; rows ask again when painted.
    void pauseWork();

    // Marks (the selection) live here, separate from the cursor. They are
    // per entry, so hiding rows keeps them; a load clears them and the
    // tab restores them by name.
    bool isMarked(int row) const { return marked_[rows_[row]] != 0; }
    void setMarked(int row, bool on);
    void toggleMarked(int row) { setMarked(row, !isMarked(row)); }
    // On: every row shown. Off: every mark, shown or not.
    void markAll(bool on);
    void invertMarks();  // the rows shown
    int markedCount() const { return markedCount_; }
    int markedNotShown() const;  // marks on entries a filter keeps out of the list
    QSet<QByteArray> markedNames() const;
    std::vector<QByteArray> markedNamesInOrder() const;  // list order, hidden included
    bool allMarked(const std::function<bool(const core::Entry&)>& test) const;
    void applyMarks(const QSet<QByteArray>& names);

    // A mode or owner change that already happened on disk: the row
    // shows it without a reload.
    void updateAttributes(const QByteArray& name, std::optional<quint32> permissions, const core::OwnerChange& owner);

    // An entry that changed on disk where it is (a file being written,
    // a chmod from elsewhere): size, date, mode and owner are taken from
    // fresh and its row repaints, with no reset; a hidden or filtered
    // one is updated too. The row keeps its place until the next sort.
    void updateEntry(const core::Entry& fresh);

    // A rename that already happened on disk: the entry changes in place
    // and keeps its row until the next reload re-sorts, so an editor on
    // a neighbouring row survives.
    void renameInPlace(const QByteArray& name, const QByteArray& newName, const QString& display);

    int rowOf(const QByteArray& name) const;
    const core::Entry& entryAt(int row) const { return entries_[rows_[row]]; }
    const core::Entry& entryAtIndex(int index) const { return entries_[static_cast<size_t>(index)]; }  // hidden too
    int totalCount() const { return static_cast<int>(entries_.size()); }
    int hiddenCount() const;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    // Editing a name asks for a rename, a mode or owner cell for that
    // change; the tab performs it. Text that is no mode or names nobody
    // is turned down with editRejected().
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;

    // Drag and drop: the marks travel, or the dragged row when nothing
    // is marked; a drop lands in the folder row under it or in this
    // folder. The tab runs the resulting job.
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    Qt::DropActions supportedDragActions() const override { return Qt::CopyAction | Qt::MoveAction; }
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction | Qt::MoveAction; }
    bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                         const QModelIndex& parent) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                      const QModelIndex& parent) override;
    std::vector<core::Location> dragLocations(int row) const;

Q_SIGNALS:
    void marksChanged();
    void resortNeeded();
    void renameRequested(const QByteArray& name, const QString& newName);
    void modeRequested(const QByteArray& name, quint32 permissions);
    void ownerRequested(const QByteArray& name, const core::OwnerChange& owner);
    void editRejected(const QString& why);
    void dropRequested(const std::vector<core::Location>& sources, const core::Location& target, bool move);

private:
    void rebuildRows();
    void rowsRepaint();
    void sortEntries();
    void nest();  // each folder's entries behind it, in the order the sort gave them
    void dropBelow(const QByteArray& parent, const QSet<QByteArray>* staying);
    void rebuildKeepingMarks(const std::function<void()>& change);
    void holdNested();     // before the reset of a reload
    void releaseNested();  // into the entries of the completed load
    bool sortNeedsFolders() const;
    QHash<QByteArray, quint64> folderValues() const;
    void requestSortValues();
    const core::Metadata* metadata(const core::Entry& entry) const;
    const core::DirSize* dirSize(const core::Entry& entry) const;
    void onDirSize(quint64 generation, const QByteArray& name, const core::DirSize& size);
    QIcon thumbnail(const core::Entry& entry, const core::Metadata& meta) const;
    void onThumbnail(const QString& uri, const QString& path);
    QIcon icon(const core::Entry& entry) const;
    QIcon themeIcon(const QStringList& names) const;
    void onMetadata(quint64 generation, const QByteArray& name, const core::Metadata& meta);
    QString attributeText(const core::Entry& entry, int column, bool forEdit) const;

    core::Location dir_;
    std::vector<core::Entry> entries_;
    std::vector<quint32> rows_;  // visible entries, in display order
    std::vector<quint8> marked_;  // per entry
    int markedCount_ = 0;
    QHash<QByteArray, int> rowOfName_;
    QSet<QByteArray> expanded_;  // folders whose entries are among the rows
    struct Held {
        QList<QByteArray> expanded;
        std::vector<core::Entry> entries;
    } held_;  // over a reload
    bool showHidden_ = false;
    QString filter_;
    core::SortBy sortBy_ = core::SortBy::Name;
    bool sortAscending_ = true;
    QTimer* resortTimer_;

    core::MetadataQuery* meta_;
    quint64 metaGeneration_ = 0;
    mutable QHash<QByteArray, core::Metadata> metaCache_;
    mutable QSet<QByteArray> metaPending_;
    mutable QHash<QString, QIcon> iconCache_;
    mutable core::IdNames ids_;  // user and group names, for the Owner column and its order

    core::DirSizer* sizer_;
    core::Thumbnailer* thumbs_;
    bool recursive_ = false;
    bool freshSizes_ = true;  // totals are walked anew, not taken from the pool's cache
    bool thumbnails_ = false;
    mutable QHash<QByteArray, QIcon> thumbCache_;   // name -> icon, empty icon = none
    mutable QHash<QString, QByteArray> thumbPending_;  // uri -> name
    mutable QHash<QByteArray, core::DirSize> dirCache_;
    mutable QHash<QByteArray, bool> dirPending_;  // name -> recursive
};
