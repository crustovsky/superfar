#include "core/child.h"

#include "core/gobject.h"

#include <algorithm>
#include <cerrno>

#include <sys/mman.h>
#include <unistd.h>

namespace core {

namespace {

QByteArray takeBytes(GBytes* bytes)
{
    if (!bytes)
        return {};
    gsize n = 0;
    const char* data = static_cast<const char*>(g_bytes_get_data(bytes, &n));
    QByteArray out(data, static_cast<qsizetype>(n));
    g_bytes_unref(bytes);
    return out;
}

// The input is a file in memory, whole before the child starts. Through
// a pipe a child that exits without reading it fails the write, and GIO
// then drops the output and leaks its readers.
bool giveInput(GSubprocessLauncher* launcher, const QByteArray& input)
{
    const int fd = ::memfd_create("input", MFD_CLOEXEC);
    if (fd < 0)
        return false;
    for (qsizetype at = 0; at < input.size();) {
        const ssize_t n = ::write(fd, input.constData() + at, static_cast<size_t>(input.size() - at));
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        at += n;
    }
    ::lseek(fd, 0, SEEK_SET);
    g_subprocess_launcher_take_stdin_fd(launcher, fd);
    return true;
}

} // namespace

void leaveTerminal(GSubprocessLauncher* launcher)
{
    g_subprocess_launcher_set_child_setup(launcher, [](gpointer) { ::setsid(); }, nullptr, nullptr);
}

// One run: both streams read in pieces, so that the limit is seen while
// the program still writes, and the exit waited for. It lives until all
// three have ended, which a cancel only hurries.
struct Child::Call {
    Child* self;
    // Their own references: once cancelled, self has moved on or is
    // gone and must not be touched.
    GPtr<GCancellable> cancellable;
    GPtr<GSubprocess> process;
    std::function<void(const Result&)> done;
    qint64 limit;
    Result r;
    bool failed = false;
    int pending = 3;  // stdout, stderr, the exit

    void start()
    {
        read(g_subprocess_get_stdout_pipe(process.get()), &onOut);
        read(g_subprocess_get_stderr_pipe(process.get()), &onErr);
        g_subprocess_wait_async(process.get(), cancellable.get(), &onExit, this);
    }

    void read(GInputStream* stream, GAsyncReadyCallback then)
    {
        g_input_stream_read_bytes_async(stream, 64 * 1024, G_PRIORITY_DEFAULT, cancellable.get(), then, this);
    }

    static void onOut(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto* call = static_cast<Call*>(data);
        if (call->took(G_INPUT_STREAM(source), result, call->r.out))
            call->read(G_INPUT_STREAM(source), &onOut);
    }

    static void onErr(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto* call = static_cast<Call*>(data);
        if (call->took(G_INPUT_STREAM(source), result, call->r.err))
            call->read(G_INPUT_STREAM(source), &onErr);
    }

    static void onExit(GObject* source, GAsyncResult* result, gpointer data)
    {
        GError* error = nullptr;
        g_subprocess_wait_finish(G_SUBPROCESS(source), result, &error);
        static_cast<Call*>(data)->ended(error);
    }

    // True when there may be more to read. May delete this when not.
    bool took(GInputStream* stream, GAsyncResult* result, QByteArray& to)
    {
        GError* error = nullptr;
        GBytes* bytes = g_input_stream_read_bytes_finish(stream, result, &error);
        gsize n = 0;
        const char* data = bytes ? static_cast<const char*>(g_bytes_get_data(bytes, &n)) : nullptr;
        if (n > 0 && !r.overflow) {
            const qint64 room = limit < 0 ? static_cast<qint64>(n) : limit - to.size();
            to.append(data, static_cast<qsizetype>(std::min(static_cast<qint64>(n), room)));
            if (static_cast<qint64>(n) > room) {
                // Killed, and read on to the end its pipes now reach.
                r.overflow = true;
                g_subprocess_force_exit(process.get());
            }
        }
        if (bytes)
            g_bytes_unref(bytes);
        if (n > 0)
            return true;
        ended(error);
        return false;
    }

    void ended(GError* error)
    {
        GErrorPtr gerr(error);
        if (gerr && !failed) {
            failed = true;
            r.error = errorMessage(gerr.get());
        }
        if (--pending > 0)
            return;
        std::unique_ptr<Call> owner(this);
        if (g_cancellable_is_cancelled(cancellable.get()))
            return;
        // The child is done: nothing to kill later.
        g_object_unref(self->process_);
        g_object_unref(self->cancellable_);
        self->process_ = nullptr;
        self->cancellable_ = nullptr;
        r.spawned = true;
        r.ok = !failed && !r.overflow && g_subprocess_get_successful(process.get());
        if (r.overflow)
            r.error = QStringLiteral("it wrote more than %1 bytes and was stopped").arg(limit);
        done(r);  // may destroy self
    }
};

QString Child::Result::why(const char* tool, bool lastLineOnly) const
{
    QString message = QString::fromUtf8(err).trimmed();
    if (lastLineOnly)
        if (const qsizetype nl = message.lastIndexOf(QLatin1Char('\n')); nl >= 0)
            message = message.mid(nl + 1).trimmed();
    if (message.isEmpty())
        message = error;
    if (message.isEmpty())
        message = QStringLiteral("%1 failed").arg(QLatin1String(tool));
    return message;
}

void Child::run(const char* const* argv, std::function<void(const Result&)> done, const QByteArray* input,
                const char* const* env)
{
    cancel();
    GPtr<GSubprocessLauncher> launcher(g_subprocess_launcher_new(static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE)));
    if (ownSession_)
        leaveTerminal(launcher.get());
    g_subprocess_launcher_setenv(launcher.get(), "LC_ALL", "C.UTF-8", TRUE);
    for (; env && env[0] && env[1]; env += 2)
        g_subprocess_launcher_setenv(launcher.get(), env[0], env[1], TRUE);
    if (input && !giveInput(launcher.get(), *input)) {
        Result r;
        r.error = QString::fromLocal8Bit(g_strerror(errno));
        done(r);
        return;
    }
    GError* error = nullptr;
    GSubprocess* process = g_subprocess_launcher_spawnv(launcher.get(), argv, &error);
    if (!process) {
        GErrorPtr err(error);
        Result r;
        r.missing = g_error_matches(err.get(), G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT);
        r.error = errorMessage(err.get());
        done(r);
        return;
    }
    process_ = process;
    cancellable_ = g_cancellable_new();
    auto* call = new Call{this, GPtr<GCancellable>(G_CANCELLABLE(g_object_ref(cancellable_))),
                          GPtr<GSubprocess>(G_SUBPROCESS(g_object_ref(process))), std::move(done), limit_, {}};
    call->start();
}

Child::Result Child::runBlocking(const char* const* argv, GCancellable* cancellable, const QByteArray* input)
{
    GPtr<GSubprocessLauncher> launcher(g_subprocess_launcher_new(static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE)));
    leaveTerminal(launcher.get());
    g_subprocess_launcher_setenv(launcher.get(), "LC_ALL", "C.UTF-8", TRUE);
    Result r;
    if (input && !giveInput(launcher.get(), *input)) {
        r.error = QString::fromLocal8Bit(g_strerror(errno));
        return r;
    }
    GError* error = nullptr;
    GPtr<GSubprocess> process(g_subprocess_launcher_spawnv(launcher.get(), argv, &error));
    if (!process) {
        GErrorPtr err(error);
        r.missing = g_error_matches(err.get(), G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT);
        r.error = errorMessage(err.get());
        return r;
    }
    r.spawned = true;
    GBytes* out = nullptr;
    GBytes* err = nullptr;
    const bool ran = g_subprocess_communicate(process.get(), nullptr, cancellable, &out, &err, &error);
    GErrorPtr gerr(error);
    r.out = takeBytes(out);
    r.err = takeBytes(err);
    r.error = errorMessage(gerr.get());
    if (!ran)
        g_subprocess_force_exit(process.get());
    g_subprocess_wait(process.get(), nullptr, nullptr);
    r.ok = ran && g_subprocess_get_successful(process.get());
    return r;
}

void Child::cancel()
{
    if (!process_)
        return;
    g_cancellable_cancel(cancellable_);
    g_subprocess_force_exit(process_);
    g_object_unref(process_);
    g_object_unref(cancellable_);
    process_ = nullptr;
    cancellable_ = nullptr;
}

} // namespace core
