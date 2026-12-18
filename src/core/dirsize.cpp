#include "core/dirsize.h"

#include "core/gobject.h"

#include <QElapsedTimer>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace core {

namespace {

const char* const kRootAttributes =
    "standard::type,unix::device,unix::inode,time::modified,time::modified-usec";
// With the name: the local backend sends it unasked, a daemon backend
// (admin://, sftp) does not, and the enumerator cannot hand out
// children without it.
const char* const kWalkAttributes =
    "standard::name,standard::type,standard::size,unix::device,unix::inode,unix::nlink";
const char* const kCountAttributes = "standard::name,standard::type";

constexpr qint64 kPartialIntervalMs = 100;
constexpr size_t kCacheLimit = 8192;
constexpr int kQuitWaitMs = 250;

struct CacheKey {
    quint64 device = 0;
    quint64 inode = 0;
    quint64 modified = 0;  // seconds and microseconds folded together
    bool recursive = false;

    bool operator==(const CacheKey&) const = default;
};

struct CacheHash {
    size_t operator()(const CacheKey& k) const noexcept
    {
        size_t h = std::hash<quint64>{}(k.device);
        h ^= std::hash<quint64>{}(k.inode) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<quint64>{}(k.modified) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h ^ (k.recursive ? 1 : 0);
    }
};

} // namespace

struct DirSizePool::Cache : std::unordered_map<CacheKey, DirSize, CacheHash> {};

struct DirSizePool::Task {
    DirSizer* client = nullptr;  // touched on the main thread only
    quint64 generation = 0;
    QByteArray name;
    Location dir;
    bool recursive = false;
    bool fresh = false;
    GPtr<GCancellable> cancellable;

    bool cancelled() const { return g_cancellable_is_cancelled(cancellable.get()); }
};

struct DirSizePool::Shared {
    DirSizePool* pool = nullptr;  // for deliveries: main thread only, while *alive
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);  // main thread only
    std::mutex mutex;
    std::condition_variable cv;  // work has come, or a worker has left
    std::deque<std::shared_ptr<Task>> queue;
    std::vector<std::shared_ptr<Task>> running;
    Cache cache;
    bool quit = false;
    int workers = 0;

    void loop();
    DirSize compute(const std::shared_ptr<Task>& task);
    void post(const std::shared_ptr<Task>& task, const DirSize& size);
};

DirSizePool::DirSizePool(QObject* parent)
    : QObject(parent)
    , shared_(std::make_shared<Shared>())
{
    shared_->pool = this;
    qRegisterMetaType<DirSize>();
}

DirSizePool::~DirSizePool()
{
    Shared& s = *shared_;
    *s.alive = false;  // deliveries still queued on the main loop do nothing
    std::unique_lock<std::mutex> lock(s.mutex);
    s.quit = true;
    for (const auto& t : s.queue)
        g_cancellable_cancel(t->cancellable.get());
    s.queue.clear();
    for (const auto& t : s.running)
        g_cancellable_cancel(t->cancellable.get());  // a walk under way stops at its next entry
    s.cv.notify_all();
    // A moment for them to leave by themselves, which they do unless one
    // is stuck in the kernel; then they are let go with what they hold.
    s.cv.wait_for(lock, std::chrono::milliseconds(kQuitWaitMs), [&s] { return s.workers == 0; });
    lock.unlock();
    for (auto& w : workers_)
        w.detach();
}

void DirSizePool::startWorkers()
{
    if (!workers_.empty())
        return;
    const unsigned n = std::clamp(std::thread::hardware_concurrency(), 1u, 4u);
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->workers = static_cast<int>(n);
    }
    for (unsigned i = 0; i < n; ++i)
        workers_.emplace_back([shared = shared_] { shared->loop(); });
}

void DirSizePool::submit(std::shared_ptr<Task> task)
{
    startWorkers();
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->queue.push_back(std::move(task));
    }
    shared_->cv.notify_all();
}

void DirSizePool::purgeCancelled()
{
    std::lock_guard<std::mutex> lock(shared_->mutex);
    std::erase_if(shared_->queue, [](const std::shared_ptr<Task>& t) { return t->cancelled(); });
}

void DirSizePool::Shared::loop()
{
    for (;;) {
        std::shared_ptr<Task> task;
        {
            std::unique_lock<std::mutex> lock(mutex);
            cv.wait(lock, [this] { return quit || !queue.empty(); });
            if (quit)
                break;
            task = std::move(queue.front());
            queue.pop_front();
            running.push_back(task);
        }
        if (!task->cancelled()) {
            const DirSize size = compute(task);
            if (!task->cancelled())
                post(task, size);
        }
        std::lock_guard<std::mutex> lock(mutex);
        std::erase(running, task);
    }
    std::lock_guard<std::mutex> lock(mutex);
    --workers;
    cv.notify_all();
}

DirSize DirSizePool::Shared::compute(const std::shared_ptr<Task>& taskPtr)
{
    Task& task = *taskPtr;
    DirSize r;
    r.recursive = task.recursive;
    r.complete = true;  // cleared below while a walk is still running
    const Location root = task.dir.child(task.name);
    GCancellable* cancel = task.cancellable.get();
    if (!root.isValid())
        return r;

    GError* error = nullptr;
    GPtr<GFileInfo> rootInfo(g_file_query_info(root.gfile(), kRootAttributes,
                                               G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, &error));
    GErrorPtr err(error);
    if (!rootInfo)
        return r;
    // Through a link the walk would follow it (rule 9), and the link's own
    // inode and time say nothing of what the target holds: the target is
    // counted, not walked, and it is the target that keys the cache.
    if (g_file_info_get_file_type(rootInfo.get()) == G_FILE_TYPE_SYMBOLIC_LINK) {
        r.link = true;
        rootInfo.reset(g_file_query_info(root.gfile(), kRootAttributes, G_FILE_QUERY_INFO_NONE, cancel, nullptr));
        if (!rootInfo)
            return r;
    }
    const bool walk = task.recursive && !r.link;
    r.recursive = walk;

    // Local folders have a device and inode: the key for the cache. A
    // folder's mtime changes when its direct children change, which is
    // exact for a count and a good enough signal for a walk.
    const bool haveKey = g_file_info_has_attribute(rootInfo.get(), G_FILE_ATTRIBUTE_UNIX_DEVICE)
        && g_file_info_has_attribute(rootInfo.get(), G_FILE_ATTRIBUTE_UNIX_INODE)
        && g_file_info_has_attribute(rootInfo.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED);
    CacheKey key;
    if (haveKey) {
        key.device = g_file_info_get_attribute_uint32(rootInfo.get(), G_FILE_ATTRIBUTE_UNIX_DEVICE);
        key.inode = g_file_info_get_attribute_uint64(rootInfo.get(), G_FILE_ATTRIBUTE_UNIX_INODE);
        key.modified = g_file_info_get_attribute_uint64(rootInfo.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED) * 1000000
            + g_file_info_get_attribute_uint32(rootInfo.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);
        key.recursive = walk;
        std::lock_guard<std::mutex> lock(mutex);
        if (const auto it = cache.find(key); it != cache.end() && !(walk && task.fresh)) {
            DirSize hit = it->second;
            hit.link = r.link;
            return hit;
        }
    }

    const char* attributes = walk ? kWalkAttributes : kCountAttributes;
    std::vector<GPtr<GFile>> pending;
    pending.emplace_back(G_FILE(g_object_ref(root.gfile())));
    std::unordered_set<quint64> linkedSeen;  // (device, inode) of files with nlink > 1
    QElapsedTimer sincePartial;
    sincePartial.start();
    bool atRoot = true;

    while (!pending.empty() && !task.cancelled()) {
        GPtr<GFile> dir = std::move(pending.back());
        pending.pop_back();
        GPtr<GFileEnumerator> en(g_file_enumerate_children(
            dir.get(), attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, &error));
        err.reset(error);
        error = nullptr;
        if (!en) {
            if (atRoot)
                return r;  // ok stays false
            ++r.unreadable;
            continue;
        }
        r.ok = true;
        for (;;) {
            GFileInfo* info = nullptr;
            GFile* child = nullptr;
            if (!g_file_enumerator_iterate(en.get(), &info, &child, cancel, &error)) {
                err.reset(error);
                error = nullptr;
                ++r.unreadable;
                break;
            }
            if (!info)
                break;
            if (atRoot)
                ++r.direct;
            if (g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY) {
                ++r.dirs;
                const bool sameDevice = !haveKey
                    || !g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_UNIX_DEVICE)
                    || g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_DEVICE) == key.device;
                if (walk && sameDevice)
                    pending.emplace_back(G_FILE(g_object_ref(child)));
            } else {
                ++r.files;
                if (walk) {
                    bool counted = false;
                    if (g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_NLINK) > 1) {
                        const quint64 id = (quint64(g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_DEVICE)) << 48)
                            ^ g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_UNIX_INODE);
                        counted = !linkedSeen.insert(id).second;
                    }
                    if (!counted)
                        r.bytes += static_cast<quint64>(g_file_info_get_size(info));
                }
            }
            if (walk && sincePartial.elapsed() >= kPartialIntervalMs) {
                sincePartial.restart();
                if (task.cancelled())
                    break;
                r.complete = false;
                post(taskPtr, r);
                r.complete = true;
            }
        }
        atRoot = false;
    }
    if (task.cancelled())
        return r;
    if (haveKey && r.ok) {
        std::lock_guard<std::mutex> lock(mutex);
        if (cache.size() >= kCacheLimit)
            cache.clear();
        cache[key] = r;
        cache[key].link = false;  // the folder's, however it was reached
    }
    return r;
}

// A result crossing to the main thread. It travels as a GLib idle source
// on the default main context, the road every GIO async completion takes
// into this app, rather than as a Qt posted event: the main loop is
// GLib's, and a source attached from a worker always wakes it.
struct DirSizePool::Delivery {
    DirSizePool* pool;
    std::shared_ptr<bool> alive;
    std::shared_ptr<Task> task;
    DirSize size;

    static gboolean dispatch(gpointer data)
    {
        auto* d = static_cast<Delivery*>(data);
        if (*d->alive)
            d->pool->deliver(d->task, d->size);
        return G_SOURCE_REMOVE;
    }
    static void destroy(gpointer data) { delete static_cast<Delivery*>(data); }
};

void DirSizePool::Shared::post(const std::shared_ptr<Task>& task, const DirSize& size)
{
    GSource* source = g_idle_source_new();
    g_source_set_priority(source, G_PRIORITY_DEFAULT);
    g_source_set_callback(source, &Delivery::dispatch, new Delivery{pool, alive, task, size},
                          &Delivery::destroy);
    g_source_attach(source, nullptr);
    g_source_unref(source);
}

void DirSizePool::deliver(const std::shared_ptr<Task>& task, const DirSize& size)
{
    if (task->cancelled() || !task->client)
        return;
    DirSizer* client = task->client;
    if (size.complete)
        client->finished(task.get());
    Q_EMIT client->result(task->generation, task->name, size);
}

DirSizer::DirSizer(DirSizePool* pool, QObject* parent)
    : QObject(parent)
    , pool_(pool)
{
}

DirSizer::~DirSizer()
{
    cancelAll();
}

void DirSizer::request(const Location& dir, const QByteArray& name, quint64 generation, bool recursive, bool fresh)
{
    if (!dir.isValid())
        return;
    auto task = std::make_shared<DirSizePool::Task>();
    task->client = this;
    task->generation = generation;
    task->name = name;
    task->dir = dir;
    task->recursive = recursive;
    task->fresh = fresh;
    task->cancellable.reset(g_cancellable_new());
    if (!pool_)
        return;
    tasks_.insert(task.get(), task);
    pool_->submit(std::move(task));
}

void DirSizer::cancelAll()
{
    if (tasks_.isEmpty())
        return;
    for (const auto& task : tasks_) {
        g_cancellable_cancel(task->cancellable.get());
        task->client = nullptr;
    }
    tasks_.clear();
    if (pool_)
        pool_->purgeCancelled();
}

void DirSizer::finished(DirSizePool::Task* task)
{
    tasks_.remove(task);
}

} // namespace core
