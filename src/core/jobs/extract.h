// Extract members of an archive into a folder. bsdtar, in a child
// process, unpacks them into a hidden staging folder inside the
// destination; from there each entry is moved into place by the item
// loop a copy uses (engine.h), so nothing that exists is replaced
// unless the conflict answer or the policy says so, folders merge, and
// undo knows every item. The staging folder is on the destination's
// filesystem, so placing is a rename and the cost is the extraction.
//
// Members are paths inside the archive; stripComponents drops that many
// leading folders so what sits in the current archive folder lands
// directly in the destination. While bsdtar runs, Pause stops it, Abort
// kills it, and Skip leaves out the member it was writing.
#pragma once

#include "core/jobs/job.h"

typedef struct _GSubprocess GSubprocess;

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

protected:
    void run() override;

private:
    struct Unpack;
    void unpack(const Location& staging, JobProgress& p);
    void place(const Location& staging, JobProgress& p);
    QString memberPath(const QByteArray& staged) const;

    Location archive_;
    std::vector<QByteArray> members_;
    Location dest_;
    int strip_;
    quint64 items_ = 0;
    quint64 bytes_ = 0;
};

} // namespace core
