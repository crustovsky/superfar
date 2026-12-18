#include "core/jobs/job.h"

#include "core/admin.h"
#include "core/gobject.h"

#include <QElapsedTimer>
#include <utility>

namespace core {

namespace {
constexpr qint64 kReportIntervalMs = 50;
QElapsedTimer& clock()
{
    static QElapsedTimer t = [] {
        QElapsedTimer e;
        e.start();
        return e;
    }();
    return t;
}
} // namespace

Job::Job(JobKind kind, QObject* parent)
    : QObject(parent)
    , kind_(kind)
{
    qRegisterMetaType<JobProgress>();
    qRegisterMetaType<Conflict>();
    qRegisterMetaType<Failure>();
}

Job::~Job()
{
    stop();
    if (current_)
        g_object_unref(current_);
}

void Job::stop()
{
    abort();
    if (thread_.joinable())
        thread_.join();
}

QString Job::title() const
{
    switch (kind_) {
    case JobKind::Copy: return tr("Copy");
    case JobKind::Move: return tr("Move");
    case JobKind::Trash: return tr("Trash");
    case JobKind::Delete: return tr("Delete");
    case JobKind::Extract: return tr("Extract");
    case JobKind::Pack: return tr("Pack");
    case JobKind::Attributes: return tr("Set attributes");
    case JobKind::Undo: return tr("Undo");
    case JobKind::Redo: return tr("Redo");
    case JobKind::Restore: return tr("Restore");
    case JobKind::Link: return tr("Link");
    }
    return {};
}

void Job::start()
{
    if (started_ || done_)
        return;
    started_ = true;
    Q_EMIT started();
    thread_ = std::thread([this] {
        run();
        done_ = true;
        QMetaObject::invokeMethod(this, [this] {
            if (thread_.joinable())
                thread_.join();
            Q_EMIT finished();
        }, Qt::QueuedConnection);
    });
}

void Job::setPaused(bool paused)
{
    paused_ = paused;
    cv_.notify_all();
}

void Job::skip()
{
    cancelCurrent();
}

void Job::abort()
{
    aborted_ = true;
    paused_ = false;
    cancelCurrent();
    cv_.notify_all();
    if (!started_ && !done_) {
        // Aborted while it waited in the queue: it never ran, and this
        // is its end.
        done_ = true;
        QMetaObject::invokeMethod(this, &Job::finished, Qt::QueuedConnection);
    }
}

void Job::cancelCurrent()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (current_)
        g_cancellable_cancel(current_);
}

void Job::answerConflict(ConflictAction action, bool applyToAll)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (applyToAll)
            conflictPolicy_ = action;
        conflictAnswer_ = action;
        answered_ = true;
    }
    cv_.notify_all();
}

void Job::answerError(ErrorAction action, bool applyToAll)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (applyToAll && action != ErrorAction::Retry)
            errorPolicy_ = action;
        errorAnswer_ = action;
        answered_ = true;
    }
    cv_.notify_all();
}

void Job::answerPassword(const QByteArray& password)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        passwordAnswer_ = password;
        answered_ = true;
    }
    cv_.notify_all();
}

bool Job::waitIfPaused()
{
    if (paused_ && !aborted_) {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return !paused_ || aborted_; });
    }
    return !aborted_;
}

GCancellable* Job::beginItem()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (current_)
        g_object_unref(current_);
    current_ = g_cancellable_new();
    if (aborted_)
        g_cancellable_cancel(current_);
    return current_;
}

ConflictAction Job::askConflict(const Conflict& c, bool* asked)
{
    if (asked)
        *asked = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (conflictPolicy_ != ConflictAction::Ask)
            return conflictPolicy_;
        if (unattended_)
            return ConflictAction::Skip;  // the caller logs the skip
        answered_ = false;
    }
    if (asked)
        *asked = true;
    Q_EMIT conflict(c);
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return answered_ || aborted_; });
    return aborted_ ? ConflictAction::Skip : conflictAnswer_;
}

ErrorAction Job::askError(const Failure& f)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Unattended never escalates: a denied item is a failure in the
        // log. "As administrator, for all" speaks for denied items
        // only; any other failure is still asked about. So does "Delete
        // permanently, for all": it answers "there is no trash here" and
        // nothing else, least of all a delete that failed.
        const bool admin = errorPolicy_ == ErrorAction::AsAdmin;
        const bool forGood = errorPolicy_ == ErrorAction::DeletePermanently;
        if (admin && f.offerAdmin && !unattended_)
            return ErrorAction::AsAdmin;
        if (forGood && f.offerDelete)
            return ErrorAction::DeletePermanently;
        if (errorPolicy_ != ErrorAction::Ask && !admin && !forGood)
            return errorPolicy_;
        if (unattended_)
            return ErrorAction::Skip;  // the caller logs the failure
        answered_ = false;
    }
    Q_EMIT failure(f);
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return answered_ || aborted_; });
    return aborted_ ? ErrorAction::Abort : errorAnswer_;
}

std::optional<QByteArray> Job::askPassword(const QString& what, bool again)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (unattended_)
            return std::nullopt;  // the caller logs it
        answered_ = false;
    }
    Q_EMIT passwordNeeded(what, again);
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return answered_ || aborted_; });
    if (aborted_)
        return std::nullopt;
    return std::exchange(passwordAnswer_, {});
}

void Job::report(const JobProgress& p, bool force)
{
    const qint64 now = clock().elapsed();
    if (!force && now - lastReport_ < kReportIntervalMs)
        return;
    lastReport_ = now;
    Q_EMIT progress(p);
}

void Job::logSkip(const QString& path, const QString& message)
{
    std::lock_guard<std::mutex> lock(mutex_);
    log_.push_back({LogEntry::Kind::Skipped, path, message});
}

void Job::describe(Failure& f, const GError* error, const Location& a, const Location& b)
{
    f.message = errorMessage(error);
    if (!isDenied(error))
        return;
    if (admin::isAdmin(a) || admin::isAdmin(b))
        f.message = admin::refusal(f.message);
    else
        f.offerAdmin = (a.isNative() || b.isNative()) && admin::available();
}

void Job::record(UndoItem item)
{
    std::lock_guard<std::mutex> lock(mutex_);
    undo_.push_back(std::move(item));
}

bool Job::canTrash(const Location& target)
{
    GPtr<GFileInfo> info(g_file_query_info(target.gfile(), G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH,
                                           G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
    return info && g_file_info_get_attribute_boolean(info.get(), G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH);
}

bool Job::keepReplaced(const Location& target, GCancellable* cancellable, bool warned)
{
    if (g_file_trash(target.gfile(), cancellable, nullptr)) {
        record(UndoItem::trashed(target));
        return true;
    }
    if (!warned) {
        std::lock_guard<std::mutex> lock(mutex_);
        log_.push_back({LogEntry::Kind::Overwritten, target.displayPath(), tr("no trash there: this cannot be undone")});
    }
    return false;
}

void Job::logFail(const QString& path, const QString& message)
{
    std::lock_guard<std::mutex> lock(mutex_);
    log_.push_back({LogEntry::Kind::Failed, path, message});
}

} // namespace core
