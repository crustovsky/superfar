// A tab's trail: the folders it showed before this one and, after going
// back, the ones it came back from, each with the name the cursor was on.
// A move is noted when it starts and counted when the tab gets somewhere,
// so a path that was mistyped or a folder that is gone leaves no stop.
#pragma once

#include "core/location.h"

#include <QByteArray>
#include <utility>
#include <vector>

class History {
public:
    struct Stop {
        core::Location dir;
        QByteArray cursor;
    };
    static constexpr std::size_t kMax = 50;

    const Stop* back() const { return back_.empty() ? nullptr : &back_.back(); }
    const Stop* forward() const { return forward_.empty() ? nullptr : &forward_.back(); }

    // The tab sets off from a stop: along the trail (-1 back, 1 forward)
    // or off it (0). A move that starts before the last one got anywhere
    // still comes from where that one started, and is off the trail.
    void leave(Stop from, int step = 0)
    {
        if (from_.dir.isValid()) {
            step_ = 0;
            return;
        }
        from_ = std::move(from);
        step_ = step;
    }

    // The tab shows a folder. Nothing to count unless a move was noted.
    void arrived(const core::Location& here)
    {
        const int step = std::exchange(step_, 0);
        Stop from = std::exchange(from_, Stop());
        if (!from.dir.isValid())
            return;
        auto& ahead = step < 0 ? back_ : forward_;   // where the stop aimed at is
        auto& behind = step < 0 ? forward_ : back_;
        if (step != 0 && !ahead.empty()) {
            const bool there = ahead.back().dir == here;
            ahead.pop_back();  // reached, or gone: the tab fell back elsewhere
            if (there) {
                push(behind, std::move(from));
                return;
            }
            if (from.dir != here)
                push(back_, std::move(from));
            return;
        }
        if (from.dir == here)
            return;
        push(back_, std::move(from));
        forward_.clear();
    }

private:
    static void push(std::vector<Stop>& trail, Stop stop)
    {
        if (trail.size() == kMax)
            trail.erase(trail.begin());
        trail.push_back(std::move(stop));
    }

    std::vector<Stop> back_;
    std::vector<Stop> forward_;
    Stop from_;
    int step_ = 0;
};
