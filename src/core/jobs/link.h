// Symbolic links to a set of local items, made in a destination folder:
// each under its item's name, pointing at the item's absolute path. A
// name that is taken is a conflict like a copy's; what was made is
// recorded, so undo takes the links back.
#pragma once

#include "core/jobs/job.h"

namespace core {

class LinkJob : public Job {
    Q_OBJECT
public:
    LinkJob(std::vector<Location> sources, Location destination, QObject* parent = nullptr);
    ~LinkJob() override { stop(); }

protected:
    void run() override;

private:
    std::vector<Location> sources_;
    Location dest_;
};

} // namespace core
