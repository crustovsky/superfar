// Tab, Find in tree: the tab lists what a search found below a root.
// See tab.cpp for the rest of the class.
#include "pane/tab.h"

#include "core/listing.h"
#include "counted.h"
#include "pane/expander.h"
#include "pane/listmodel.h"

void Tab::search(const core::Location& root, const QString& pattern)
{
    if (!root.isValid() || pattern.isEmpty())
        return;
    ++generation_;
    const bool again = root == location_ && pattern == search_;  // a reload keeps the quick filter
    listing_->cancel();
    monitor_->stop();
    location_ = root;
    search_ = pattern;
    spaceText_.clear();
    if (!again)
        model_->setFilter(QString());
    expander_->setRoot(root);
    model_->reset(root);
    loading_ = true;
    finder_->start(root, pattern, generation_);
    Q_EMIT locationChanged(location_);
    Q_EMIT statusChanged(tr("Searching for %1").arg(pattern), QString());
}

void Tab::onSearchFinished(quint64 generation, quint64 scanned)
{
    if (generation != generation_)
        return;
    keepWhatWasDone();
    loading_ = false;
    model_->finishLoad();
    showCursorTarget();
    restoreMarks();
    placeCursor();
    Q_EMIT statusChanged(tr("%1 for %2, %3 scanned").arg(counted(model_->rowCount(), tr("match"), tr("matches")), search_,
                                                             counted(static_cast<qint64>(scanned), tr("entry"), tr("entries"))),
                         QString());
    Q_EMIT loaded();
}
