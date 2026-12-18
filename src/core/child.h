// A child process run to its end for its output: spawned under
// LC_ALL=C.UTF-8 with stdout and stderr piped, read whole or up to a
// limit, and killed when cancelled. Cancelling a GIO read does not stop the child, which
// would then work to the end for nobody (rule 16), so the handle is
// kept and force-exited. One run at a time: a new run cancels the one
// before. The lister, the page renderer and the video probe each hold
// one per kind of call.
#pragma once

#include <QByteArray>
#include <QString>
#include <functional>

typedef struct _GCancellable GCancellable;
typedef struct _GSubprocess GSubprocess;
typedef struct _GSubprocessLauncher GSubprocessLauncher;

namespace core {

// The children of this launcher get a session of their own: with no
// terminal to open, a tool that wants a password reads its stdin and
// cannot ask in the shell superfar was started from.
void leaveTerminal(GSubprocessLauncher* launcher);

class Child {
public:
    struct Result {
        bool spawned = false;  // false: the program could not be started
        bool missing = false;  // ... because it is not installed
        bool ok = false;       // it ran and exited with success
        bool overflow = false; // it wrote more than the limit and was killed
        QByteArray out;
        QByteArray err;
        QString error;         // the spawn or read error, when there was one

        // Why a run failed, for a message: what the tool wrote to
        // stderr (its last line only when asked: some tools print what
        // they could first), else the error, else "<tool> failed".
        QString why(const char* tool, bool lastLineOnly = false) const;
    };

    // ownSession: see leaveTerminal(). Not for a player, say, which
    // should go when Ctrl+C in that shell ends superfar.
    explicit Child(bool ownSession = false)
        : ownSession_(ownSession)
    {
    }
    ~Child() { cancel(); }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;

    // argv is null terminated. done runs on the main thread, once,
    // unless cancel() or another run() comes first; when the program
    // cannot be started it runs before run() returns. It may start the
    // next run or destroy the Child. input, when given, is written to
    // the child's stdin, which is then closed; env is a null terminated
    // list of names and values set for the child on top of ours.
    void run(const char* const* argv, std::function<void(const Result&)> done, const QByteArray* input = nullptr,
             const char* const* env = nullptr);
    void cancel();
    // The most either stream of the runs that follow may write. A program
    // that writes more is killed, and its result says overflow with what
    // came before the limit: what a tool writes about a hostile file is
    // the file's to decide, and all of it would be held in memory.
    void setOutputLimit(qint64 bytes) { limit_ = bytes; }
    // The same for a job's worker thread: returns when the program has
    // ended, or has been killed because cancellable was cancelled.
    static Result runBlocking(const char* const* argv, GCancellable* cancellable, const QByteArray* input = nullptr);
    bool running() const { return process_ != nullptr; }

private:
    struct Call;

    bool ownSession_;
    qint64 limit_ = -1;  // none
    GCancellable* cancellable_ = nullptr;
    GSubprocess* process_ = nullptr;
};

} // namespace core
