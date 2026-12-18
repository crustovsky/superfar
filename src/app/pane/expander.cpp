#include "pane/expander.h"

#include "core/listing.h"
#include "core/monitor.h"

#include <algorithm>

Expander::Expander(QObject* parent)
    : QObject(parent)
{
}

void Expander::close(Open& open)
{
    delete open.listing;
    delete open.monitor;
    open = Open();
}

void Expander::setRoot(const core::Location& root)
{
    for (Open& open : open_)
        close(open);
    open_.clear();
    root_ = root;
}

QList<QByteArray> Expander::paths() const
{
    QList<QByteArray> out = open_.keys();
    std::sort(out.begin(), out.end());  // "a" before "a/b"
    return out;
}

void Expander::expand(const QByteArray& path, bool asked)
{
    Open& open = open_[path];
    if (!open.listing) {
        open.listing = new core::Listing(this);
        open.monitor = new core::Monitor(this);
        // By generation: the path's entry may be gone, or made anew,
        // by the time a reply comes.
        const auto mine = [this, path](quint64 generation) -> Open* {
            const auto it = open_.find(path);
            return it != open_.end() && it->generation == generation ? &*it : nullptr;
        };
        connect(open.listing, &core::Listing::batch, this, [mine](quint64 generation, std::vector<core::Entry> entries) {
            if (Open* o = mine(generation))
                o->coming.insert(o->coming.end(), std::make_move_iterator(entries.begin()),
                                 std::make_move_iterator(entries.end()));
        });
        connect(open.listing, &core::Listing::finished, this, [this, mine, path](quint64 generation) {
            Open* o = mine(generation);
            if (!o)
                return;
            std::vector<core::Entry> entries = std::move(o->coming);
            o->coming = {};
            for (core::Entry& e : entries)
                e.name = path + '/' + e.name;
            o->monitor->watch(root_.descendant(path), o->listing->stamp());
            Q_EMIT listed(path, std::move(entries));
        });
        connect(open.listing, &core::Listing::failed, this,
                [this, mine, path](quint64 generation, const QString& message, core::ListFailure) {
            Open* o = mine(generation);
            if (!o)
                return;
            const bool asked = o->asked;
            collapse(path);
            Q_EMIT failed(path, message, asked);
        });
        connect(open.monitor, &core::Monitor::changed, this, [this, path] { Q_EMIT changed(path); });
        // One that only changed where it is: the folder is small beside
        // the tab's own, so it is listed again all the same.
        connect(open.monitor, &core::Monitor::entryChanged, this, [this, path](const QByteArray&, bool settled) {
            if (settled)
                Q_EMIT changed(path);
        });
    }
    open.asked = asked;
    open.coming.clear();
    open.generation = ++generation_;
    open.listing->start(root_.descendant(path), open.generation);
}

void Expander::collapse(const QByteArray& path)
{
    const QByteArray below = path + '/';
    for (auto it = open_.begin(); it != open_.end();) {
        if (it.key() == path || it.key().startsWith(below)) {
            close(*it);
            it = open_.erase(it);
        } else {
            ++it;
        }
    }
}

void Expander::relistAll()
{
    for (const QByteArray& path : paths())
        relist(path);
}

void Expander::keepOnly(const QList<QByteArray>& paths)
{
    for (const QByteArray& path : this->paths())
        if (!paths.contains(path) && open_.contains(path))
            collapse(path);
}
