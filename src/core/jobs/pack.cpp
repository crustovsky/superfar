#include "core/jobs/pack.h"

#include "core/archive.h"
#include "core/fileops.h"
#include "core/gobject.h"
#include "core/sevenzip.h"

#include <QHash>
#include <QStringList>
#include <QTemporaryFile>
#include <cerrno>
#include <csignal>
#include <gio/gunixinputstream.h>
#include <poll.h>
#include <unistd.h>

namespace core {

namespace {

const char* const kScanAttrs = "standard::name,standard::type,standard::size";
const char* const kConflictAttrs = "standard::type,standard::size,time::modified";
constexpr int kPollMs = 100;

} // namespace

// Items and bytes below loc, and the size of every file under the path
// bsdtar will print for it.
struct PackJob::Scan {
    PackJob& job;
    JobProgress& p;
    QHash<QByteArray, quint64> sizes;

    void entry(const Location& loc, const QByteArray& rel)
    {
        if (job.isAborted())
            return;
        GPtr<GFileInfo> info(g_file_query_info(loc.gfile(), kScanAttrs, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                               nullptr, nullptr));
        if (!info)
            return;
        ++p.itemsTotal;
        if (g_file_info_get_file_type(info.get()) == G_FILE_TYPE_DIRECTORY) {
            GPtr<GFileEnumerator> en(g_file_enumerate_children(loc.gfile(), kScanAttrs,
                                                               G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
            while (en && !job.aborted()) {
                GPtr<GFileInfo> child(g_file_enumerator_next_file(en.get(), nullptr, nullptr));
                if (!child)
                    break;
                const QByteArray name = g_file_info_get_name(child.get());
                entry(loc.child(name), rel + '/' + name);
            }
        } else {
            const auto size = static_cast<quint64>(g_file_info_get_size(info.get()));
            p.bytesTotal += size;
            sizes.insert(rel, size);
        }
        job.report(p);
    }
};

PackJob::PackJob(Location parent, std::vector<QByteArray> names, Location archive, QByteArray options,
                 QObject* parentObject)
    : Job(JobKind::Pack, parentObject)
    , parent_(std::move(parent))
    , names_(std::move(names))
    , archive_(std::move(archive))
    , options_(std::move(options))
{
}

bool PackJob::takesPassword(const QByteArray& archiveName)
{
    return sevenzip::packs(archiveName);
}

QString PackJob::passwordToolMissing()
{
    return sevenzip::installed() ? QString() : tr("7z is not installed (package 7zip); a password needs it");
}

void PackJob::run()
{
    JobProgress p;
    p.from = parent_.displayPath();
    p.to = archive_.displayPath();
    p.currentName = archive_.displayName();
    report(p, true);
    auto finish = [this, &p] {
        p.phase = JobProgress::Phase::Done;
        p.currentName.clear();
        report(p, true);
    };

    const QByteArray parentPath = parent_.path();
    if (parentPath.isEmpty() || archive_.path().isEmpty()) {
        logFail(archive_.displayPath(), tr("archives are made from local folders only"));
        finish();
        return;
    }

    const bool sevenZip = !password_.isEmpty();
    if (sevenZip) {
        // Said before anything is scanned or moved out of the way.
        qsizetype bytes = 0;
        for (const QByteArray& name : names_)
            bytes += name.size() + 1;
        const QString why = !sevenzip::packs(archive_.basename()) ? tr("only a zip or a 7z takes a password")
            : !sevenzip::installed()                              ? passwordToolMissing()
            // The names are 7z's arguments, and those have a limit.
            : bytes > 1024 * 1024 ? tr("too many names to pack with a password at once; pack their folder instead")
                                  : QString();
        if (!why.isEmpty()) {
            logFail(archive_.displayPath(), why);
            finish();
            return;
        }
    }

    Scan scan{*this, p, {}};
    for (const QByteArray& name : names_)
        scan.entry(parent_.descendant(name), name);
    if (isAborted()) {
        finish();
        return;
    }

    // bsdtar would silently replace an archive that is there.
    Location target = archive_;
    if (GPtr<GFileInfo> existing(g_file_query_info(target.gfile(), kConflictAttrs, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                   nullptr, nullptr));
        existing) {
        Conflict c;
        c.name = target.displayName();
        c.sourcePath = parent_.displayPath();
        c.targetPath = target.displayPath();
        c.sourceSize = p.bytesTotal;
        c.targetSize = static_cast<quint64>(g_file_info_get_size(existing.get()));
        c.targetModified = static_cast<qint64>(g_file_info_get_attribute_uint64(existing.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED));
        c.targetIsDir = g_file_info_get_file_type(existing.get()) == G_FILE_TYPE_DIRECTORY;
        c.cannotUndo = !canTrash(target);
        bool asked = false;
        switch (askConflict(c, &asked)) {
        case ConflictAction::Overwrite:
        case ConflictAction::OverwriteIfNewer:  // the archive is being made now
            keepReplaced(target, nullptr, asked && c.cannotUndo);  // else bsdtar replaces it for good
            break;
        case ConflictAction::Rename:
            target = uniqueSibling(target);
            break;
        case ConflictAction::Skip:
        case ConflictAction::Ask:
            logSkip(target.displayPath());
            finish();
            return;
        }
    }

    // The names go through a list file: a pipe would fill while bsdtar
    // waits for its stderr to be read.
    QTemporaryFile list;
    if (!sevenZip && !list.open()) {
        logFail(target.displayPath(), tr("cannot write the list of names: %1").arg(list.errorString()));
        finish();
        return;
    }
    for (const QByteArray& name : names_) {
        list.write(name);
        list.write("", 1);
    }
    list.flush();
    const QByteArray listPath = QFile::encodeName(list.fileName());

    p.phase = JobProgress::Phase::Running;
    p.to = target.displayPath();
    report(p, true);
    std::vector<QByteArray> args = {"bsdtar", "-a", "-cvf", target.path()};
    if (!options_.isEmpty()) {
        args.push_back("--options");
        args.push_back(options_);
    }
    for (const QByteArray& a : {QByteArray("-C"), parentPath, QByteArray("--null"), QByteArray("-T"), listPath})
        args.push_back(a);
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    for (const QByteArray& a : args)
        argv.push_back(a.constData());
    argv.push_back(nullptr);

    // 7z writes to stdout what bsdtar writes to stderr, and reads the
    // password where bsdtar reads nothing.
    GPtr<GSubprocessLauncher> launcher(g_subprocess_launcher_new(
        sevenZip ? static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE
                                                 | G_SUBPROCESS_FLAGS_STDERR_MERGE)
                 : G_SUBPROCESS_FLAGS_STDERR_PIPE));
    g_subprocess_launcher_setenv(launcher.get(), "LC_ALL", "C.UTF-8", TRUE);
    const sevenzip::Args packArgs = sevenzip::packArgs(sevenZip ? target.path() : QByteArray(),
                                                       sevenZip ? names_ : std::vector<QByteArray>(), !options_.isEmpty());
    if (sevenZip)
        g_subprocess_launcher_set_cwd(launcher.get(), parentPath.constData());
    GError* error = nullptr;
    GPtr<GSubprocess> proc(g_subprocess_launcher_spawnv(launcher.get(), sevenZip ? packArgs.argv() : argv.data(), &error));
    if (!proc) {
        GErrorPtr err(error);
        logFail(target.displayPath(), sevenZip ? QString::fromUtf8(err->message) : bsdtarError(err.get()));
        finish();
        return;
    }
    if (sevenZip) {
        // One line, then the end of its input: it asks once.
        GOutputStream* in = g_subprocess_get_stdin_pipe(proc.get());
        const QByteArray answer = password_ + '\n';
        g_output_stream_write_all(in, answer.constData(), static_cast<gsize>(answer.size()), nullptr, nullptr, nullptr);
        g_output_stream_close(in, nullptr, nullptr);
    }

    // One line per member on stderr ("a path"); anything else is a
    // warning or an error, kept for the log. The pipe is polled, never
    // waited on: Abort is seen at once, and Pause stops the tool itself
    // (not reading would stop it only when the pipe is full). Skip has
    // nothing to act on: there is one archive.
    const int fd = g_unix_input_stream_get_fd(G_UNIX_INPUT_STREAM(
        sevenZip ? g_subprocess_get_stdout_pipe(proc.get()) : g_subprocess_get_stderr_pipe(proc.get())));
    QStringList problems;
    bool trouble = false;  // 7z: from its first warning or error on
    const auto line = [&](const QByteArray& text) {
        if (sevenZip) {
            // "+ path" for a file that went in; the rest is its report,
            // of which only what follows a warning or an error is kept.
            if (text.startsWith("+ ")) {
                const QByteArray member = text.mid(2);
                ++p.itemsDone;
                p.bytesDone += scan.sizes.value(member);
                p.currentName = QString::fromUtf8(member);
                report(p);
                return;
            }
            trouble = trouble || text.contains("WARNING") || text.contains("ERROR");
            if (trouble && !text.trimmed().isEmpty() && !text.startsWith("---") && problems.size() < 12)
                problems << QString::fromUtf8(text).trimmed();
            return;
        }
        if (text.startsWith("a ")) {
            const QByteArray member = text.mid(2);
            ++p.itemsDone;
            p.bytesDone += scan.sizes.value(member);
            p.currentName = QString::fromUtf8(member);
            report(p);
        } else if (!text.trimmed().isEmpty()) {
            problems << QString::fromUtf8(text).trimmed();
        }
    };
    QByteArray buffer;
    char chunk[16384];
    bool ended = false;  // by itself: it closed its end
    while (!isAborted()) {
        if (paused()) {
            g_subprocess_send_signal(proc.get(), SIGSTOP);
            waitIfPaused();
            g_subprocess_send_signal(proc.get(), SIGCONT);
            continue;
        }
        struct pollfd pfd {fd, POLLIN, 0};
        const int ready = ::poll(&pfd, 1, kPollMs);
        if (ready < 0 && errno != EINTR)
            break;
        if (ready <= 0)
            continue;
        const ssize_t n = ::read(fd, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR)
            continue;
        ended = n == 0;
        if (n <= 0)
            break;
        buffer.append(chunk, n);
        qsizetype start = 0;
        for (qsizetype nl; (nl = buffer.indexOf('\n', start)) >= 0; start = nl + 1)
            line(buffer.mid(start, nl - start));
        buffer.remove(0, start);
    }
    line(buffer);
    // Never wait for a tool that may be waiting for its reader.
    if (!ended)
        g_subprocess_force_exit(proc.get());
    g_subprocess_wait(proc.get(), nullptr, nullptr);
    if (ended && !isAborted() && g_subprocess_get_successful(proc.get())) {
        p.itemsDone = p.itemsTotal;
        p.bytesDone = p.bytesTotal;
        record(UndoItem::created(target));
    } else {
        // Part of an archive, or one that lacks what could not be read,
        // looks like the whole one: it is worth nothing.
        g_file_delete(target.gfile(), nullptr, nullptr);
        if (isAborted())
            logSkip(target.displayPath());
        else
            logFail(target.displayPath(), problems.isEmpty() ? (sevenZip ? tr("7z failed") : tr("bsdtar failed")) : problems.join(QLatin1Char('\n')));
    }
    finish();
}

} // namespace core
