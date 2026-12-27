#pragma once
// rac/vk/frame_wait_display.h: rac::vk's window for rac::platform::FrameWait (rac/platform/frame_wait.h).
#include <rac/platform/frame_wait.h>
#include <rac/vk/vk_context.h>

namespace rac::vk {

struct FrameWaitDisplay {
    static bool limits_queue() { return is_active() && rac::vk::limits_queue(); }
    static void wait_frame(int n) { rac::vk::wait_frame(n); }
    static bool time_shown(double input) { return rac::vk::time_shown(input); }
    static void take_shown_times(std::vector<platform::FrameShown>& out) { rac::vk::take_shown_times(out); }
};

}  // namespace rac::vk
