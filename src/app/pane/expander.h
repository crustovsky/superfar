// The folders a tab shows expanded inside its list: one listing and one
// monitor each. A listing is handed over whole, its names already the
// row names (the path below the tab's folder), so the model can put it
// under its folder. Nothing is kept here but which folders are open.
#pragma once

#include "core/entry.h"
#include "core/location.h"

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <vector>

namespace core {
class Listing;
class Monitor;
}

class Expander : public QObject {
    Q_OBJECT
public:
    explicit Expander(QObject* parent = nullptr);

    // Another folder for the tab: nothing is expanded there.
    void setRoot(const core::Location& root);
    bool has(const QByteArray& path) const { return open_.contains(path); }
    bool isEmpty() const { return open_.isEmpty(); }
    QList<QByteArray> paths() const;  // parents before what is below them

    // Lists it: listed() follows, or failed(). asked says the user did,
    // and comes back with a failure so that only those are told.
    void expand(const QByteArray& path, bool asked);
    // It and whatever is expanded below it.
    void collapse(const QByteArray& path);
    void relist(const QByteArray& path) { expand(path, false); }
    void relistAll();
    // Keeps to these: the rest (folders that are gone) is closed.
    void keepOnly(const QList<QByteArray>& paths);

Q_SIGNALS:
    void listed(const QByteArray& path, std::vector<core::Entry> entries);
    void failed(const QByteArray& path, const QString& error, bool asked);
    void changed(const QByteArray& path);  // something came or went in it

private:
    struct Open {
        core::Listing* listing = nullptr;
        core::Monitor* monitor = nullptr;
        std::vector<core::Entry> coming;
        quint64 generation = 0;
        bool asked = false;
    };
    void close(Open& open);

    core::Location root_;
    QHash<QByteArray, Open> open_;
    quint64 generation_ = 0;
};
