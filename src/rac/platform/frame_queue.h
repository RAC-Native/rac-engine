#pragma once
// rac/platform/frame_queue.h: how many of the window's presented frames may wait to be shown, with V-Sync on
// (docs/input-delay.md). FrameWait (frame_wait.h) asks it once a frame. No window and no graphics API here: tests/platform.
//
// A game presents its frames as fast as the swapchain takes them, so with V-Sync on the queue in front of the display stays full, and
// each picture is shown as many refreshes late as the queue holds: 12 ms on a 240 Hz display, 50 ms on a 60 Hz one. The limit is one of
// the game's own frames: 1 at 60 Hz, 2 at 120, 4 at 240.
//
// With one frame in the queue, a frame late by a little misses its refresh. When that happens often (a busy GPU, a compositor that
// tells too late that a frame was shown) one more is allowed; the lower limit is tried again after a minute, then after twice as long,
// and not again when the very first frames of a new try are late.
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
            n_ = missed_ = 0;
        } else {
            missed_ += gap > want + refresh * 0.75;
            ++n_;
            if (missed_ > kMissed && base + more_ < kMost) {
                ++more_;
                // (late as soon as it was tried again: it will be the next time too, a driver's or a compositor's way)
                lower_at_ = tried_ ? kNever : now + hold_;
                n_ = missed_ = 0;
                tried_ = false;
            } else if (n_ == kFrames) {
                n_ = missed_ = 0;
                tried_ = false;
            }
        }
        if (more_ > 0 && now >= lower_at_) {
            --more_;
            hold_ = std::min(hold_ * 2.0, kLongestHold);
            lower_at_ = now + hold_;
            n_ = missed_ = 0;
            tried_ = true;
        }
        return std::min(base + more_, kMost);
    }
    // The window or its pace changed (full screen, another display, V-Sync): the lowest limit tried again.
    void reset() {
        more_ = n_ = missed_ = 0;
        hold_ = kFirstHold;
        tried_ = false;
    }

    static constexpr int kMost = 4;      // (the swapchain's images, about: no limit)
    static constexpr int kFrames = 30;   // the frames looked at together
    static constexpr int kMissed = 3;    // the late ones among them that are not too many
    static constexpr double kFirstHold = 60000.0, kLongestHold = 960000.0, kNever = 1.0e300;  // ms

private:
    double last_ = -1.0e9, lower_at_ = 0.0, hold_ = kFirstHold;
    int more_ = 0, n_ = 0, missed_ = 0;
    bool tried_ = false;  // (a lower limit tried again, its first frames not over)
};

}  // namespace rac::platform
