#include "core/jobs/unpack.h"

#include "core/archive.h"
#include "core/child.h"
#include "core/sevenzip.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace core {

namespace {

constexpr int kPollMs = 100;
constexpr const char* kTarPrompt = "Enter passphrase:";

// The size of a regular file that is there, else 0.
quint64 sizeOf(const QByteArray& path)
{
    struct stat st {};
    return ::lstat(path.constData(), &st) == 0 && S_ISREG(st.st_mode) ? static_cast<quint64>(st.st_size) : 0;
}

} // namespace

Unpack::Unpack(ExtractJob& j, JobProgress& progress, const Location& staging, bool sevenZip)
    : job(j)
    , p(progress)
    , staging_(staging)
    , root_(sevenZip && !j.prefix().isEmpty() ? staging.descendant(j.prefix().chopped(1)) : staging)
    , rootPath_(root_.path() + '/')
    , sevenZip_(sevenZip)
{
    p.itemsDone = p.bytesDone = p.currentDone = 0;  // a second run starts over
}

Unpack::~Unpack()
{
    for (const int fd : {out_, in_})
        if (fd >= 0)
            ::close(fd);
}

// bsdtar takes what it is to extract for patterns: `file[1].txt` would
// match file1.txt and not itself, `a*b` every aXb as well. A backslash
// makes each of those characters stand for itself.
QByteArray literalPattern(const QByteArray& member)
{
    QByteArray out;
    out.reserve(member.size() + 4);
    for (const char c : member) {
        if (c == '\\' || c == '[' || c == ']' || c == '*' || c == '?')
            out += '\\';
        out += c;
    }
    return out;
}

bool Unpack::spawn()
{
    const sevenzip::Args args = [&] {
        if (sevenZip_)
            return sevenzip::extractArgs(job.archive_.path(), staging_.path(), job.members_);
        std::vector<QByteArray> tar = {"bsdtar", "-xvf", job.archive_.path(), "-C", staging_.path()};
        if (job.strip_ > 0)
            tar.push_back("--strip-components=" + QByteArray::number(job.strip_));
        tar.push_back("--");
        for (const QByteArray& m : job.members_)
            tar.push_back(literalPattern(m));
        return sevenzip::Args(std::move(tar));
    }();

    // Its stdin is a socket, not a pipe: writing to a child that has
    // gone is then an error to ignore and not a signal.
    int fds[2];
    int ends[2];
    if (::pipe2(fds, O_CLOEXEC) != 0) {
        job.logFail(job.archive_.displayPath(), QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }
    out_ = fds[0];
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) {
        job.logFail(job.archive_.displayPath(), QString::fromLocal8Bit(std::strerror(errno)));
        ::close(fds[1]);
        return false;
    }
    in_ = ends[0];
    // bsdtar names the members on stderr, 7z on stdout.
    GPtr<GSubprocessLauncher> launcher(
        g_subprocess_launcher_new(sevenZip_ ? G_SUBPROCESS_FLAGS_STDERR_SILENCE : G_SUBPROCESS_FLAGS_STDOUT_SILENCE));
    leaveTerminal(launcher.get());
    g_subprocess_launcher_setenv(launcher.get(), "LC_ALL", "C.UTF-8", TRUE);
    if (sevenZip_)
        g_subprocess_launcher_take_stdout_fd(launcher.get(), fds[1]);
    else
        g_subprocess_launcher_take_stderr_fd(launcher.get(), fds[1]);
    g_subprocess_launcher_take_stdin_fd(launcher.get(), ends[1]);
    GError* error = nullptr;
    proc_.reset(g_subprocess_launcher_spawnv(launcher.get(), args.argv(), &error));
    launcher.reset();  // and with it our end of the pipe: the child's exit is the end of the stream
    if (proc_)
        return true;
    GErrorPtr err(error);
    job.logFail(job.archive_.displayPath(),
                sevenZip_ && g_error_matches(err.get(), G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT) ? sevenzip::notInstalled()
                                                                                           : bsdtarError(err.get()));
    return false;
}

bool Unpack::run()
{
    if (!spawn())
        return false;
    if (sevenZip_) {
        // It asks once at most, and this is all there is to read.
        send(job.password_);
        ::shutdown(in_, SHUT_WR);
    }
    follow();
    if (!job.isAborted() && !givenUp_)
        return true;
    logFailures();
    return false;
}

void Unpack::follow()
{
    GCancellable* item = job.beginItem();
    char chunk[16384];
    for (;;) {
        if (job.isAborted() || encrypted_ || wrongPassword_ || doubtful_ || givenUp_) {
            g_subprocess_force_exit(proc_.get());
            break;
        }
        if (job.paused()) {
            g_subprocess_send_signal(proc_.get(), SIGSTOP);
            job.waitIfPaused();
            g_subprocess_send_signal(proc_.get(), SIGCONT);
            continue;
        }
        if (g_cancellable_is_cancelled(item)) {
            // Skip: the tool cannot be told, so the member is written
            // to the end and then left out.
            if (const QByteArray name = inFlight(); !name.isEmpty()
                && std::find(skipped_.begin(), skipped_.end(), name) == skipped_.end())
                skipped_.push_back(name);
            item = job.beginItem();
            continue;
        }
        struct pollfd pfd {out_, POLLIN, 0};
        const int ready = ::poll(&pfd, 1, kPollMs);
        if (ready < 0 && errno != EINTR)
            break;
        if (ready <= 0) {
            tick();
            continue;
        }
        const ssize_t n = ::read(out_, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        read(chunk, n);
        job.report(p);
    }
    settle();
    g_subprocess_wait(proc_.get(), nullptr, nullptr);
}

void Unpack::read(const char* data, qsizetype n)
{
    buffer_.append(data, n);
    // bsdtar has stopped to ask, on the line of the member it is at.
    if (!sevenZip_ && buffer_.endsWith(kTarPrompt)) {
        buffer_.chop(static_cast<qsizetype>(std::strlen(kTarPrompt)));
        givenUp_ = !answerPrompt();
    }
    qsizetype start = 0;
    for (qsizetype nl; (nl = buffer_.indexOf('\n', start)) >= 0; start = nl + 1)
        if (const QByteArray line = buffer_.mid(start, nl - start); !line.isEmpty())
            sevenZip_ ? sevenZipLine(line) : tarLine(line);
    buffer_.remove(0, start);
    if (const QByteArray name = inFlight(); name != current_)
        show(name);
}

// "x path", the path as it lands, escaped; the reason after it on the
// same line when it could not be written. Else "bsdtar: ...", for a
// member that was asked for or about the archive.
void Unpack::tarLine(const QByteArray& line)
{
    if (line.startsWith("x ")) {
        QByteArray name = unescapeName(line.mid(2));
        while (name.endsWith('/'))
            name.chop(1);
        if (const auto colon = name.indexOf(": "); colon > 0 && !exists(rootPath_ + name))
            failed(name.left(colon), name.mid(colon + 2));
        else
            named(name);
        proved_ = proved_ || prompted_;
        return;
    }
    const QByteArray text = line.mid(line.indexOf(": ") + 2);
    if (text.startsWith("Error exit delayed") || text.contains("Can't translate pathname"))
        return;  // the summary of the lines before; a name it extracted all the same
    const auto colon = text.indexOf(": ");
    const QByteArray name = colon > 0 ? unescapeName(text.left(colon)) : QByteArray();
    if (!job.isMember(name)) {
        complaint(text);
        return;
    }
    const QByteArray reason = text.mid(colon + 2);
    if (sevenzip::saysEncrypted(reason)) {
        encrypted_ = true;
        return;
    }
    failures_.emplace_back(job.archive_.displayPath() + QLatin1Char('/') + QString::fromUtf8(name), QString::fromUtf8(reason));
}

// "- path" (a member it writes) or "T path" (one it only reads), whole
// paths; "ERROR: reason : path"; "ERROR: archive" and the reason below.
void Unpack::sevenZipLine(const QByteArray& line)
{
    if (line.startsWith("- ") || line.startsWith("T ")) {
        if (const QByteArray name = landed(line.mid(2)); !name.isEmpty())
            named(name);
        return;
    }
    // Only 7z's own reason says that the password is wrong: never a
    // name, which the archive chooses and may read "Wrong password?".
    if (reasonFollows_) {
        reasonFollows_ = false;
        if (sevenzip::saysWrongPassword(line))
            wrongPassword_ = true;
        else
            complaint(line);
        return;
    }
    if (!line.startsWith("ERROR: "))
        return;
    const QByteArray text = line.mid(7);
    // "reason : path": the first cut that leaves a member's path.
    auto colon = text.indexOf(" : ");
    for (auto at = colon; at > 0; at = text.indexOf(" : ", at + 1))
        if (QByteArray path = text.mid(at + 3); job.isMember(path) || (path.endsWith('/') && job.isMember(path.chopped(1)))) {
            colon = at;
            break;
        }
    if (colon <= 0) {
        reasonFollows_ = true;
        return;
    }
    const QByteArray path = text.mid(colon + 3);
    const bool member = job.isMember(path) || (path.endsWith('/') && job.isMember(path.chopped(1)));
    if (sevenzip::saysWrongPassword(member ? text.left(colon) : text))
        wrongPassword_ = true;  // of a member, or "archive : Cannot open encrypted archive. Wrong password?"
    else
        failed(landed(path), text.left(colon));
}

// A path of 7z's below root_; empty for the folders above it.
QByteArray Unpack::landed(QByteArray path) const
{
    while (path.endsWith('/'))
        path.chop(1);
    const QByteArray prefix = job.prefix();
    return prefix.isEmpty() ? path : path.startsWith(prefix) ? path.mid(prefix.size()) : QByteArray();
}

void Unpack::named(const QByteArray& name)
{
    settle();
    current_ = name;
    show(name);
}

void Unpack::failed(const QByteArray& name, const QByteArray& reason)
{
    if (!sevenZip_ && sevenzip::saysEncrypted(reason)) {
        encrypted_ = true;
        return;
    }
    if (!sevenZip_ && prompted_ && !proved_) {
        doubtful_ = true;
        return;
    }
    failures_.emplace_back(job.memberPath(name), QString::fromUtf8(reason));
    if (sevenZip_ || prompted_)
        spoilt_.push_back(name);
}

void Unpack::complaint(const QByteArray& text)
{
    encrypted_ = encrypted_ || (!sevenZip_ && sevenzip::saysEncrypted(text));
    complaints_ += text + '\n';
}

// The member before is whole once the next is named.
void Unpack::settle()
{
    if (current_.isEmpty())
        return;
    ++p.itemsDone;
    base_ += sizeOf(rootPath_ + current_);
    p.bytesDone = base_;
    p.currentDone = 0;
    current_.clear();
}

void Unpack::show(const QByteArray& name)
{
    p.currentName = QString::fromUtf8(name.mid(name.lastIndexOf('/') + 1));
    p.from = job.memberPath(name);
    p.to = QString::fromUtf8(QByteArray(job.dest_.path() + '/' + name));
}

// bsdtar names a member when it starts on it and ends the line when it
// is written: the name of a line still open, else the last one named.
QByteArray Unpack::inFlight() const
{
    return !sevenZip_ && buffer_.startsWith("x ") ? unescapeName(buffer_.mid(2)) : current_;
}

void Unpack::tick()
{
    const QByteArray name = inFlight();
    if (name.isEmpty())
        return;
    p.currentDone = sizeOf(rootPath_ + name);
    p.bytesDone = base_ + (name == current_ ? p.currentDone : sizeOf(rootPath_ + current_) + p.currentDone);
    job.report(p);
}

// bsdtar waits on its stdin, so nothing it wrote is lost while the user
// types. It asks again when the password is wrong.
bool Unpack::answerPrompt()
{
    const bool again = prompted_;
    prompted_ = true;
    if ((again || job.password_.isEmpty()) && !job.wantPassword(again))
        return false;
    proved_ = trusted_;
    send(job.password_);
    return true;
}

void Unpack::send(const QByteArray& password)
{
    const QByteArray line = password + '\n';
    (void)::send(in_, line.constData(), static_cast<size_t>(line.size()), MSG_NOSIGNAL);
}

void Unpack::close()
{
    const auto remove = [&](const QByteArray& name) {
        const Location staged = root_.descendant(name);
        if (name.isEmpty() || !exists(staged.path()))
            return false;
        if (g_file_query_file_type(staged.gfile(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, nullptr) == G_FILE_TYPE_DIRECTORY)
            removeTree(staged.gfile());
        else
            g_file_delete(staged.gfile(), nullptr, nullptr);
        return true;
    };
    // 7z says nothing about a member it does not find.
    if (sevenZip_ && failures_.empty())
        for (const QByteArray& m : job.members_)
            if (!exists(rootPath_ + landed(m)))
                failed(landed(m), "not in the archive");
    for (const QByteArray& name : skipped_)
        if (remove(name))
            job.logSkip(job.memberPath(name));
    for (const QByteArray& name : spoilt_)
        remove(name);
    // A failure the tool put no member's name to is the archive's.
    if (!g_subprocess_get_successful(proc_.get()) && failures_.empty()) {
        const QString said = QString::fromUtf8(complaints_).trimmed();
        job.logFail(job.archive_.displayPath(),
                    !said.isEmpty() ? said : sevenZip_ ? ExtractJob::tr("7z failed") : ExtractJob::tr("bsdtar failed"));
    }
    logFailures();
}

void Unpack::logFailures()
{
    for (const auto& [path, reason] : failures_)
        job.logFail(path, reason);
}

} // namespace core
