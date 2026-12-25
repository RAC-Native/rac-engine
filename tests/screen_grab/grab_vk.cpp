// rac/screen/grab_vk.h on a real rac::vk device, no window: a picture drawn anew each frame is read back whole, the right way up,
// each one the frame that was asked for; nothing waits (at most three are on their way) and the validation layer has nothing to say.
#include <rac/screen/grab_vk.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace vk = rac::vk;

int main() {
    if (!vk::init(nullptr, false, true)) return std::fprintf(stderr, "no device: %s\n", vk::init_failure_text().c_str()), 77;
    rac::screen::VkGrab grab;
    int failures = 0, given = 0, refused = 0;
    std::vector<int> asked;
    for (const auto& [w, h] : {std::pair{1920, 1080}, {1280, 720}, {3440, 1440}}) {
        for (int n = 0; n < 24; ++n) {
            // the lower left quarter red by the frame's number, the rest blue: the grab leaves a border of 40 out
            vk::begin_frame(w, h, 0, 0, 1);
            const int red = 10 + n * 10;
            vk::set_scissor(true, 0, 0, w / 2, h / 2);
            const float c[4] = {static_cast<float>(red) / 255, 0, 0, 1};
            VkClearAttachment a{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
            for (int i = 0; i < 4; ++i) a.clearValue.color.float32[i] = c[i];
            VkClearRect r{{{0, 0}, {static_cast<uint32_t>(w / 2), static_cast<uint32_t>(h / 2)}}, 0, 1};
            vk::ensure_rendering();
            vkCmdClearAttachments(vk::cmd(), 1, &a, 1, &r);
            if (n % 5 != 4) {
                if (grab.take(vk::main_color_image(), 40, 40, w - 80, h - 80)) asked.push_back(red);
                else ++refused;
            }
            grab.read([&](const uint8_t* px, int gw, int gh, int stride, bool bgra) {
                ++given;
                const int want = asked.front();
                asked.erase(asked.begin());
                const auto at = [&](int x, int y, int k) { return px[static_cast<ptrdiff_t>(y) * stride + x * 4 + (bgra && k != 1 ? 2 - k : k)]; };
                const bool ok = gh >= 380 && gh < 800 && std::abs(at(4, 4, 0) - want) <= 1 && at(4, 4, 2) == 0 && at(gw - 4, 4, 2) == 255 && at(4, gh - 4, 2) == 255 &&
                                at(gw / 2 - 8, gh / 2 - 8, 2) == 0 && at(gw / 2 + 8, gh / 2 + 8, 0) == 0;
                if (!ok) std::fprintf(stderr, "%dx%d -> %dx%d: red %d, wanted %d\n", w, h, gw, gh, at(4, 4, 0), want), ++failures;
            });
            vk::end_frame();
        }
        if (w == 1280) grab.free(), asked.clear();  // (and used again)
    }
    vk::wait_idle();
    grab.free();
    vk::shutdown();
    std::printf("screen_grab vk: %d given, %d refused, %d failure(s)\n", given, refused, failures);
    return failures != 0 || given < 40 || refused != 0;
}
