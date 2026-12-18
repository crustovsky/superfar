#include "core/listing.h"

#include "core/gobject.h"
#include "core/sort.h"

namespace core {

namespace {

const char* const kAttributes =
    "standard::name,standard::display-name,standard::type,"
    "standard::is-hidden,standard::is-symlink,standard::size,time::modified,"
    "unix::mode,unix::uid,unix::gid";

// The first batch is small so a screenful paints as soon as possible.
constexpr int kFirstBatch = 512;
constexpr int kBatch = 4096;

EntryType typeOf(GFileType t)
{
    switch (t) {
    case G_FILE_TYPE_REGULAR:
        return EntryType::File;
    case G_FILE_TYPE_DIRECTORY:
        return EntryType::Directory;
    case G_FILE_TYPE_SYMBOLIC_LINK:
        return EntryType::Symlink;
    case G_FILE_TYPE_SPECIAL:
    case G_FILE_TYPE_SHORTCUT:
    case G_FILE_TYPE_MOUNTABLE:
        return EntryType::Special;
    default:
        return EntryType::Unknown;
    }
}

Entry toEntry(GFileInfo* info)
{
    Entry e;
    e.name = QByteArray(g_file_info_get_name(info));
    const char* display = g_file_info_get_display_name(info);
    e.display = display ? QString::fromUtf8(display) : QString::fromUtf8(e.name);
    e.type = typeOf(g_file_info_get_file_type(info));
    e.hidden = infoIsHidden(info);
    e.symlink = infoIsSymlink(info);
    e.size = static_cast<quint64>(g_file_info_get_size(info));
    e.modified = static_cast<qint64>(g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED));
    if (g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_UNIX_MODE)) {
        e.mode = g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_MODE);
        e.uid = g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_UID);
        e.gid = g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_GID);
    }
    computeSortKey(e);
    return e;
}

struct EntryRequest {
    std::function<void(bool, const Entry&)> done;

    static void onInfo(GObject* source, GAsyncResult* result, gpointer data)
    {
        std::unique_ptr<EntryRequest> req(static_cast<EntryRequest*>(data));
        GPtr<GFileInfo> info(g_file_query_info_finish(G_FILE(source), result, nullptr));
        req->done(info != nullptr, info ? toEntry(info.get()) : Entry{});
    }
};

} // namespace

void queryEntry(const Location& file, std::function<void(bool ok, const Entry& entry)> done)
{
    if (!file.isValid()) {
        done(false, Entry{});
        return;
    }
    // The same attributes and the same flags as the listing, so the row
    // reads as a reload would have it (a link shows its target's size).
    g_file_query_info_async(file.gfile(), kAttributes, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT, nullptr,
                            &EntryRequest::onInfo, new EntryRequest{std::move(done)});
}

// One load. Owned by its own callback chain: it deletes itself when the
// chain ends, whether by completion, error or cancellation. owner is
// cleared when the Listing moves on, so a late reply goes nowhere.
struct Listing::Job {
    Listing* owner = nullptr;
    quint64 generation = 0;
    GPtr<GCancellable> cancellable;
    GPtr<GFileEnumerator> enumerator;
    bool first = true;
    quint64 stamp = 0;  // written by open() in its thread, before onOpened

    void detach()
    {
        if (owner && owner->job_ == this)
            owner->job_ = nullptr;
        owner = nullptr;
    }

    void fail(GErrorPtr error)
    {
        if (owner && !isCancelled(error.get())) {
            ListFailure why = ListFailure::Other;
            if (g_error_matches(error.get(), G_IO_ERROR, G_IO_ERROR_NOT_MOUNTED))
                why = ListFailure::NotMounted;
            else if (g_error_matches(error.get(), G_IO_ERROR, G_IO_ERROR_NOT_DIRECTORY))
                why = ListFailure::NotDirectory;
            else if (g_error_matches(error.get(), G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED))
                why = ListFailure::NotSupported;
            else if (isDenied(error.get()))
                why = ListFailure::Denied;
            Q_EMIT owner->failed(generation, errorMessage(error.get()), why);
        }
        detach();
        delete this;
    }

    void complete()
    {
        g_file_enumerator_close_async(enumerator.get(), G_PRIORITY_DEFAULT, nullptr, nullptr, nullptr);
        if (owner)
            Q_EMIT owner->finished(generation);
        detach();
        delete this;
    }

    void requestNext()
    {
        g_file_enumerator_next_files_async(enumerator.get(), first ? kFirstBatch : kBatch,
                                           G_PRIORITY_DEFAULT, cancellable.get(), &Job::onNext, this);
        first = false;
    }

    // What g_file_enumerate_children_async does for a local folder, with
    // its stamp taken first. One trip to a thread for both: a second one
    // would end behind the window's first paint and cost the first rows
    // some 35 ms.
    static void open(GTask* task, gpointer source, gpointer data, GCancellable* cancellable)
    {
        auto* job = static_cast<Job*>(data);
        GFile* dir = G_FILE(source);
        GPtr<GFileInfo> info(g_file_query_info(dir, kStampAttributes, G_FILE_QUERY_INFO_NONE, cancellable, nullptr));
        job->stamp = info ? stampOf(info.get()) : 0;
        GError* error = nullptr;
        if (GFileEnumerator* en = g_file_enumerate_children(dir, kAttributes, G_FILE_QUERY_INFO_NONE, cancellable, &error))
            g_task_return_pointer(task, en, g_object_unref);
        else
            g_task_return_error(task, error);
    }

    static void onOpened(GObject*, GAsyncResult* result, gpointer data)
    {
        GError* error = nullptr;
        auto* en = static_cast<GFileEnumerator*>(g_task_propagate_pointer(G_TASK(result), &error));
        static_cast<Job*>(data)->opened(en, error);
    }

    static void onEnumerated(GObject* source, GAsyncResult* result, gpointer data)
    {
        GError* error = nullptr;
        GFileEnumerator* en = g_file_enumerate_children_finish(G_FILE(source), result, &error);
        static_cast<Job*>(data)->opened(en, error);
    }

    void opened(GFileEnumerator* en, GError* error)
    {
        if (!en) {
            fail(GErrorPtr(error));
            return;
        }
        enumerator.reset(en);
        if (!owner) {
            delete this;
            return;
        }
        owner->stamp_ = stamp;
        requestNext();
    }

    static void onNext(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto* job = static_cast<Job*>(data);
        GError* error = nullptr;
        GList* infos = g_file_enumerator_next_files_finish(G_FILE_ENUMERATOR(source), result, &error);
        if (error) {
            job->fail(GErrorPtr(error));
            return;
        }
        if (!infos) {
            job->complete();
            return;
        }
        std::vector<Entry> entries;
        entries.reserve(g_list_length(infos));
        for (GList* l = infos; l; l = l->next)
            entries.push_back(toEntry(G_FILE_INFO(l->data)));
        g_list_free_full(infos, g_object_unref);

        if (job->owner)
            Q_EMIT job->owner->batch(job->generation, std::move(entries));
        // The receiver may have moved on during the emit.
        if (!job->owner) {
            delete job;
            return;
        }
        job->requestNext();
    }
};

Listing::Listing(QObject* parent)
    : QObject(parent)
{
}

Listing::~Listing()
{
    cancel();
}

void Listing::start(const Location& dir, quint64 generation)
{
    cancel();
    if (!dir.isValid()) {
        Q_EMIT failed(generation, QStringLiteral("invalid location"), ListFailure::Other);
        return;
    }
    auto* job = new Job;
    job->owner = this;
    job->generation = generation;
    job->cancellable.reset(g_cancellable_new());
    job_ = job;
    stamp_ = 0;
    if (dir.isNative()) {
        GPtr<GTask> task(g_task_new(dir.gfile(), job->cancellable.get(), &Job::onOpened, job));
        g_task_set_task_data(task.get(), job, nullptr);
        g_task_run_in_thread(task.get(), &Job::open);
        return;
    }
    g_file_enumerate_children_async(dir.gfile(), kAttributes, G_FILE_QUERY_INFO_NONE,
                                    G_PRIORITY_DEFAULT, job->cancellable.get(),
                                    &Job::onEnumerated, job);
}

void Listing::cancel()
{
    if (!job_)
        return;
    g_cancellable_cancel(job_->cancellable.get());
    job_->owner = nullptr;
    job_ = nullptr;
}

} // namespace core
