#include "core/jobs/extract.h"

#include "core/archive.h"
#include "core/child.h"
#include "core/jobs/engine.h"
#include "core/jobs/unpack.h"
#include "core/sevenzip.h"

#include <QDate>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>

namespace core {

namespace {

struct Staging {
    Location at;
    ~Staging()
    {
        if (at.isValid())
            removeTree(at.gfile());
    }
};

} // namespace

// All that is in a staging folder, read-only folders included.
void emptyTree(GFile* dir)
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
}

void removeTree(GFile* dir)
{
    emptyTree(dir);
    g_file_delete(dir, nullptr, nullptr);
}

bool exists(const QByteArray& path)
{
    struct stat st {};
    return ::lstat(path.constData(), &st) == 0;
}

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
    return archive_.displayPath() + QLatin1Char('/') + QString::fromUtf8(prefix() + staged);
}

// The folder in the archive that the members are in, with the slash.
QByteArray ExtractJob::prefix() const
{
    if (strip_ <= 0 || members_.empty())
        return {};
    return members_.front().split('/').mid(0, strip_).join('/') + '/';
}

// Whether a path the tool complains about is one that was asked for.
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
bool ExtractJob::scan(JobProgress& p)
{
    const QByteArray path = archive_.path();
    const char* argv[] = {"bsdtar", "-tvf", path.constData(), nullptr};
    Child::Result r = Child::runBlocking(argv, beginItem());
    std::vector<ArchiveEntry> entries;
    if (r.spawned && !r.ok && sevenzip::listingEncrypted(r.err, path)) {
        // The names are encrypted too, so the password comes first.
        sevenZip_ = true;
        if (!sevenzip::installed()) {
            logFail(archive_.displayPath(), sevenzip::notInstalled());
            return false;
        }
        for (bool wrong = false;; wrong = true) {
            if ((wrong || password_.isEmpty()) && !wantPassword(wrong))
                return false;
            const QByteArray line = password_ + '\n';
            r = Child::runBlocking(sevenzip::listArgs(path).argv(), beginItem(), &line);
            if (r.ok || !sevenzip::wrongPassword(r.err, path))
                break;
        }
        entries = sevenzip::parseListing(r.out);
    } else {
        entries = parseArchiveListing(r.out, QDate::currentDate().year());
    }
    for (const ArchiveEntry& e : entries) {
        listed_.insert(e.path);
        ++p.itemsTotal;
        p.bytesTotal += e.size;
    }
    return true;
}

// Asks, and keeps the answer. False when there is none to be had.
bool ExtractJob::wantPassword(bool again)
{
    const std::optional<QByteArray> answer = askPassword(archive_.displayName(), again || asked_);
    asked_ = true;
    if (answer) {
        password_ = *answer;
        return true;
    }
    if (!isAborted())
        logFail(archive_.displayPath(), tr("needs a password"));
    return false;
}

QByteArray ExtractJob::workingPassword() const
{
    const bool failed = std::any_of(log().begin(), log().end(),
                                    [](const LogEntry& e) { return e.kind == LogEntry::Kind::Failed; });
    return aborted() || failed ? QByteArray() : password_;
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

// Runs 7z or bsdtar into the staging folder, asking for the password
// where one is needed. Returns the folder there whose contents belong
// in the destination; invalid when nothing is to be placed.
Location ExtractJob::unpack(const Location& staging, JobProgress& p)
{
    for (bool trusted = false; !sevenZip_;) {
        Unpack u(*this, p, staging, false);
        if (trusted)
            u.trustPassword();
        if (!u.run())
            return {};
        if (!u.encrypted() && !u.doubtful()) {
            u.close();
            return staging;
        }
        if (u.doubtful()) {
            // Asked once more; the same answer is the right one.
            const QByteArray before = password_;
            if (!wantPassword(true))
                return {};
            trusted = password_ == before;
        }
        // What bsdtar cannot decrypt 7z starts over.
        sevenZip_ = u.encrypted();
        emptyTree(staging.gfile());
    }
    if (!sevenzip::installed()) {
        logFail(archive_.displayPath(), sevenzip::notInstalled());
        return {};
    }
    for (bool wrong = false;; wrong = true) {
        if ((wrong || password_.isEmpty()) && !wantPassword(wrong))
            return {};
        Unpack u(*this, p, staging, true);
        if (!u.run())
            return {};
        if (!u.wrongPassword()) {
            u.close();
            return u.root();
        }
        emptyTree(staging.gfile());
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
        if (!scan(p))
            return finish();
        p.phase = JobProgress::Phase::Running;
    }
    if (isAborted() || !makeDestination())
        return finish();
    QByteArray staged = destPath + "/.superfar-extract-XXXXXX";
    if (g_mkdtemp(staged.data())) {
        const Staging staging{Location::fromPath(staged)};  // gone on every way out
        const Location unpacked = unpack(staging.at, p);
        if (!isAborted() && unpacked.isValid())
            place(unpacked, p);
    } else {
        logFail(dest_.displayPath(), QString::fromLocal8Bit(std::strerror(errno)));
    }
    settleDestination();
    finish();
}

} // namespace core
