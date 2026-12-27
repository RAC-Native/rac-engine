#pragma once
// rac/screen/grab_vk.h - the picture on the screen read back for a screen share (docs/screen-share.md), on rac::vk: Vulkan, and
// Direct3D 12 and Metal behind the same calls. Header-only: a game without rac::vk never sees it.
//
// The GPU halves the picture until it is near the size asked for (ScreenFeed::size), makes it that size and copies it into a buffer of
// the CPU's; the frame that reads it is two later, when it is there: nothing ever waits. A few blits of a picture a few times a second: it costs the frames it is
// asked for a small part of a millisecond, and the others nothing.
//
//   VkGrab grab;                                             // in a frame, on the thread that records it:
//   if (screens->size(w, h, tw, th) && grab.free_slot() && screens->claim(now)) grab.take(vk::main_color_image(), x, y, w, h, tw, th);
//   grab.read([&](const uint8_t* px, int w, int h, int stride, bool bgra) { screens->give(px, w, h, stride, now, bgra, true); });
#include <rac/vk/vk_context.h>

#include <cstdint>

namespace rac::screen {

inline constexpr int kGrabHeight = 400;  // where no size is asked for, it is halved while that leaves at least this much

class VkGrab {
public:
    // the part of `src` at (x, y), w x h, as the image has it (rac::vk's main picture: the first row the bottom one). false: the last
    // ones are still on their way
    bool take(vk::GpuImage& src, int x, int y, int w, int h, int to_w = 0, int to_h = 0) {
        if (!vk::is_active() || src.image == VK_NULL_HANDLE || w < 16 || h < 16) return false;
        Slot& s = slots_[next_];
        if (s.waiting) return false;
        vk::GpuImage* from = &src;
        int steps = 0;
        // (the first step takes the part out, at half its size, or at the last one)
        int tw = w, th = h;
        const int least = to_h > 0 ? to_h : kGrabHeight;
        const auto more = [&] { return th / 2 >= least || (to_h > 0 && (tw != to_w || th != to_h)); };
        do {
            if (th / 2 >= least && steps + 1 < kMostSteps) tw /= 2, th /= 2;
            else if (to_h > 0) tw = to_w, th = to_h;
            vk::GpuImage& to = small_[steps];
            if (to.image == VK_NULL_HANDLE || to.width != static_cast<uint32_t>(tw) || to.height != static_cast<uint32_t>(th) || to.format != src.format) {
                vk::destroy_image(to);
                if (!vk::create_image(static_cast<uint32_t>(tw), static_cast<uint32_t>(th), src.format,
                                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, to))
                    return false;
            }
            const int fx = steps == 0 ? x : 0, fy = steps == 0 ? y : 0;
            const int fw = steps == 0 ? w : static_cast<int>(from->width), fh = steps == 0 ? h : static_cast<int>(from->height);
            vk::blit_image(*from, fx, fy, fx + fw, fy + fh, to, 0, 0, tw, th, VK_FILTER_LINEAR, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            from = &to;
            ++steps;
        } while (more() && steps < kMostSteps);
        const VkDeviceSize bytes = static_cast<VkDeviceSize>(tw) * static_cast<VkDeviceSize>(th) * 4;
        if (s.buffer.buffer == VK_NULL_HANDLE || s.buffer.size < bytes) {
            if (!vk::create_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vk::readback_memory_flags(), s.buffer, true)) return false;
        }
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {static_cast<uint32_t>(tw), static_cast<uint32_t>(th), 1};
        vkCmdCopyImageToBuffer(vk::cmd(), from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.buffer.buffer, 1, &copy);
        s.w = tw, s.h = th;
        s.bgra = src.format == VK_FORMAT_B8G8R8A8_UNORM || src.format == VK_FORMAT_B8G8R8A8_SRGB;
        s.frame = vk::frame_number();
        s.waiting = true;
        next_ = (next_ + 1) % kSlots;
        return true;
    }

    bool free_slot() const { return !slots_[next_].waiting; }  // take() has room for another

    // the oldest picture taken, once the GPU is past the frame that took it: in a frame too (its start waited for that one)
    template <class Give>
    bool read(Give&& give) {
        for (int i = 0; i < kSlots; ++i) {
            Slot& s = slots_[(next_ + i) % kSlots];
            if (!s.waiting) continue;
            if (vk::frame_number() < s.frame + vk::kFramesInFlight) return false;
            s.waiting = false;
            if (s.buffer.mapped == nullptr) return false;
            give(static_cast<const uint8_t*>(s.buffer.mapped), s.w, s.h, s.w * 4, s.bgra);
            return true;
        }
        return false;
    }

    // before the device goes, or when nothing is shared for good
    void free() {
        for (vk::GpuImage& i : small_) vk::destroy_image(i), i = {};
        for (Slot& s : slots_) vk::destroy_buffer(s.buffer), s = {};
        next_ = 0;
    }

private:
    static constexpr int kSlots = 3, kMostSteps = 5;
    struct Slot {
        vk::GpuBuffer buffer;
        int w = 0, h = 0;
        bool bgra = false, waiting = false;
        uint64_t frame = 0;
    };
    vk::GpuImage small_[kMostSteps];
    Slot slots_[kSlots];
    int next_ = 0;
};

}  // namespace rac::screen
