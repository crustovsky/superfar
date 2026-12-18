#include "core/archive.h"

#include "core/sevenzip.h"

#include "core/gobject.h"

#include <QDate>
#include <QDateTime>
#include <QSet>
#include <algorithm>

namespace core {

bool isArchiveName(const QByteArray& name)
{
    const QByteArray lower = name.toLower();
    for (const char* ext : {".zip", ".tar", ".tgz", ".tbz2", ".txz", ".tzst", ".tar.gz", ".tar.bz2", ".tar.xz",
                            ".tar.zst", ".tar.lz4", ".7z", ".rar", ".iso", ".cpio", ".ar", ".deb", ".jar", ".war",
                            ".xpi", ".cbz", ".cbr", ".apk", ".whl", ".crate", ".pkg.tar.zst", ".rpm"})
        if (lower.endsWith(ext))
            return true;
    return false;
}

namespace {

// Skips n whitespace-separated fields; returns the offset of the next.
// The fields of a line, as (start, end) pairs: at most `limit` of them,
// which is all that can come before a name.
std::vector<std::pair<int, int>> fields(const QByteArray& line, int limit)
{
    std::vector<std::pair<int, int>> out;
    int i = 0;
    while (static_cast<int>(out.size()) < limit) {
        while (i < line.size() && line[i] == ' ')
            ++i;
        if (i >= line.size())
            break;
        const int start = i;
        while (i < line.size() && line[i] != ' ')
            ++i;
        out.emplace_back(start, i);
    }
    return out;
}

bool isNumber(const QByteArray& text)
{
    return !text.isEmpty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

int monthIndex(const QByteArray& m)
{
    static const char* const names[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    for (int i = 0; i < 12; ++i)
        if (m == names[i])
            return i + 1;
    return 0;
}

} // namespace

// bsdtar prints names through safe_fprintf: bytes that are not printable
// in its locale come out as \ooo, backslash and the C escapes as \\ \a
// \b \f \n \r \t \v. It runs under C.UTF-8 here (a plain C locale refuses
// UTF-8 member names outright), so UTF-8 passes through and only control
// characters and bytes from another encoding are escaped. This turns
// them back into bytes.
QByteArray unescapeName(const QByteArray& text)
{
    QByteArray out;
    out.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        if (text[i] != '\\' || i + 1 >= text.size()) {
            out += text[i];
            continue;
        }
        const char next = text[++i];
        if (next >= '0' && next <= '7') {
            int value = 0, digits = 0;
            while (digits < 3 && i < text.size() && text[i] >= '0' && text[i] <= '7') {
                value = value * 8 + (text[i] - '0');
                ++i;
                ++digits;
            }
            --i;
            out += static_cast<char>(value);
            continue;
        }
        switch (next) {
        case 'a': out += '\a'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'v': out += '\v'; break;
        default: out += next; break;  // \\ and anything unknown
        }
    }
    return out;
}

namespace {
QString notInstalled()
{
    return QStringLiteral("bsdtar is not installed (package libarchive); archives cannot be opened");
}
} // namespace

QString bsdtarError(const GError* error)
{
    if (g_error_matches(error, G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT))
        return notInstalled();
    return errorMessage(error);
}

QString decryptProblem()
{
    return sevenzip::installed() ? QString() : sevenzip::notInstalled();
}

ArchiveSummary summarizeArchive(const std::vector<ArchiveEntry>& entries)
{
    ArchiveSummary s;
    QSet<QByteArray> folders;
    QSet<QByteArray> top;
    for (const ArchiveEntry& e : entries) {
        const int slash = e.path.indexOf('/');
        top.insert(slash < 0 ? e.path : e.path.left(slash));
        for (int i = slash; i >= 0; i = e.path.indexOf('/', i + 1))
            folders.insert(e.path.left(i));  // the folders a path implies
        if (e.isDir) {
            folders.insert(e.path);
        } else {
            ++s.files;
            s.bytes += e.size;
            if (e.executable && slash < 0)
                ++s.executables;
        }
        if (e.symlink)
            ++s.symlinks;
        s.newest = std::max(s.newest, e.modified);
    }
    s.dirs = static_cast<quint64>(folders.size());
    s.topLevel = static_cast<int>(top.size());
    if (top.size() == 1 && folders.contains(*top.cbegin()))
        s.topFolder = *top.cbegin();
    return s;
}

bool cleanMemberPath(QByteArray& path, ArchiveDropped* dropped)
{
    while (path.endsWith('/'))
        path.chop(1);
    // What bsdtar does on extraction, so the listing shows what would
    // land: leading slashes go, "./" goes, and a member that climbs
    // out with ".." is refused, so it is not shown either.
    if (path.startsWith('/') && dropped)
        ++dropped->absolute;
    while (path.startsWith('/'))
        path = path.mid(1);
    while (path.startsWith("./"))
        path = path.mid(2);
    if (path.isEmpty() || path == ".")
        return false;
    if (path == ".." || path.startsWith("../") || path.contains("/../") || path.endsWith("/..")) {
        if (dropped)
            ++dropped->climbing;
        return false;
    }
    return true;
}

// A line of bsdtar -tv: mode, links, owner, group, size, month, day,
// clock or year, name. Owner and group are text of the archive's own
// choosing and may hold spaces ("domain users"), so the fields are not
// taken by position: the date is found (a size, a month, a day, a clock
// or a year, in that order) and the name is what follows it by one space,
// leading spaces of its own included.
std::vector<ArchiveEntry> parseArchiveListing(const QByteArray& output, int currentYear, ArchiveDropped* dropped)
{
    constexpr int kFieldLimit = 24;
    std::vector<ArchiveEntry> out;
    QSet<QByteArray> printed;  // names as the lines had them, for hard links
    for (const QByteArray& raw : output.split('\n')) {
        QByteArray line = raw;
        if (line.endsWith('\r'))
            line.chop(1);
        if (line.size() < 10)
            continue;
        const std::vector<std::pair<int, int>> f = fields(line, kFieldLimit);
        const auto text = [&](size_t i) { return line.mid(f[i].first, f[i].second - f[i].first); };
        if (f.empty() || f[0].first != 0 || f[0].second != 10)
            continue;
        const QByteArray mode = text(0);
        size_t at = 0;  // the month's field
        int month = 0;
        for (size_t i = 5; i + 2 < f.size() && at == 0; ++i) {
            const QByteArray size = text(i - 1);
            const QByteArray last = text(i + 2);
            const int day = text(i + 1).toInt();
            // A device has "major,minor" where the size is.
            const bool sized = isNumber(size) || (size.contains(',') && isNumber(QByteArray(size).replace(',', "")));
            const bool timed = (last.size() == 5 && last[2] == ':') || (last.size() == 4 && isNumber(last));
            if (!sized)
                continue;
            month = monthIndex(text(i));
            if (month != 0 && day >= 1 && day <= 31 && timed)
                at = i;
        }
        if (at == 0)
            continue;
        ArchiveEntry e;
        e.isDir = mode[0] == 'd';
        e.symlink = mode[0] == 'l';
        e.executable = mode[3] == 'x' || mode[3] == 's';
        e.size = text(at - 1).toULongLong();
        const int day = text(at + 1).toInt();
        const QByteArray clock = text(at + 2);
        QDateTime when;
        if (clock.contains(':')) {
            when = QDateTime(QDate(currentYear, month, day), QTime::fromString(QString::fromLatin1(clock), QStringLiteral("HH:mm")));
            if (when.isValid() && when > QDateTime::currentDateTime().addDays(1))
                when = when.addYears(-1);  // last year's date shown with a clock
        } else {
            when = QDateTime(QDate(clock.toInt(), month, day), QTime(0, 0));
        }
        e.modified = when.isValid() ? when.toSecsSinceEpoch() : 0;
        QByteArray path = line.mid(f[at + 2].second + 1);
        if (e.symlink) {
            const int arrow = path.indexOf(" -> ");
            if (arrow >= 0)
                path = path.left(arrow);
        } else if (mode[0] == 'h') {
            // "name link to target": the target is a member listed before,
            // which settles where to cut when a name holds the words too.
            static const QByteArray words(" link to ");
            int cut = path.indexOf(words);
            for (int i = cut; i >= 0; i = path.indexOf(words, i + 1))
                if (printed.contains(path.mid(i + words.size()))) {
                    cut = i;
                    break;
                }
            if (cut >= 0)
                path = path.left(cut);
        }
        printed.insert(path);
        path = unescapeName(path);
        if (!cleanMemberPath(path, dropped))
            continue;
        e.path = path;
        out.push_back(std::move(e));
    }
    return out;
}

ArchiveLister::ArchiveLister(QObject* parent)
    : QObject(parent)
{
}

ArchiveLister::~ArchiveLister()
{
    cancel();
}

void ArchiveLister::start(const Location& archive, quint64 generation, const QByteArray& password)
{
    cancel();
    const QByteArray path = archive.path();
    if (path.isEmpty()) {
        Q_EMIT failed(generation, QStringLiteral("archives open from local files only"));
        return;
    }
    if (!password.isEmpty()) {
        const sevenzip::Args args = sevenzip::listArgs(path);
        const QByteArray line = password + '\n';
        child_.run(args.argv(), [this, generation, path](const Child::Result& r) {
            if (!r.spawned) {
                Q_EMIT failed(generation, r.missing ? sevenzip::notInstalled() : r.error);
            } else if (!r.ok && sevenzip::wrongPassword(r.err, path)) {
                Q_EMIT passwordNeeded(generation, true);
            } else if (!r.ok) {
                Q_EMIT failed(generation, r.why("7z"));
            } else {
                ArchiveDropped dropped;
                std::vector<ArchiveEntry> entries = sevenzip::parseListing(r.out, &dropped);
                Q_EMIT listed(generation, std::move(entries), dropped);
            }
        }, &line);
        return;
    }
    const char* argv[] = {"bsdtar", "-tvf", path.constData(), nullptr};
    child_.run(argv, [this, generation, path](const Child::Result& r) {
        if (!r.spawned) {
            Q_EMIT failed(generation, r.missing ? notInstalled() : r.error);
            return;
        }
        if (!r.ok && sevenzip::listingEncrypted(r.err, path)) {
            Q_EMIT passwordNeeded(generation, false);
            return;
        }
        if (!r.ok) {
            Q_EMIT failed(generation, r.why("bsdtar"));
            return;
        }
        ArchiveDropped dropped;
        std::vector<ArchiveEntry> entries = parseArchiveListing(r.out, QDate::currentDate().year(), &dropped);
        Q_EMIT listed(generation, std::move(entries), dropped);
    });
}

void ArchiveLister::cancel()
{
    child_.cancel();
}

} // namespace core
