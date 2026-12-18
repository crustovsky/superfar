// Tab, the marks: what a command acts on, the marks of folders left
// behind, marking by pattern. See tab.cpp for the rest of the class.
#include "pane/tab.h"

#include "counted.h"
#include "pane/listmodel.h"
#include "pane/listview.h"

std::vector<core::Location> Tab::selectedLocations() const
{
    std::vector<core::Location> out;
    if (model_->markedCount() > 0) {
        for (const QByteArray& name : model_->markedNamesInOrder())
            out.push_back(location_.descendant(name));
    } else if (const QByteArray name = currentName(); !name.isEmpty()) {
        out.push_back(location_.descendant(name));
    }
    return out;
}

std::vector<QByteArray> Tab::selectedNames() const
{
    if (model_->markedCount() > 0)
        return model_->markedNamesInOrder();
    const QByteArray name = currentName();
    return name.isEmpty() ? std::vector<QByteArray>() : std::vector<QByteArray>{name};
}

QByteArray Tab::nameOf(const core::Location& item) const
{
    if (!search_.isEmpty())
        return item.relativePathFrom(location_);
    if (item.parent() == location_)
        return item.basename();
    // A row inside an expanded folder is named by its path, as in a Find tab.
    const QByteArray below = model_->nested() ? item.relativePathFrom(location_) : QByteArray();
    return !below.isEmpty() && model_->rowOf(below) >= 0 ? below : QByteArray();
}

QString Tab::selectionText() const
{
    const int marked = model_->markedCount();
    if (marked > 0) {
        // A job takes every mark, so the prompt says when some of them
        // are not on screen.
        const int unseen = model_->markedNotShown();
        const QString items = counted(marked, tr("item"), tr("items"));
        return unseen > 0 ? tr("%1 (%2 not shown)").arg(items).arg(unseen) : items;
    }
    const QModelIndex idx = view_->currentIndex();
    return idx.isValid() ? model_->entryAt(idx.row()).display : QString();
}

int Tab::markedCount() const
{
    return model_->markedCount();
}

void Tab::clearMarks()
{
    model_->markAll(false);
}

void Tab::clearMarks(const QByteArray& viewKey)
{
    if (viewKey == this->viewKey())
        model_->markAll(false);
    else
        marks_.forget(viewKey);
}

QByteArray Tab::folderKey(const core::Location& dir)
{
    return dir.uri().toUtf8();
}

QByteArray Tab::viewKey() const
{
    // One folder view, one key: an archive folder and a search are not
    // the folder their location names.
    QByteArray key = folderKey(location_);
    if (isArchive())
        key += '\0' + archiveDir_;
    else if (!search_.isEmpty())
        key += '\0' + search_.toUtf8();
    return key;
}

void Tab::stashMarks()
{
    if (location_.isValid() && model_->markedCount() > 0)
        marks_.remember(viewKey(), model_->markedNames());
}

void Tab::restoreMarks()
{
    // A reload carries its marks itself; what the store holds for this
    // folder is spent either way, so a cleared set does not come back.
    QSet<QByteArray> names = marks_.take(viewKey());
    if (!pendingMarks_.isEmpty()) {
        names = std::move(pendingMarks_);
        pendingMarks_.clear();
    }
    if (!names.isEmpty())
        model_->applyMarks(names);
}

// The rows were in use before the load ended, and its end sorts them
// anew: a cursor moved off the first row, where the first batch put it,
// and marks set meanwhile win over what the load was to restore.
void Tab::keepWhatWasDone()
{
    if (view_->currentIndex().row() > 0)
        cursorName_ = currentName();
    const QSet<QByteArray> made = model_->markedNames();
    if (made.isEmpty())
        return;
    if (pendingMarks_.isEmpty())
        pendingMarks_ = marks_.take(viewKey());
    pendingMarks_.unite(made);
}

void Tab::markGlob(const QString& pattern, bool on)
{
    model_->markGlob(pattern, on);
}
