#include "core/jobs/transfer.h"

#include "core/jobs/engine.h"

#include <cstdlib>
#include <optional>
#include <utility>

namespace core {

namespace {

// Two paths can be one place: through a symlinked folder, or as hard
// links. The text of a path (and g_file_equal, which reads no more than
// that) cannot tell; device and inode can. Of the entry itself, never of
// what a link points to. Local places only: a remote one may have no
// such numbers, or numbers that mean nothing next to another share's.
std::optional<std::pair<quint32, quint64>> identity(const Location& loc)
{
    if (loc.path().isEmpty())
        return std::nullopt;
    GPtr<GFileInfo> info(g_file_query_info(loc.gfile(), "unix::device,unix::inode", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                           nullptr, nullptr));
    if (!info || !g_file_info_has_attribute(info.get(), G_FILE_ATTRIBUTE_UNIX_INODE))
        return std::nullopt;
    return std::pair(g_file_info_get_attribute_uint32(info.get(), G_FILE_ATTRIBUTE_UNIX_DEVICE),
                     g_file_info_get_attribute_uint64(info.get(), G_FILE_ATTRIBUTE_UNIX_INODE));
}

// A local folder's path with every link on the way followed; empty for
// a remote one, where the text is all there is.
QByteArray resolved(const Location& loc)
{
    const QByteArray path = loc.path();
    if (path.isEmpty())
        return {};
    char* real = ::realpath(path.constData(), nullptr);
    const QByteArray out(real ? real : "");
    ::free(real);
    return out;
}

} // namespace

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

    const QByteArray realDest = resolved(dest_);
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
        bool inside = !dest_.relativePathFrom(src).isNull();
        if (!inside && isDirInfo(info.get()) && !realDest.isEmpty()) {
            // The destination may be in the folder by another road.
            const QByteArray realSrc = resolved(src);
            inside = !realSrc.isEmpty() && (realDest == realSrc || realDest.startsWith(realSrc + '/'));
        }
        if (inside) {
            if (!impl.handleError(src, tr("cannot copy a folder into itself")))
                break;
            continue;
        }
        // Not by the text alone: "replace" would put the target in the
        // trash first, and the target is the source.
        const auto srcId = identity(src);
        if (dst == src || (srcId && srcId == identity(dst))) {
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
