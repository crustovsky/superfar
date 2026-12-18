// Pack entries of one folder into a new archive with bsdtar in a child
// process; the archive's extension picks the format (-a), options go to
// bsdtar's --options. Names are written NUL-separated to a list file,
// so a name starting with a dash is a name. The scan walks the items
// for the totals; bsdtar's -v on stderr then reports each member. Pause
// stops the tool, Skip does nothing (canSkip), and a pack that fails or
// is aborted takes its archive away. With a password the archive (a zip
// or a 7z) is written by 7z instead, which takes it on its stdin.
#pragma once

#include "core/jobs/job.h"

#include <QByteArray>
#include <vector>

namespace core {

class PackJob : public Job {
    Q_OBJECT
public:
    PackJob(Location parent, std::vector<QByteArray> names, Location archive, QByteArray options,
            QObject* parentObject = nullptr);
    ~PackJob() override { stop(); }
    // Before start. Never on a command line, never kept past the job.
    void setPassword(QByteArray password) { password_ = std::move(password); }
    // Whether an archive of this name can have a password, and whether
    // the tool that writes one is there (its absence in words).
    static bool takesPassword(const QByteArray& archiveName);
    static QString passwordToolMissing();

protected:
    void run() override;

private:
    struct Scan;
    Location parent_;
    std::vector<QByteArray> names_;
    Location archive_;
    QByteArray options_;
    QByteArray password_;
};

} // namespace core
