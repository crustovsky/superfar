// Tab, the folders expanded inside its list. See tab.cpp for the rest
// of the class, expander.h for the listings and listmodel_nest.cpp for
// the rows.
#include "pane/tab.h"

#include "pane/expander.h"
#include "pane/listmodel.h"
#include "pane/listview.h"

#include <QScrollBar>

void Tab::wireExpander()
{
    connect(expander_, &Expander::listed, this, [this](const QByteArray& path, std::vector<core::Entry> entries) {
        // An open editor would be closed by the reset: the reload that
        // follows it brings this folder up to date.
        if (view_->isEditing()) {
            dirty_ = true;
            return;
        }
        changeNesting([&] {
            if (!model_->setChildren(path, std::move(entries)))
                expander_->collapse(path);  // its folder is no row: nothing to stand under
        });
    });
    connect(expander_, &Expander::failed, this, [this](const QByteArray& path, const QString& error, bool asked) {
        changeNesting([&] { model_->removeChildren(path); });
        if (asked)
            Q_EMIT message(error);
    });
    // Rule 13: a tab that is not shown only notes it.
    connect(expander_, &Expander::changed, this, [this](const QByteArray& path) {
        if (!current_ || view_->isEditing())
            dirty_ = true;
        else
            expander_->relist(path);
    });
    connect(view_, &ListView::branchClicked, this, [this](const QModelIndex& index) {
        view_->setCurrentIndex(index);
        const QByteArray name = model_->entryAt(index.row()).name;
        if (model_->isExpanded(name))
            collapse();
        else
            expand();
    });
}

// The rows change under the cursor: it stays with its item, and the
// list where it was scrolled to.
void Tab::changeNesting(const std::function<void()>& change)
{
    if (loading_) {
        change();  // the load's end places the cursor
        return;
    }
    cursorName_ = currentName();
    cursorRow_ = view_->currentIndex().row();
    scrollValue_ = view_->verticalScrollBar()->value();
    change();
    placeCursor();
    updateStatus();
}

bool Tab::isExpanded(const QByteArray& name) const
{
    return model_->isExpanded(name);
}

void Tab::expand()
{
    const QModelIndex cur = view_->currentIndex();
    if (!cur.isValid())
        return;
    if (isArchive() || !search_.isEmpty()) {
        Q_EMIT message(tr("Folders expand in a folder's own list"));
        return;
    }
    const core::Entry& e = model_->entryAt(cur.row());
    if (!e.isDir() || model_->isExpanded(e.name))
        return;
    if (!model_->filter().isEmpty())
        setFilter(QString());  // a filtered list is flat: what opens would not show as inside
    expander_->expand(currentName(), true);
}

void Tab::collapse()
{
    const QByteArray name = currentName();
    if (name.isEmpty())
        return;
    // The cursor's own folder if it is open, else the one it is in.
    const QByteArray folder = model_->isExpanded(name) ? name : name.left(std::max<qsizetype>(0, name.lastIndexOf('/')));
    if (folder.isEmpty() || !model_->isExpanded(folder))
        return;
    expander_->collapse(folder);
    changeNesting([&] { model_->removeChildren(folder); });
    if (const int row = model_->rowOf(folder); row >= 0 && folder != name)
        view_->setCurrentIndex(model_->index(row, 0));
}

// The load is complete and the model has put back what it held: the
// folders that are gone are closed, the rest listed again behind it.
void Tab::refreshExpanded()
{
    if (expander_->isEmpty())
        return;
    expander_->keepOnly(model_->expandedFolders());
    expander_->relistAll();
}

void Tab::relistExpanded(const core::Location& dir)
{
    if (expander_->isEmpty() || dir == location_)
        return;
    const QByteArray path = dir.relativePathFrom(location_);
    if (!path.isEmpty() && expander_->has(path))
        expander_->relist(path);
}
