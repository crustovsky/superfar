// One run of bsdtar or 7z for an ExtractJob, read as it goes: the
// progress, the errors by member, Pause, Skip and Abort, and the
// question for a password. Internal to core/jobs.
#pragma once

#include "core/gobject.h"
#include "core/jobs/extract.h"

#include <QByteArray>
#include <vector>

namespace core {

// In extract.cpp.
void emptyTree(GFile* dir);
void removeTree(GFile* dir);
bool exists(const QByteArray& path);

QByteArray literalPattern(const QByteArray& member);

struct Unpack {
    Unpack(ExtractJob& j, JobProgress& progress, const Location& staging, bool sevenZip);
    ~Unpack();

    // False when the job is over: aborted, or the tool did not start.
    bool run();
    // Takes out what was skipped or is no good, and logs it.
    void close();

    // bsdtar met something it cannot decrypt.
    bool encrypted() const { return encrypted_; }
    // bsdtar took the password, and the first member it decrypted is
    // rubbish. The old zip encryption checks one byte, so it takes 1
    // wrong password in 256; or the archive is damaged.
    bool doubtful() const { return doubtful_; }
    // The user stands by the password: failures are damage.
    void trustPassword() { proved_ = trusted_ = true; }
    // 7z did not get in with the password it was given.
    bool wrongPassword() const { return wrongPassword_; }
    // The folder whose contents belong in the destination. 7z cannot
    // strip leading folders: it is below the staging folder there.
    const Location& root() const { return root_; }

private:
    bool spawn();
    void follow();
    void read(const char* data, qsizetype n);
    void tarLine(const QByteArray& line);
    void sevenZipLine(const QByteArray& line);
    QByteArray landed(QByteArray path) const;
    void named(const QByteArray& name);
    void failed(const QByteArray& name, const QByteArray& reason);
    void complaint(const QByteArray& text);
    void logFailures();
    void settle();
    void show(const QByteArray& name);
    QByteArray inFlight() const;
    void tick();
    bool answerPrompt();
    void send(const QByteArray& password);

    ExtractJob& job;
    JobProgress& p;
    Location staging_;
    Location root_;
    QByteArray rootPath_;  // of root_, with the slash
    bool sevenZip_;
    GPtr<GSubprocess> proc_;
    int out_ = -1;  // what the tool says
    int in_ = -1;   // its stdin, for the password
    QByteArray buffer_;
    QByteArray current_;  // the member being written, as staged
    quint64 base_ = 0;    // bytes of the members before it
    std::vector<QByteArray> skipped_;
    std::vector<QByteArray> spoilt_;  // failed while decrypting: not worth placing
    QByteArray complaints_;  // what was said about no member in particular
    bool reasonFollows_ = false;  // 7z puts the reason on the line after
    // Kept until the run stands: one that is done again with 7z or with
    // another password has nothing to report.
    std::vector<std::pair<QString, QString>> failures_;
    bool prompted_ = false;
    bool encrypted_ = false;
    bool wrongPassword_ = false;
    bool doubtful_ = false;
    bool trusted_ = false;
    bool proved_ = false;  // a member came out whole with this password
    bool givenUp_ = false;  // a password was wanted and there is none
};

} // namespace core
