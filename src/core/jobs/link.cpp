#include "core/jobs/link.h"

#include "core/fileops.h"
#include "core/gobject.h"

namespace core {

LinkJob::LinkJob(std::vector<Location> sources, Location destination, QObject* parent)
    : Job(JobKind::Link, parent)
    , sources_(std::move(sources))
    , dest_(std::move(destination))
{
}

void LinkJob::run()
{
    JobProgress p;
    p.itemsTotal = sources_.size();
    p.phase = JobProgress::Phase::Running;
    report(p, true);
    for (const Location& src : sources_) {
        if (!waitIfPaused())
            break;
        Location dst = dest_.child(src.basename());
        p.currentName = dst.displayName();
        p.from = src.displayPath();
        p.to = dst.displayPath();
        report(p, true);
        // A link holds a path: a remote item has none to point at.
        const QByteArray target = src.path();
        if (target.isEmpty()) {
            logFail(src.displayPath(), tr("only local items can be linked to"));
            ++p.itemsDone;
            continue;
        }
        bool skip = false;
        for (;;) {
            GCancellable* c = beginItem();
            GPtr<GFileInfo> there(g_file_query_info(dst.gfile(), "standard::type,standard::size,time::modified",
                                                    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, c, nullptr));
            if (there) {
                Conflict q;
                q.name = dst.displayName();
                q.sourcePath = src.displayPath();
                q.targetPath = dst.displayPath();
                q.targetIsDir = g_file_info_get_file_type(there.get()) == G_FILE_TYPE_DIRECTORY;
                q.targetSize = static_cast<quint64>(g_file_info_get_size(there.get()));
                q.targetModified = static_cast<qint64>(g_file_info_get_attribute_uint64(there.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED));
                q.cannotUndo = !canTrash(dst);
                const ConflictAction action = askConflict(q);
                if (action == ConflictAction::Rename) {
                    dst = uniqueSibling(dst);
                } else if (action == ConflictAction::Overwrite || action == ConflictAction::OverwriteIfNewer) {
                    // Out of the way, to the trash: a link replaces nothing in place.
                    if (!keepReplaced(dst, c, true)) {
                        logFail(dst.displayPath(), tr("in the way, and there is no trash to move it to"));
                        skip = true;
                    }
                } else {
                    logSkip(dst.displayPath());
                    skip = true;
                }
            }
            if (skip || isAborted())
                break;
            GError* error = nullptr;
            if (g_file_make_symbolic_link(dst.gfile(), target.constData(), c, &error)) {
                record(UndoItem::created(dst));
                break;
            }
            GErrorPtr err(error);
            if (isCancelled(err.get())) {
                if (!isAborted())
                    logSkip(dst.displayPath());
                break;
            }
            Failure f;
            f.name = dst.displayName();
            f.path = dst.displayPath();
            describe(f, err.get(), dst);
            const ErrorAction a = askError(f);
            if (a == ErrorAction::Retry)
                continue;
            if (a == ErrorAction::Abort)
                abort();
            else
                logFail(f.path, f.message);
            break;
        }
        if (isAborted())
            break;
        ++p.itemsDone;
        report(p);
    }
    p.phase = JobProgress::Phase::Done;
    p.currentName.clear();
    report(p, true);
}

} // namespace core
