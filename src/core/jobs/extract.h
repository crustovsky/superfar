// Extract members of an archive into a folder. bsdtar, in a child
// process, unpacks them into a hidden staging folder inside the
// destination; from there each entry is moved into place by the item
// loop a copy uses (engine.h), so nothing that exists is replaced
// unless the conflict answer or the policy says so, folders merge, and
// undo knows every item. The staging folder is on the destination's
// filesystem, so placing is a rename and the cost is the extraction.
//
// An encrypted zip is bsdtar's as well; what it cannot decrypt (7z, rar)
// is run again through 7z (sevenzip.h).
//
// Members are paths inside the archive; stripComponents drops that many
// leading folders so what sits in the current archive folder lands
// directly in the destination. No members means all of them; the archive
// is then listed first, for the totals. A destination that is not there
// is made, and undo takes it away as a whole. While bsdtar runs, Pause stops it, Abort
// kills it, and Skip leaves out the member it was writing.
#pragma once

#include "core/jobs/job.h"

#include <QSet>

namespace core {

class ExtractJob : public Job {
    Q_OBJECT
public:
    ExtractJob(Location archive, std::vector<QByteArray> members, Location destination, int stripComponents,
               QObject* parent = nullptr);
    ~ExtractJob() override { stop(); }

    // What the members come to, folders and all that is below them
    // counted, from the listing: the totals of the progress bars.
    void setTotals(quint64 items, quint64 bytes);

    // For an encrypted archive, when it is known already; else the job
    // asks (passwordNeeded). Once it has ended, the one that opened it;
    // empty when none did.
    void setPassword(const QByteArray& password) { password_ = password; }
    QByteArray workingPassword() const;

protected:
    void run() override;

private:
    friend struct Unpack;
    bool scan(JobProgress& p);
    bool wantPassword(bool again);
    bool isMember(const QByteArray& path) const;
    bool makeDestination();
    void settleDestination();
    Location unpack(const Location& staging, JobProgress& p);
    void place(const Location& staging, JobProgress& p);
    QString memberPath(const QByteArray& staged) const;
    QByteArray prefix() const;

    Location archive_;
    std::vector<QByteArray> members_;
    Location dest_;
    Location made_;  // the topmost folder made for the destination, if any
    QSet<QByteArray> listed_;  // every path in the archive, when all are asked for
    int strip_;
    quint64 items_ = 0;
    quint64 bytes_ = 0;
    QByteArray password_;
    bool asked_ = false;  // whatever is asked next, an answer was no good
    bool sevenZip_ = false;  // bsdtar cannot decrypt this one
};

} // namespace core
