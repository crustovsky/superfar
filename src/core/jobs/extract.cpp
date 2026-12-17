#include "core/jobs/extract.h"

#include "core/archive.h"
#include "core/child.h"
#include "core/jobs/engine.h"

#include <QDate>
#include <QList>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

namespace core {

namespace {

constexpr int kPollMs = 100;

// The staging folder and all in it, read-only folders included.
void removeTree(GFile* dir)
{
    g_file_set_attribute_uint32(dir, G_FILE_ATTRIBUTE_UNIX_MODE, 0700, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr,
                                nullptr);
    GPtr<GFileEnumerator> en(g_file_enumerate_children(dir, "standard::name,standard::type",
                                                       G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
    for (;;) {
        GFileInfo* info = nullptr;
        GFile* child = nullptr;
        if (!en || !g_file_enumerator_iterate(en.get(), &info, &child, nullptr, nullptr) || !info)
            break;
        if (isDirInfo(info))
            removeTree(child);
        else
            g_file_delete(child, nullptr, nullptr);
    }
    g_file_delete(dir, nullptr, nullptr);
}

struct Staging {
    Location at;
    ~Staging()
    {
        if (at.isValid())
            removeTree(at.gfile());
    }
};

// The size of a regular file that is there, else 0.
quint64 sizeOf(const QByteArray& path)
{
    struct stat st {};
    return ::lstat(path.constData(), &st) == 0 && S_ISREG(st.st_mode) ? static_cast<quint64>(st.st_size) : 0;
}

bool exists(const QByteArray& path)
{
    struct stat st {};
    return ::lstat(path.constData(), &st) == 0;
}

} // namespace

ExtractJob::ExtractJob(Location archive, std::vector<QByteArray> members, Location destination, int stripComponents,
                       QObject* parent)
    : Job(JobKind::Extract, parent)
    , archive_(std::move(archive))
    , members_(std::move(members))
    , dest_(std::move(destination))
    , strip_(stripComponents)
{
}

void ExtractJob::setTotals(quint64 items, quint64 bytes)
{
    items_ = items;
    bytes_ = bytes;
}

// A path in the staging folder as the user knows it: inside the archive.
QString ExtractJob::memberPath(const QByteArray& staged) const
{
    QByteArray prefix;
    if (strip_ > 0 && !members_.empty())
        prefix = members_.front().split('/').mid(0, strip_).join('/') + '/';
    return archive_.displayPath() + QLatin1Char('/') + QString::fromUtf8(prefix + staged);
}

// Whether a path bsdtar complains about is one that was asked for.
bool ExtractJob::isMember(const QByteArray& path) const
{
    if (path.isEmpty())
        return false;
    if (members_.empty())
        return listed_.contains(path);
    return std::any_of(members_.begin(), members_.end(),
                       [&](const QByteArray& m) { return path == m || path.startsWith(m + '/'); });
}

// The whole archive: what it holds, for the totals. Should it not list,
// the extraction says why.
void ExtractJob::scan(JobProgress& p)
{
    const QByteArray path = archive_.path();
    const char* argv[] = {"bsdtar", "-tvf", path.constData(), nullptr};
    const Child::Result r = Child::runBlocking(argv, beginItem());
    for (const ArchiveEntry& e : parseArchiveListing(r.out, QDate::currentDate().year())) {
        listed_.insert(e.path);
        ++p.itemsTotal;
        p.bytesTotal += e.size;
    }
}

bool ExtractJob::makeDestination()
{
    for (Location at = dest_; at.isValid() && !exists(at.path()); at = at.parent())
        made_ = at;
    if (!made_.isValid())
        return true;
    GError* error = nullptr;
    if (g_file_make_directory_with_parents(dest_.gfile(), nullptr, &error))
        return true;
    GErrorPtr err(error);
    logFail(dest_.displayPath(), errorMessage(err.get()));
    settleDestination();
    return false;
}

// Folders made for the destination: gone again when nothing came to be
// in them, else the one thing undo has to take back.
void ExtractJob::settleDestination()
{
    if (!made_.isValid())
        return;
    if (!undoItems().empty()) {
        undoItems().clear();
        record(UndoItem::created(made_));
        return;
    }
    for (Location at = dest_; at.isValid(); at = at.parent()) {
        g_file_delete(at.gfile(), nullptr, nullptr);  // only an empty one goes
        if (at == made_)
            break;
    }
}

// bsdtar's run, read as it goes. With -v it names each member on stderr
// ("x path", the path as it lands, escaped), which is the progress; its
// other lines are errors.
struct ExtractJob::Unpack {
    ExtractJob& job;
    JobProgress& p;
    QByteArray root;  // the staging folder, with the slash
    QByteArray buffer;
    QByteArray current;  // the member being written, as staged
    quint64 base = 0;    // bytes of the members before it
    std::vector<QByteArray> skipped;
    QByteArray complaints;  // what was said about no member in particular
    bool failed = false;

    // The member before is whole once the next is named.
    void settle()
    {
        if (current.isEmpty())
            return;
        ++p.itemsDone;
        base += sizeOf(root + current);
        p.bytesDone = base;
        p.currentDone = 0;
        current.clear();
    }

    void named(QByteArray name)
    {
        while (name.endsWith('/'))
            name.chop(1);
        // A member that could not be written has the reason after its
        // name on the same line.
        if (const int colon = static_cast<int>(name.indexOf(": ")); colon > 0 && !exists(root + name)) {
            job.logFail(job.memberPath(name.left(colon)), QString::fromUtf8(name.mid(colon + 2)));
            failed = true;
            return;
        }
        settle();
        current = name;
        show(name);
    }

    void show(const QByteArray& name)
    {
        p.currentName = QString::fromUtf8(name.mid(name.lastIndexOf('/') + 1));
        p.from = job.memberPath(name);
        p.to = QString::fromUtf8(QByteArray(job.dest_.path() + '/' + name));
    }

    void complaint(const QByteArray& line)
    {
        // "bsdtar: member: reason" for a member that was asked for,
        // anything else is about the archive.
        const QByteArray text = line.mid(line.indexOf(": ") + 2);
        if (text.startsWith("Error exit delayed") || text.contains("Can't translate pathname"))
            return;  // the summary of the lines before; a name it extracted all the same
        const int colon = static_cast<int>(text.indexOf(": "));
        const QByteArray name = colon > 0 ? unescapeName(text.left(colon)) : QByteArray();
        if (job.isMember(name)) {
            job.logFail(job.archive_.displayPath() + QLatin1Char('/') + QString::fromUtf8(name),
                        QString::fromUtf8(text.mid(colon + 2)));
            failed = true;
        } else {
            complaints += text + '\n';
        }
    }

    void read(const char* data, qsizetype n)
    {
        buffer.append(data, n);
        qsizetype start = 0;
        for (qsizetype nl; (nl = buffer.indexOf('\n', start)) >= 0; start = nl + 1) {
            const QByteArray line = buffer.mid(start, nl - start);
            if (line.startsWith("x "))
                named(unescapeName(line.mid(2)));
            else if (!line.isEmpty())
                complaint(line);
        }
        buffer.remove(0, start);
        // bsdtar names a member when it starts on it and ends the line
        // when it is written: an open line is the member in flight.
        if (buffer.startsWith("x "))
            show(unescapeName(buffer.mid(2)));
    }

    // The member in flight: the name of a line still open, else the
    // last one named.
    QByteArray inFlight() const
    {
        return buffer.startsWith("x ") ? unescapeName(buffer.mid(2)) : current;
    }

    void tick()
    {
        const QByteArray name = inFlight();
        if (name.isEmpty())
            return;
        p.currentDone = sizeOf(root + name);
        p.bytesDone = base + (name == current ? p.currentDone : sizeOf(root + current) + p.currentDone);
        job.report(p);
    }

    void run(GSubprocess* proc, int fd)
    {
        GCancellable* item = job.beginItem();
        char chunk[16384];
        for (;;) {
            if (job.isAborted()) {
                g_subprocess_force_exit(proc);
                break;
            }
            if (job.paused()) {
                g_subprocess_send_signal(proc, SIGSTOP);
                job.waitIfPaused();
                g_subprocess_send_signal(proc, SIGCONT);
                continue;
            }
            if (g_cancellable_is_cancelled(item)) {
                // Skip: bsdtar cannot be told, so the member is written
                // to the end and then left out.
                if (const QByteArray name = inFlight(); !name.isEmpty()
                    && std::find(skipped.begin(), skipped.end(), name) == skipped.end())
                    skipped.push_back(name);
                item = job.beginItem();
                continue;
            }
            struct pollfd pfd {fd, POLLIN, 0};
            const int ready = ::poll(&pfd, 1, kPollMs);
            if (ready < 0 && errno != EINTR)
                break;
            if (ready <= 0) {
                tick();
                continue;
            }
            const ssize_t n = ::read(fd, chunk, sizeof chunk);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            read(chunk, n);
            job.report(p);
        }
        settle();
        g_subprocess_wait(proc, nullptr, nullptr);
    }
};

void ExtractJob::unpack(const Location& staging, JobProgress& p)
{
    std::vector<QByteArray> args = {"bsdtar", "-xvf", archive_.path(), "-C", staging.path()};
    if (strip_ > 0)
        args.push_back("--strip-components=" + QByteArray::number(strip_));
    args.push_back("--");
    for (const QByteArray& m : members_)
        args.push_back(m);
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    for (const QByteArray& a : args)
        argv.push_back(a.constData());
    argv.push_back(nullptr);

    int fds[2];
    if (::pipe2(fds, O_CLOEXEC) != 0) {
        logFail(archive_.displayPath(), QString::fromLocal8Bit(std::strerror(errno)));
        abort();
        return;
    }
    GPtr<GSubprocessLauncher> launcher(g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE));
    g_subprocess_launcher_setenv(launcher.get(), "LC_ALL", "C.UTF-8", TRUE);
    g_subprocess_launcher_take_stderr_fd(launcher.get(), fds[1]);
    GError* error = nullptr;
    GPtr<GSubprocess> proc(g_subprocess_launcher_spawnv(launcher.get(), argv.data(), &error));
    launcher.reset();  // and with it our end of the pipe: the child's exit is the end of the stream
    if (!proc) {
        GErrorPtr err(error);
        ::close(fds[0]);
        logFail(archive_.displayPath(), bsdtarError(err.get()));
        return;
    }
    Unpack u{*this, p, staging.path() + '/', {}, {}, 0, {}, {}, false};
    u.run(proc.get(), fds[0]);
    ::close(fds[0]);
    if (isAborted())
        return;
    for (const QByteArray& name : u.skipped) {
        const Location staged = staging.descendant(name);
        if (!exists(staged.path()))
            continue;
        if (g_file_query_file_type(staged.gfile(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr) == G_FILE_TYPE_DIRECTORY)
            removeTree(staged.gfile());
        else
            g_file_delete(staged.gfile(), nullptr, nullptr);
        logSkip(memberPath(name));
    }
    // A failure bsdtar put no member's name to is the archive's.
    if (!g_subprocess_get_successful(proc.get()) && !u.failed) {
        const QString said = QString::fromUtf8(u.complaints).trimmed();
        logFail(archive_.displayPath(), said.isEmpty() ? tr("bsdtar failed") : said);
    }
}

void ExtractJob::place(const Location& staging, JobProgress& p)
{
    std::vector<QByteArray> names;
    {
        GPtr<GFileEnumerator> en(g_file_enumerate_children(staging.gfile(), "standard::name",
                                                           G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr, nullptr));
        for (;;) {
            GFileInfo* info = nullptr;
            if (!en || !g_file_enumerator_iterate(en.get(), &info, nullptr, nullptr, nullptr) || !info)
                break;
            names.emplace_back(g_file_info_get_name(info));
        }
    }
    std::sort(names.begin(), names.end());

    TransferEngine engine(*this, true, true, [&](const Location& src) {
        return memberPath(src.relativePathFrom(staging));
    }, p);
    for (const QByteArray& name : names) {
        if (!waitIfPaused())
            break;
        const Location src = staging.child(name);
        GPtr<GFileInfo> info(g_file_query_info(src.gfile(), kScanAttrs, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr,
                                               nullptr));
        if (!info)
            continue;
        const bool ok = isDirInfo(info.get())
            ? engine.transferDir(src, dest_.child(name))
            : engine.transferFile(src, dest_.child(name), static_cast<quint64>(g_file_info_get_size(info.get())));
        if (!ok)
            break;
    }
    p = engine.p;
}

void ExtractJob::run()
{
    JobProgress p;
    p.phase = members_.empty() ? JobProgress::Phase::Scanning : JobProgress::Phase::Running;
    p.itemsTotal = std::max<quint64>(items_, members_.size());
    p.bytesTotal = bytes_;
    p.from = archive_.displayPath();
    p.to = dest_.displayPath();
    p.currentName = archive_.displayName();
    report(p, true);

    const auto finish = [&] {
        p.phase = JobProgress::Phase::Done;
        if (!aborted()) {
            // The listing counts folders a path only implies; bsdtar
            // names what the archive holds.
            p.itemsDone = p.itemsTotal = std::max(p.itemsDone, p.itemsTotal);
            p.bytesDone = p.bytesTotal = std::max(p.bytesDone, p.bytesTotal);
        }
        p.currentName.clear();
        report(p, true);
    };
    const QByteArray destPath = dest_.path();
    if (archive_.path().isEmpty() || destPath.isEmpty()) {
        logFail(archive_.displayPath(), QStringLiteral("archives extract between local folders only"));
        return finish();
    }
    if (members_.empty()) {
        scan(p);
        p.phase = JobProgress::Phase::Running;
    }
    if (isAborted() || !makeDestination())
        return finish();
    QByteArray staged = destPath + "/.superfar-extract-XXXXXX";
    if (g_mkdtemp(staged.data())) {
        const Staging staging{Location::fromPath(staged)};  // gone on every way out
        unpack(staging.at, p);
        if (!isAborted())
            place(staging.at, p);
    } else {
        logFail(dest_.displayPath(), QString::fromLocal8Bit(std::strerror(errno)));
    }
    settleDestination();
    finish();
}

} // namespace core
