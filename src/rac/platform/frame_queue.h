#pragma once
// rac/platform/frame_queue.h: how many of the window's presented frames may wait to be shown, with V-Sync on
// (docs/input-delay.md). FrameWait (frame_wait.h) asks it once a frame. No window and no graphics API here: tests/platform.
//
// A game presents its frames as fast as the swapchain takes them, so with V-Sync on the queue in front of the display stays full, and
// each picture is shown as many refreshes late as the queue holds: 12 ms on a 240 Hz display, 50 ms on a 60 Hz one. The limit is one of
// the game's own frames: 1 at 60 Hz, 2 at 120, 4 at 240.
//
// With one frame in the queue, a frame late by a little misses its refresh. When that happens often (a busy GPU, a compositor that
// tells too late that a frame was shown) one more is allowed. "Often" is 4 of 30 frames, up to no limit; or 4 in 10 s, a picture shown
// twice every second or two, which is seen: that allows one more than the lowest limit and no further, as late frames so few may have
// causes no queue helps. The lower limit is tried again after 15 s: the frames were often late for a while only (a level's start). A
// try costs a few late frames, so one that did not hold for a minute makes the next come four times later, up to 16 minutes.
#include <algorithm>
#include <cmath>

namespace rac::platform {

class FrameQueue {
public:
    // Once a frame, before the wait: the limit for it. `now` in ms; `hz` the display's refresh (0: not known); `period` the ms
    // meant between the window's frames, when they are not one a refresh (0: one a refresh).
    int limit(double now, double hz, double period) {
        const int base = hz > 0.0 ? std::clamp(static_cast<int>(std::lround(hz / 60.0)), 1, kMost) : 2;
        const double refresh = hz > 0.0 ? 1000.0 / hz : 1000.0 / 60.0;
        const double want = std::max(refresh, period);
        const double gap = now - last_;
        last_ = now;
        if (gap > want * 3.0) {  // (a load, minimised, a drag: not the queue's)
            start_over(now);
        } else {
            const bool late = gap > want + refresh * 0.75 && !lowered_;  // (the first wait for a lower limit is a refresh longer)
            lowered_ = false;
            missed_ += late, seldom_ += late;
            ++n_;
            if ((missed_ > kMissed || (seldom_ > kMissed && more_ == 0)) && base + more_ < kMost) {
                ++more_;
                hold_ = now - lowered_at_ < kProven ? std::min(hold_ * 4.0, kLongestHold) : kFirstHold;
                lower_at_ = now + hold_;
                start_over(now);
            } else {
                if (n_ == kFrames) n_ = missed_ = 0;
                if (now - since_ >= kLong) since_ = now, seldom_ = 0;
            }
        }
        if (more_ > 0 && now >= lower_at_) {
            --more_;
            lowered_at_ = now;
            lower_at_ = now + hold_;
            lowered_ = true;
            start_over(now);
        }
        return std::min(base + more_, kMost);
    }
    // The window or its pace changed (its size, full screen, another display, V-Sync): the lowest limit tried again.
    void reset() {
        more_ = n_ = missed_ = seldom_ = 0;
        since_ = last_;
        hold_ = kFirstHold;
        lowered_at_ = kLongAgo;
    }

    static constexpr int kMost = 4;      // (the swapchain's images, about: no limit)
    static constexpr int kFrames = 30;   // the frames looked at together
    static constexpr int kMissed = 3;    // the late ones among them, or in kLong, that are not too many
    static constexpr double kLong = 10000.0;  // ms
    static constexpr double kFirstHold = 15000.0, kLongestHold = 960000.0;  // ms before a lower limit is tried
    static constexpr double kProven = 60000.0;                              // ms after which that limit held

private:
    void start_over(double now) {
        n_ = missed_ = seldom_ = 0;
        since_ = now;
    }

    static constexpr double kLongAgo = -1.0e9;
    double last_ = kLongAgo, lower_at_ = 0.0, hold_ = kFirstHold;
    double lowered_at_ = kLongAgo;  // (when a lower limit was tried last)
    double since_ = kLongAgo;       // (seldom_ counts from here)
    int more_ = 0, n_ = 0, missed_ = 0, seldom_ = 0;
    bool lowered_ = false;  // (in the last call)
};

}  // namespace rac::platform
