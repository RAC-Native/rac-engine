#pragma once
// rac/platform/frame_wait.h: a game's loop waits for the display before it reads its input, not after (docs/input-delay.md).
//
//   static rac::platform::FrameWait<rac::vk::FrameWaitDisplay> frame_wait("RAC3_");
//   while (running) {
//       frame_wait.before_input(vsync, display_hz, period_ms, width, height);  // then the events and the pad
//       const double read_at = frame_wait.now();
//       ...
//       frame_wait.before_present(read_at);                         // of the picture about to be presented
//       end_frame();
//       frame_wait.after_present();
//   }
//
// `Display` is the game's window and swapchain, four static functions: rac::vk::FrameWaitDisplay (rac/vk/frame_wait_display.h) for the
// games on rac::vk; a game with a device of its own gives its own:
//   bool limits_queue()                       the swapchain has a queue to limit now (V-Sync's, and the driver can say when a present is shown)
//   void wait_frame(int n)                    waits until fewer than n presented frames are left to show
//   bool time_shown(double input)             (testing) the next present is timed; false: it can not be
//   void take_shown_times(std::vector<FrameShown>&)    (testing) the presents shown since the last call
//
// The environment, with the game's prefix:
//   <PREFIX>FRAME_QUEUE=0     no wait, as before; =<n> n frames whatever FrameQueue says
//   <PREFIX>LATENCY=1         a [latency] line every 10 s: from the input's read, and from the present, to the picture's showing
#include <rac/platform/frame_queue.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace rac::platform {

// A picture shown: the ms since its input was read, and since its present.
struct FrameShown {
    double input, present;
};

template <class Display>
class FrameWait {
public:
    explicit FrameWait(const std::string& prefix) {
        if (const char* e = std::getenv((prefix + "FRAME_QUEUE").c_str())) asked_ = std::max(std::atoi(e), 0);
        if (const char* e = std::getenv((prefix + "LATENCY").c_str())) latency_ = std::atoi(e) != 0;
    }
    static double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    // Before the loop takes its events and its input. `hz`, `period`: FrameQueue::limit's; `width`, `height`: the window's, in pixels.
    void before_input(bool vsync, double hz, double period, int width, int height) {
        if (!vsync || asked_ == 0 || !Display::limits_queue()) {
            queued_ = 0;
            return;
        }
        if (queued_ == 0 || hz != hz_ || width != width_ || height != height_) queue_.reset();
        hz_ = hz, width_ = width, height_ = height;
        const int n = asked_ > 0 ? asked_ : queue_.limit(now(), hz, period);
        if (n != queued_) std::fprintf(stderr, "[pace] at most %d of the window's frames wait to be shown\n", n);
        queued_ = n;
        Display::wait_frame(n);
    }
    // Just before a present: when the input its picture was made with was read (now()'s clock; 0: not known, not timed).
    void before_present(double input) {
        if (latency_ && input > 0.0) told_ = Display::time_shown(input);
    }
    void after_present() {
        if (!latency_) return;
        shown_.clear();
        Display::take_shown_times(shown_);
        const double t = now();
        if (queued_ != reported_ || start_ == 0.0) {  // (each line of one limit only)
            reported_ = queued_;
            input_.clear(), present_.clear();
            start_ = t;
        }
        for (const FrameShown& s : shown_) input_.push_back(s.input), present_.push_back(s.present);
        if (t - start_ < 10000.0) return;
        if (input_.empty()) {
            std::fprintf(stderr, told_ ? "[latency] no picture was shown\n" : "[latency] not measured: the driver does not say when a picture is shown\n");
        } else {
            std::sort(input_.begin(), input_.end());
            std::sort(present_.begin(), present_.end());
            const auto at = [](const std::vector<double>& v, std::size_t pc) { return v[(v.size() - 1) * pc / 100]; };
            std::fprintf(stderr, "[latency] %s: from the input read to its picture shown median %.1f ms, p5 %.1f, p95 %.1f; from the present median %.1f, p5 %.1f, p95 %.1f; %.1f pictures a second\n",
                         queued_ > 0 ? ("at most " + std::to_string(queued_) + " frames in the queue").c_str() : "no limit to the queue", at(input_, 50), at(input_, 5),
                         at(input_, 95), at(present_, 50), at(present_, 5), at(present_, 95), static_cast<double>(input_.size()) * 1000.0 / (t - start_));
        }
        input_.clear(), present_.clear();
        start_ = t;
    }
    int queued() const { return queued_; }  // (the limit in use; 0: none)

private:
    FrameQueue queue_;
    int asked_ = -1, queued_ = 0, reported_ = 0, width_ = 0, height_ = 0;
    double hz_ = 0.0, start_ = 0.0;
    bool latency_ = false, told_ = false;
    std::vector<FrameShown> shown_;
    std::vector<double> input_, present_;  // (of the line being gathered)
};

}  // namespace rac::platform
