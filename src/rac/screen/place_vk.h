#pragma once
// rac/screen/place_vk.h - the picture on the screen, once drawn, put in a part of it: the game's beside the players' tiles
// (rac/ui/game_chat.h), on rac::vk (Vulkan, Direct3D 12, Metal). What is drawn before it gets smaller, what is drawn after it has the
// room left. The game itself is drawn as large as ever: nothing of it knows. Header-only.
//
//   VkPlace place;     place.put(vk::main_color_image(), x, y, w, h, to_x, to_y, to_w, to_h);   // in a frame, rows from the bottom
#include <rac/vk/vk_context.h>

#include <cstdint>

namespace rac::screen {

class VkPlace {
public:
    // the part of `image` at (x, y), w x h, to (tx, ty), tw x th of it, never larger; the rest of the image in `r`, `g`, `b`. Two
    // blits, and only while something is beside the game. The image is left as rac::vk draws on it. false: nothing was done
    bool put(vk::GpuImage& image, int x, int y, int w, int h, int tx, int ty, int tw, int th, float r = 0, float g = 0, float b = 0) {
        if (!vk::is_active() || image.image == VK_NULL_HANDLE || w < 1 || h < 1 || tw < 1 || th < 1 || tw > w || th > h) return false;
        if (tx < 0 || ty < 0 || tx + tw > static_cast<int>(image.width) || ty + th > static_cast<int>(image.height)) return false;
        // (as large as the source, so that a strip sliding in does not make another each frame)
        if (kept_.image == VK_NULL_HANDLE || kept_.width != static_cast<uint32_t>(w) || kept_.height != static_cast<uint32_t>(h) || kept_.format != image.format) {
            vk::destroy_image(kept_);
            kept_ = {};
            if (!vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), image.format,
                                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, kept_))
                return false;
        }
        vk::blit_image(image, x, y, x + w, y + h, kept_, 0, 0, tw, th, VK_FILTER_LINEAR, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vk::end_rendering();
        vk::transition_image(vk::cmd(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkClearColorValue rest{{r, g, b, 1}};
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(vk::cmd(), image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &rest, 1, &all);
        // (a clear and a copy are both transfers: the layout alone, unchanged, would not keep them in order)
        VkMemoryBarrier after{};
        after.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        after.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, after.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(vk::cmd(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &after, 0, nullptr, 0, nullptr);
        vk::blit_image(kept_, 0, 0, tw, th, image, tx, ty, tx + tw, ty + th, VK_FILTER_NEAREST, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        return true;
    }
    void free() { vk::destroy_image(kept_), kept_ = {}; }  // before the device goes

private:
    vk::GpuImage kept_;
};

}  // namespace rac::screen
