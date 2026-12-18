// The item loop of a copy or a move, apart from the job that runs it:
// conflicts, merging into folders that exist, errors, the log and the
// undo record. TransferJob drives it over its sources; ExtractJob over
// what bsdtar left in its staging folder, so an extraction answers a
// conflict exactly as a copy does. Internal to core/jobs.
#pragma once

#include "core/admin.h"
#include "core/fileops.h"
#include "core/gobject.h"
#include "core/jobs/job.h"

#include <functional>

namespace core {

inline const char* const kScanAttrs = "standard::name,standard::type,standard::size";
inline const char* const kConflictAttrs = "standard::type,standard::size,time::modified";

inline bool isDirInfo(GFileInfo* info)
{
    return g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY;
}

inline bool sameFilesystem(const Location& a, const Location& b)
{
    GPtr<GFileInfo> ia(g_file_query_info(a.gfile(), G_FILE_ATTRIBUTE_ID_FILESYSTEM,
                                         G_FILE_QUERY_INFO_NONE, nullptr, nullptr));
    GPtr<GFileInfo> ib(g_file_query_info(b.gfile(), G_FILE_ATTRIBUTE_ID_FILESYSTEM,
                                         G_FILE_QUERY_INFO_NONE, nullptr, nullptr));
    if (!ia || !ib)
        return false;
    const char* fa = g_file_info_get_attribute_string(ia.get(), G_FILE_ATTRIBUTE_ID_FILESYSTEM);
    const char* fb = g_file_info_get_attribute_string(ib.get(), G_FILE_ATTRIBUTE_ID_FILESYSTEM);
    return fa && fb && g_strcmp0(fa, fb) == 0;
}


struct TransferEngine {
    Job& job;
    bool move = false;
    // A staged run moves what an extraction left in its staging folder
    // into place. To the user that is a copy out of the archive: items
    // are recorded as created, sources are named by label, the counts
    // are the extraction's own, and a folder the archive made read-only
    // is still moved.
    bool staged = false;
    std::function<QString(const Location&)> label;
    JobProgress p;
    quint64 currentBase = 0;
    // Inside a folder this copy made nothing is recorded: taking the
    // folder back takes its contents with it.
    int insideCreated = 0;

    TransferEngine(Job& j, bool moves, bool isStaged = false, std::function<QString(const Location&)> names = {},
                   const JobProgress& from = {})
        : job(j)
        , move(moves)
        , staged(isStaged)
        , label(std::move(names))
        , p(from)
    {
    }

    QString shown(const Location& src) const { return label ? label(src) : src.displayPath(); }
    // What undo is told: a move is taken back by moving, a copy (and a
    // staged run) by trashing what it made.
    bool recordsMoves() const { return move && !staged; }

    void scanEntry(const Location& loc, bool isDir, quint64 size)
    {
        if (job.isAborted())
            return;
        ++p.itemsTotal;
        if (isDir)
            scanDir(loc);
        else
            p.bytesTotal += size;
        job.report(p);
    }

    void scanDir(const Location& dir)
    {
        GPtr<GFileEnumerator> en(g_file_enumerate_children(dir.gfile(), kScanAttrs,
                                                           G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                           nullptr, nullptr));
        if (!en)
            return;
        while (!job.isAborted()) {
            GPtr<GFileInfo> info(g_file_enumerator_next_file(en.get(), nullptr, nullptr));
            if (!info)
                break;
            scanEntry(dir.child(g_file_info_get_name(info.get())), isDirInfo(info.get()),
                      static_cast<quint64>(g_file_info_get_size(info.get())));
        }
    }

    static void onProgress(goffset current, goffset total, gpointer data)
    {
        auto* self = static_cast<TransferEngine*>(data);
        self->p.currentDone = static_cast<quint64>(current);
        self->p.currentTotal = static_cast<quint64>(total);
        if (!self->staged)
            self->p.bytesDone = self->currentBase + static_cast<quint64>(current);
        self->job.report(self->p);
        self->job.waitIfPaused();
    }


    // Decides what to do about an existing target. Returns false to skip.
    bool resolveConflict(const Location& src, bool srcIsDir, Location& dst, GFileInfo* dstInfo,
                         bool& overwrite, bool& warned)
    {
        Conflict c;
        c.name = dst.displayName();
        c.sourcePath = shown(src);
        c.targetPath = dst.displayPath();
        c.sourceIsDir = srcIsDir;
        c.targetIsDir = isDirInfo(dstInfo);
        c.targetSize = static_cast<quint64>(g_file_info_get_size(dstInfo));
        c.targetModified = static_cast<qint64>(
            g_file_info_get_attribute_uint64(dstInfo, G_FILE_ATTRIBUTE_TIME_MODIFIED));
        GPtr<GFileInfo> si(g_file_query_info(src.gfile(), kConflictAttrs,
                                             G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
        if (si) {
            c.sourceSize = static_cast<quint64>(g_file_info_get_size(si.get()));
            c.sourceModified = static_cast<qint64>(
                g_file_info_get_attribute_uint64(si.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED));
        }
        c.cannotUndo = !Job::canTrash(dst);
        bool asked = false;
        const ConflictAction action = job.askConflict(c, &asked);
        warned = asked && c.cannotUndo;
        switch (action) {
        case ConflictAction::Overwrite:
            overwrite = true;
            return true;
        case ConflictAction::OverwriteIfNewer:
            if (c.sourceModified > c.targetModified) {
                overwrite = true;
                return true;
            }
            job.logSkip(c.targetPath);
            return false;
        case ConflictAction::Rename:
            dst = uniqueSibling(dst);
            return true;
        case ConflictAction::Skip:
        case ConflictAction::Ask:
            job.logSkip(c.targetPath);
            return false;
        }
        return false;
    }

    bool transferFile(Location src, Location dst, quint64 size)
    {
        bool forGood = false;
        for (;;) {
            GCancellable* c = job.beginItem();
            auto flags = static_cast<GFileCopyFlags>(G_FILE_COPY_NOFOLLOW_SYMLINKS);
            GPtr<GFileInfo> existing(g_file_query_info(dst.gfile(), kConflictAttrs,
                                                       G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, c, nullptr));
            if (existing) {
                bool overwrite = false, warned = false;
                if (!resolveConflict(src, false, dst, existing.get(), overwrite, warned))
                    return finishItem(size, true);
                // What is replaced goes to the trash, so undo can bring
                // it back; without a trash it is overwritten in place.
                if (overwrite && !job.keepReplaced(dst, c, warned)) {
                    flags = static_cast<GFileCopyFlags>(flags | G_FILE_COPY_OVERWRITE);
                    forGood = true;  // nothing undo could give back
                }
            }
            p.currentName = dst.displayName();
            p.from = shown(src);
            p.to = dst.displayPath();
            p.currentDone = 0;
            p.currentTotal = size;
            currentBase = p.bytesDone;
            job.report(p, true);

            GError* error = nullptr;
            const gboolean ok = move
                ? g_file_move(src.gfile(), dst.gfile(), flags, c, &onProgress, this, &error)
                : g_file_copy(src.gfile(), dst.gfile(), flags, c, &onProgress, this, &error);
            GErrorPtr err(error);
            if (ok) {
                if (forGood)
                    ;
                else if (recordsMoves())
                    job.record(UndoItem::moved(src, dst));
                else if (insideCreated == 0)
                    job.record(UndoItem::created(dst));
                return finishItem(size, true);
            }
            // What GIO wrote before it stopped stays under the final name,
            // looking like the file. Without the overwrite flag nothing
            // was there when the copy began (or it went to the trash), so
            // what is there now is this attempt's, unless the copy failed
            // exactly because something was.
            if (!(flags & G_FILE_COPY_OVERWRITE) && !g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_EXISTS))
                g_file_delete(dst.gfile(), nullptr, nullptr);
            if (isCancelled(err.get())) {
                if (job.isAborted())
                    return false;
                job.logSkip(shown(src));
                return finishItem(size, true);
            }
            Failure f;
            f.name = src.displayName();
            f.path = shown(src);
            job.describe(f, err.get(), src, dst);
            switch (job.askError(f)) {
            case ErrorAction::Retry:
                continue;
            case ErrorAction::AsAdmin:
                src = admin::of(src);  // whichever side is local
                dst = admin::of(dst);
                continue;
            case ErrorAction::Abort:
                job.abort();
                return false;
            default:
                job.logFail(f.path, f.message);
                return finishItem(size, true);
            }
        }
    }

    // Gives the owner the folder; returns the mode it had when that
    // changed it, -1 otherwise.
    static int unlock(const Location& dir)
    {
        GPtr<GFileInfo> info(g_file_query_info(dir.gfile(), G_FILE_ATTRIBUTE_UNIX_MODE,
                                               G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
        if (!info)
            return -1;
        const guint32 mode = g_file_info_get_attribute_uint32(info.get(), G_FILE_ATTRIBUTE_UNIX_MODE) & 07777u;
        if ((mode & 0700u) == 0700u)
            return -1;
        setMode(dir, static_cast<int>(mode | 0700u));
        return static_cast<int>(mode);
    }

    static void setMode(const Location& dir, int mode)
    {
        if (mode >= 0)
            g_file_set_attribute_uint32(dir.gfile(), G_FILE_ATTRIBUTE_UNIX_MODE, static_cast<guint32>(mode),
                                        G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr);
    }

    bool finishItem(quint64 size, bool result)
    {
        if (staged) {
            p.currentDone = p.currentTotal = 0;
            return result;
        }
        ++p.itemsDone;
        p.bytesDone = currentBase + size;
        currentBase = p.bytesDone;
        p.currentDone = p.currentTotal = 0;
        job.report(p);
        return result;
    }

    bool transferDir(const Location& src, Location dst)
    {
        GCancellable* c = job.beginItem();
        GPtr<GFileInfo> existing(g_file_query_info(dst.gfile(), kConflictAttrs,
                                                   G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, c, nullptr));
        if (existing && !isDirInfo(existing.get())) {
            bool overwrite = false, warned = false;
            if (!resolveConflict(src, true, dst, existing.get(), overwrite, warned))
                return finishItem(0, true);
            if (overwrite && !job.keepReplaced(dst, c, warned))
                g_file_delete(dst.gfile(), c, nullptr);
            existing.reset();  // out of the way, or renamed: the new name does not exist
        }
        p.currentName = dst.displayName();
        p.from = shown(src);
        p.to = dst.displayPath();
        job.report(p, true);

        // A folder the archive made read-only can neither be renamed
        // into another folder nor emptied: it is opened for the move
        // and gets its mode back where it lands.
        const int locked = staged ? unlock(src) : -1;
        bool made = false;
        if (!existing) {
            GError* error = nullptr;
            if (move) {
                // A rename moves the whole tree at once when GIO can do it.
                if (g_file_move(src.gfile(), dst.gfile(), G_FILE_COPY_NOFOLLOW_SYMLINKS, c,
                                nullptr, nullptr, &error)) {
                    setMode(dst, locked);
                    if (recordsMoves())
                        job.record(UndoItem::moved(src, dst));
                    else if (insideCreated == 0)
                        job.record(UndoItem::created(dst));
                    return finishItem(0, true);
                }
                GErrorPtr err(error);
                error = nullptr;
                if (isCancelled(err.get()))
                    return !job.isAborted();
                if (!g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_WOULD_RECURSE)
                    && !g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_WOULD_MERGE)) {
                    switch (folderError(src, dst, err.get())) {
                    case Went::Abort: return false;
                    case Went::Admin: return transferDir(admin::of(src), admin::of(dst));
                    case Went::On: return finishItem(0, true);
                    }
                }
            }
            if (!g_file_make_directory(dst.gfile(), c, &error)) {
                GErrorPtr err(error);
                if (!g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_EXISTS)) {
                    if (isCancelled(err.get()))
                        return !job.isAborted();
                    switch (folderError(src, dst, err.get())) {
                    case Went::Abort: return false;
                    case Went::Admin: return transferDir(admin::of(src), admin::of(dst));
                    case Went::On: return finishItem(0, true);
                    }
                }
            } else {
                made = true;
            }
        }
        finishItem(0, true);

        // What this folder's part comes to, on every way out, an abort
        // included. A copy that made the folder records the folder and
        // nothing inside it. A move records each file where it went,
        // and here the folder it made and the one it emptied and
        // removed, so undo can put the tree back as it was.
        struct Note {
            TransferEngine& self;
            const Location& src;
            const Location& dst;
            bool made;
            bool removed = false;
            ~Note()
            {
                if (self.recordsMoves()) {
                    if (made || removed)
                        self.job.record(UndoItem::folder(made ? dst : Location(), removed ? src : Location()));
                } else if (made && --self.insideCreated == 0) {
                    self.job.record(UndoItem::created(dst));
                }
            }
        } note{*this, src, dst, made};
        if (made && !recordsMoves())
            ++insideCreated;

        GError* error = nullptr;
        GPtr<GFileEnumerator> en(g_file_enumerate_children(src.gfile(), kScanAttrs,
                                                           G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, c, &error));
        if (!en) {
            GErrorPtr err(error);
            if (isCancelled(err.get()))
                return !job.isAborted();
            switch (folderError(src, dst, err.get())) {
            case Went::Abort: return false;
            case Went::On: return true;
            case Went::Admin:
                if (!staged)
                    --p.itemsDone;  // the folder is done over, and counted then
                return transferDir(admin::of(src), admin::of(dst));
            }
        }
        for (;;) {
            if (!job.waitIfPaused())
                return false;
            GPtr<GFileInfo> info(g_file_enumerator_next_file(en.get(), nullptr, &error));
            if (!info) {
                if (error) {
                    GErrorPtr err(error);
                    return handleError(src, errorMessage(err.get()));
                }
                break;
            }
            const QByteArray name(g_file_info_get_name(info.get()));
            const bool ok = isDirInfo(info.get())
                ? transferDir(src.child(name), dst.child(name))
                : transferFile(src.child(name), dst.child(name),
                               static_cast<quint64>(g_file_info_get_size(info.get())));
            if (!ok)
                return false;
        }
        en.reset();
        g_file_copy_attributes(src.gfile(), dst.gfile(), G_FILE_COPY_NOFOLLOW_SYMLINKS, nullptr, nullptr);
        setMode(dst, locked);
        if (move)
            note.removed = g_file_delete(src.gfile(), nullptr, nullptr);  // fails when something was skipped
        return true;
    }

    // A folder could not be moved, made or read. Asks; the answer is
    // to abort, to go on without it, or to do it over as administrator.
    enum class Went { Abort, On, Admin };
    Went folderError(const Location& src, const Location& dst, const GError* error)
    {
        Failure f;
        f.name = src.displayName();
        f.path = shown(src);
        job.describe(f, error, src, dst);
        switch (job.askError(f)) {
        case ErrorAction::Abort:
            job.abort();
            return Went::Abort;
        case ErrorAction::AsAdmin:
            return Went::Admin;
        default:
            job.logFail(f.path, f.message);
            return Went::On;
        }
    }

    // Asks about an error that is not the filesystem's; false means abort.
    bool handleError(const Location& where, const QString& message)
    {
        Failure f;
        f.name = where.displayName();
        f.path = where.displayPath();
        f.message = message;
        switch (job.askError(f)) {
        case ErrorAction::Abort:
            job.abort();
            return false;
        default:
            job.logFail(f.path, f.message);
            return true;
        }
    }
};

} // namespace core
