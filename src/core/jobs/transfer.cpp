#include "core/jobs/transfer.h"

#include "core/jobs/engine.h"

namespace core {

TransferJob::TransferJob(std::vector<Location> sources, Location destination, bool move, QObject* parent)
    : Job(move ? JobKind::Move : JobKind::Copy, parent)
    , sources_(std::move(sources))
    , dest_(std::move(destination))
    , move_(move)
{
}

void TransferJob::run()
{
    TransferEngine impl(*this, move_);
    JobProgress& p = impl.p;

    // Scan for totals, unless this is a move within one filesystem, where
    // a rename makes the walk pointless.
    const bool rename = move_ && !sources_.empty() && sameFilesystem(sources_.front().parent(), dest_);
    if (!rename) {
        for (const Location& src : sources_) {
            GPtr<GFileInfo> info(g_file_query_info(src.gfile(), kScanAttrs,
                                                   G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
            if (info)
                impl.scanEntry(src, isDirInfo(info.get()),
                               static_cast<quint64>(g_file_info_get_size(info.get())));
        }
    } else {
        p.itemsTotal = sources_.size();
    }
    p.phase = JobProgress::Phase::Running;
    report(p, true);

    for (const Location& src : sources_) {
        if (!waitIfPaused())
            break;
        GPtr<GFileInfo> info(g_file_query_info(src.gfile(), kScanAttrs,
                                               G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
        if (!info) {
            if (!impl.handleError(src, tr("not found")))
                break;
            continue;
        }
        const Location dst = dest_.child(src.basename());
        // Into itself (or below itself) would copy the copies forever;
        // onto itself would overwrite the file with its own truncation.
        if (!dest_.relativePathFrom(src).isNull()) {
            if (!impl.handleError(src, tr("cannot copy a folder into itself")))
                break;
            continue;
        }
        if (dst == src) {
            if (!impl.handleError(src, tr("source and target are the same")))
                break;
            continue;
        }
        const bool ok = isDirInfo(info.get())
            ? impl.transferDir(src, dst)
            : impl.transferFile(src, dst, static_cast<quint64>(g_file_info_get_size(info.get())));
        if (!ok)
            break;
    }
    p.phase = JobProgress::Phase::Done;
    if (!aborted()) {
        p.itemsDone = p.itemsTotal;
        p.bytesDone = p.bytesTotal;
    }
    p.currentName.clear();
    report(p, true);
}

} // namespace core
