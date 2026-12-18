// Folder item counts and recursive sizes (rule 9). One DirSizePool per
// window owns a few worker threads and a cache of finished results keyed
// by the folder's device, inode and mtime. A DirSizer is one client of
// the pool, typically one per list model: it asks like MetadataQuery does
// and gets results back on the main thread with the generation it passed,
// so a reply for a folder that is no longer shown is dropped.
//
// A walk never follows symlinks, never crosses onto another device and
// counts a hard-linked file once. Partial totals arrive every 100 ms
// while the walk runs, then one complete result. A folder asked for
// through a link is never walked: it gets the count of what its target
// holds, under the target's key.
//
// A count is exact by its key: a folder's mtime moves when its children
// come or go. A total is not, a change two levels down leaves the root's
// mtime alone, so a cached total is only as new as its walk. Whoever asks
// because the user did (F3, a reload, entering the folder) asks for a
// fresh one; a listing that came again by itself may take the cached.
#pragma once

#include "core/location.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace core {

struct DirSize {
    quint64 bytes = 0;       // sum of file sizes below the folder (walk only)
    quint64 files = 0;       // non-directory entries seen
    quint64 dirs = 0;        // directories seen, the folder itself excluded
    quint64 direct = 0;      // entries directly inside the folder
    quint64 unreadable = 0;  // folders that could not be listed
    bool recursive = false;  // a walk down the tree, or a direct count only
    bool link = false;       // asked for through a link: a count, whatever was asked
    bool complete = false;   // false for a partial total while the walk runs
    bool ok = false;         // the folder itself could be read

    quint64 total() const { return files + dirs; }
};

class DirSizer;

class DirSizePool : public QObject {
    Q_OBJECT
public:
    explicit DirSizePool(QObject* parent = nullptr);
    ~DirSizePool() override;

private:
    friend class DirSizer;
    struct Task;
    struct Cache;
    struct Delivery;
    struct Shared;

    void submit(std::shared_ptr<Task> task);
    void purgeCancelled();
    void startWorkers();
    void deliver(const std::shared_ptr<Task>& task, const DirSize& size);  // main thread

    // The queue, the cache and the lock: each worker holds them too. At
    // the end the workers are told to stop and let go, not waited for: a
    // walk stops at its next entry, but one in a read on a mount that no
    // longer answers never comes back, and quitting must.
    std::shared_ptr<Shared> shared_;
    std::vector<std::thread> workers_;
};

class DirSizer : public QObject {
    Q_OBJECT
public:
    explicit DirSizer(DirSizePool* pool, QObject* parent = nullptr);
    ~DirSizer() override;

    // Counts the children of dir/name, or walks the whole tree below it.
    // fresh: a total is walked anew, not taken from the cache.
    void request(const Location& dir, const QByteArray& name, quint64 generation, bool recursive, bool fresh = false);
    // Drops every request in flight; running walks stop at the next entry.
    void cancelAll();

Q_SIGNALS:
    void result(quint64 generation, const QByteArray& name, const core::DirSize& size);

private:
    friend class DirSizePool;
    void finished(DirSizePool::Task* task);

    QPointer<DirSizePool> pool_;  // the window owns both; at exit the pool may go first
    QHash<DirSizePool::Task*, std::shared_ptr<DirSizePool::Task>> tasks_;
};

} // namespace core

Q_DECLARE_METATYPE(core::DirSize)
