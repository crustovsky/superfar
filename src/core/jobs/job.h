// A filesystem job: one worker thread doing synchronous GIO calls, a
// QObject on the main thread reporting progress and asking questions.
// Pause blocks the worker, Skip cancels the current item's cancellable,
// Abort cancels it and ends the run. Conflicts and errors block the
// worker until the main thread answers, unless the job is unattended,
// in which case the default policy applies and the log records it.
#pragma once

#include "core/location.h"
#include "core/undo.h"

#include <QObject>
#include <QString>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

typedef struct _GCancellable GCancellable;
typedef struct _GError GError;

namespace core {

enum class JobKind { Copy, Move, Trash, Delete, Extract, Pack, Attributes, Undo, Redo, Restore, Link };

struct JobProgress {
    enum class Phase { Scanning, Running, Done };
    Phase phase = Phase::Scanning;
    quint64 itemsDone = 0;
    quint64 itemsTotal = 0;
    quint64 bytesDone = 0;
    quint64 bytesTotal = 0;
    quint64 currentDone = 0;
    quint64 currentTotal = 0;
    QString currentName;
    QString from;  // display paths of the current item
    QString to;
};

enum class ConflictAction { Ask, Skip, Overwrite, OverwriteIfNewer, Rename };
// AsAdmin: try the item again through admin:// (core/admin.h). As a
// policy it covers every later item that is denied, and only those.
enum class ErrorAction { Ask, Skip, Retry, Abort, DeletePermanently, AsAdmin };

struct Conflict {
    QString name;
    QString sourcePath;
    QString targetPath;
    quint64 sourceSize = 0;
    quint64 targetSize = 0;
    qint64 sourceModified = 0;
    qint64 targetModified = 0;
    bool sourceIsDir = false;
    bool targetIsDir = false;
    // The target has no trash to keep what an overwrite replaces, so
    // that overwrite could not be undone.
    bool cannotUndo = false;
};

struct Failure {
    QString name;
    QString path;
    QString message;
    bool offerDelete = false;  // trash refused; permanent delete is an option
    bool offerAdmin = false;   // permission denied on a local path, and admin:// is there
};

struct LogEntry {
    // Overwritten: replaced for good, where the target has no trash.
    enum class Kind { Skipped, Failed, Overwritten };
    Kind kind = Kind::Skipped;
    QString path;
    QString message;
};

class Job : public QObject {
    Q_OBJECT
public:
    ~Job() override;

    JobKind kind() const { return kind_; }
    QString title() const;

    // Once: a job that has started, or was aborted while it waited in
    // the queue, does not start again.
    void start();
    bool hasStarted() const { return started_; }
    void setPaused(bool paused);
    bool paused() const { return paused_; }
    void skip();
    // False where the job is one item and Skip would be Abort by another name.
    bool canSkip() const { return kind_ != JobKind::Pack; }
    void abort();
    void setUnattended(bool on) { unattended_ = on; }
    bool unattended() const { return unattended_; }
    // A policy chosen before the start, so no conflict is asked about.
    void setConflictPolicy(ConflictAction action) { conflictPolicy_ = action; }
    void answerConflict(ConflictAction action, bool applyToAll);
    void answerError(ErrorAction action, bool applyToAll);
    void answerPassword(const QByteArray& password);

    bool aborted() const { return aborted_; }
    bool done() const { return done_; }
    // Valid once finished() has been emitted.
    const std::vector<LogEntry>& log() const { return log_; }
    // What the job did, for the undo stack: valid once finished() has
    // been emitted, and the taker's to move from.
    std::vector<UndoItem>& undoItems() { return undo_; }
    // What the job is about, in the user's words ("12 items", a name).
    void setSubject(const QString& subject) { subject_ = subject; }
    const QString& subject() const { return subject_; }
    // What it will do, for the row of a job that waits in the queue
    // ("12 items from /a to /b").
    void setPlan(const QString& plan) { plan_ = plan; }
    const QString& plan() const { return plan_; }

Q_SIGNALS:
    void started();
    void progress(const core::JobProgress& p);
    void conflict(const core::Conflict& c);
    void failure(const core::Failure& f);
    // what is encrypted; again: the password given before was wrong.
    void passwordNeeded(const QString& what, bool again);
    void finished();

protected:
    Job(JobKind kind, QObject* parent);
    virtual void run() = 0;
    // Subclass destructors call this first, so the worker is gone before
    // their members are.
    void stop();

    // Worker-side helpers.
    bool waitIfPaused();  // false once aborted
    bool isAborted() const { return aborted_; }
    // A fresh cancellable for the next item. The previous one is released,
    // so never hold the pointer across a nested item.
    GCancellable* beginItem();
    // asked tells an answer given to this very question from a policy.
    ConflictAction askConflict(const Conflict& c, bool* asked = nullptr);
    ErrorAction askError(const Failure& f);
    // Nothing when the job is aborted, or unattended: nobody is there.
    std::optional<QByteArray> askPassword(const QString& what, bool again);
    void report(const JobProgress& p, bool force = false);
    void logSkip(const QString& path, const QString& message = QString());
    void record(UndoItem item);
    // Fills in a failure from the error on an operation between a and
    // b (b may be invalid): the system's words and, when permission was
    // denied on a local path, the offer to go on as administrator. A
    // denial that came back through admin:// is worded as polkit's.
    void describe(Failure& f, const GError* error, const Location& a, const Location& b = Location());
    // An overwrite is about to replace target: it goes to the trash
    // first, which is what makes the overwrite undoable. False when
    // there is no trash for it; the caller then overwrites for good,
    // and the log says so unless the user was warned when asked.
    bool keepReplaced(const Location& target, GCancellable* cancellable, bool warned);
    static bool canTrash(const Location& target);
    void logFail(const QString& path, const QString& message);

private:
    friend struct TransferEngine;  // the item loop copy, move and extract share
    void cancelCurrent();

    JobKind kind_;
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic<bool> paused_ = false;
    std::atomic<bool> aborted_ = false;
    std::atomic<bool> unattended_ = false;
    std::atomic<bool> done_ = false;
    bool answered_ = false;
    ConflictAction conflictAnswer_ = ConflictAction::Skip;
    ConflictAction conflictPolicy_ = ConflictAction::Ask;
    ErrorAction errorAnswer_ = ErrorAction::Skip;
    ErrorAction errorPolicy_ = ErrorAction::Ask;
    QByteArray passwordAnswer_;
    GCancellable* current_ = nullptr;
    std::vector<LogEntry> log_;
    std::vector<UndoItem> undo_;
    QString subject_;
    QString plan_;
    bool started_ = false;
    qint64 lastReport_ = 0;
};

} // namespace core

Q_DECLARE_METATYPE(core::JobProgress)
Q_DECLARE_METATYPE(core::Conflict)
Q_DECLARE_METATYPE(core::Failure)
