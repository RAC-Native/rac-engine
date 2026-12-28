// rac/screen/grab_vk.h on a real rac::vk device, no window: a picture drawn anew each frame is read back whole, the right way up,
// each one the frame that was asked for, at the size asked for; nothing waits (at most three are on their way) and the validation layer has nothing to say.
#include <rac/screen/grab_vk.h>
#include <rac/screen/place_vk.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace vk = rac::vk;

int main() {
    if (!vk::init(nullptr, false, true)) return std::fprintf(stderr, "no device: %s\n", vk::init_failure_text().c_str()), 77;
    rac::screen::VkGrab grab, all;
    rac::screen::VkPlace place;
    int placed = 0;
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
                if (grab.take(vk::main_color_image(), 40, 40, w - 80, h - 80, n % 2 ? 960 : 0, n % 2 ? 544 : 0)) asked.push_back(red);
                else ++refused;
            }
            grab.read([&](const uint8_t* px, int gw, int gh, int stride, bool bgra) {
                ++given;
                const int want = asked.front();
                asked.erase(asked.begin());
                const auto at = [&](int x, int y, int k) { return px[static_cast<ptrdiff_t>(y) * stride + x * 4 + (bgra && k != 1 ? 2 - k : k)]; };
                const bool ok = (gw == 960 && gh == 544) == ((want - 10) / 10 % 2 != 0) && gh >= 380 && gh < 800 && std::abs(at(4, 4, 0) - want) <= 1 && at(4, 4, 2) == 0 && at(gw - 4, 4, 2) == 255 && at(4, gh - 4, 2) == 255 &&
                                at(gw / 2 - 8, gh / 2 - 8, 2) == 0 && at(gw / 2 + 8, gh / 2 + 8, 0) == 0;
                if (!ok) std::fprintf(stderr, "%dx%d -> %dx%d: red %d, wanted %d\n", w, h, gw, gh, at(4, 4, 0), want), ++failures;
            });
            // the same picture at three quarters, 60 from the left and 100 from the bottom, what is around it green
            const int tw = w * 3 / 4, th = h * 3 / 4;
            if (!place.put(vk::main_color_image(), 0, 0, w, h, 60, 100, tw, th, 0, 1, 0)) ++failures;
            all.take(vk::main_color_image(), 0, 0, w, h, w, h);
            all.read([&](const uint8_t* px, int gw, int, int stride, bool bgra) {
                ++placed;
                const auto is = [&](int x, int y, int r, int g, int b) {
                    const uint8_t* q = px + static_cast<ptrdiff_t>(y) * stride + x * 4;
                    if (q[1] == g && q[bgra ? 2 : 0] == r && q[bgra ? 0 : 2] == b) return;
                    std::fprintf(stderr, "placed %d: (%d, %d) is %d %d %d\n", gw, x, y, q[0], q[1], q[2]), ++failures;
                };
                is(58, 200, 0, 255, 0), is(200, 98, 0, 255, 0), is(62 + tw, 200, 0, 255, 0), is(200, 102 + th, 0, 255, 0);
                is(62, 98 + th, 0, 0, 255), is(58 + tw, 102, 0, 0, 255), is(58 + tw, 98 + th, 0, 0, 255);
                const uint8_t* red = px + static_cast<ptrdiff_t>(102) * stride + 62 * 4;
                if (red[1] != 0 || red[bgra ? 2 : 0] < 10 || red[bgra ? 0 : 2] != 0) std::fprintf(stderr, "placed: no red\n"), ++failures;
            });
            vk::end_frame();
        }
        vk::wait_idle();
        all.free();
        if (w == 1280) grab.free(), place.free(), asked.clear();  // (and used again)
    }
    vk::wait_idle();
    grab.free(), all.free(), place.free();
    vk::shutdown();
    std::printf("screen_grab vk: %d given, %d refused, %d placed, %d failure(s)\n", given, refused, placed, failures);
    return failures != 0 || given < 40 || placed < 40 || refused != 0;
}
