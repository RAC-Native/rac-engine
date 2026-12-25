// A depth image blitted by vk::blit_image and by the draw that takes its place where the device cannot blit the format (AMD with Mesa, a
// depth with a stencil: vk_context.cpp draw_depth): the same texels wherever both exist, the texels worked out here everywhere.
//   depth_blit_test forced    <PREFIX>VK_DEPTH_DRAW=1 against the device's own blit
//   depth_blit_test missing   the device says it cannot blit a depth: no blit of one is recorded, and a scaled scene's depth is on the window
#include <rac/vk/vk_context.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace vk = rac::vk;

namespace {
int g_bad = 0, g_depth_blits = 0;
bool g_can_blit = true;
PFN_vkCmdBlitImage g_blit;
PFN_vkGetPhysicalDeviceFormatProperties g_props;
PFN_vkCmdSetViewport g_set_viewport;
PFN_vkCmdSetScissor g_set_scissor;
VkViewport g_viewport{};  // the last ones recorded
VkRect2D g_scissor{};

void check(bool ok, const std::string& what) {
    if (!ok) ++g_bad, std::printf("BAD: %s\n", what.c_str());
}
VKAPI_ATTR void VKAPI_CALL blit(VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n, const VkImageBlit* r, VkFilter f) {
    if ((r[0].dstSubresource.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) != 0) ++g_depth_blits;
    g_blit(cb, s, sl, d, dl, n, r, f);
}
VKAPI_ATTR void VKAPI_CALL props(VkPhysicalDevice pd, VkFormat f, VkFormatProperties* p) {
    g_props(pd, f, p);
    if (f == VK_FORMAT_D32_SFLOAT_S8_UINT || f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT) p->optimalTilingFeatures &= ~VK_FORMAT_FEATURE_BLIT_DST_BIT;
}
VKAPI_ATTR void VKAPI_CALL viewport(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkViewport* v) {
    g_viewport = v[0];
    g_set_viewport(cb, first, n, v);
}
VKAPI_ATTR void VKAPI_CALL scissor(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkRect2D* r) {
    g_scissor = r[0];
    g_set_scissor(cb, first, n, r);
}
void draw_only(bool on) {
#if defined(_WIN32)
    _putenv_s("RAC9_VK_DEPTH_DRAW", on ? "1" : "0");
#else
    setenv("RAC9_VK_DEPTH_DRAW", on ? "1" : "0", 1);
#endif
}

bool has_stencil(VkFormat f) { return f != VK_FORMAT_D32_SFLOAT; }
VkImageAspectFlags aspects(VkFormat f) { return VK_IMAGE_ASPECT_DEPTH_BIT | (has_stencil(f) ? static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_STENCIL_BIT) : 0u); }
void make(vk::GpuImage& im, VkFormat f, int w, int h) {
    check(vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), f,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           aspects(f), im),
          "a depth image");
}
// every depth texel its own (or `flat`), the stencil 1 .. 251
uint32_t depth_bits(VkFormat f, float v) {
    uint32_t b;
    if (f == VK_FORMAT_D24_UNORM_S8_UINT) return static_cast<uint32_t>(v * 16777215.0f);
    std::memcpy(&b, &v, 4);
    return b;
}
void fill(vk::GpuImage& im, float flat = -1.0f) {
    const uint32_t n = im.width * im.height;
    vk::GpuBuffer b;
    check(vk::create_buffer(n * 5, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, b, true), "a buffer");
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t d = depth_bits(im.format, flat >= 0.0f ? flat : static_cast<float>(i + 1) / static_cast<float>(n + 1));
        std::memcpy(static_cast<uint8_t*>(b.mapped) + i * 4, &d, 4);
        static_cast<uint8_t*>(b.mapped)[n * 4 + i] = static_cast<uint8_t>(1 + i % 251);
    }
    vk::submit_immediate([&](VkCommandBuffer cb) {
        vk::transition_image(cb, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy c[2]{};
        c[0].imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        c[0].imageExtent = c[1].imageExtent = {im.width, im.height, 1};
        c[1].bufferOffset = n * 4;
        c[1].imageSubresource = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1};
        vkCmdCopyBufferToImage(cb, b.buffer, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, has_stencil(im.format) ? 2 : 1, c);
        vk::transition_image(cb, im, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    });
    vk::destroy_buffer_now(b);
}
std::vector<uint32_t> depths(vk::GpuImage& im) {
    std::vector<uint32_t> v(im.width * im.height);
    vk::read_image_region(im, VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, static_cast<int>(im.width), static_cast<int>(im.height), 4, v.data());
    if (im.format == VK_FORMAT_D24_UNORM_S8_UINT)
        for (uint32_t& d : v) d &= 0xffffff;
    return v;
}
std::vector<uint8_t> stencils(vk::GpuImage& im) {
    std::vector<uint8_t> v(im.width * im.height);
    if (has_stencil(im.format)) vk::read_image_region(im, VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, static_cast<int>(im.width), static_cast<int>(im.height), 1, v.data());
    return v;
}

struct Case {
    const char* name;
    int sw, sh, dw, dh;
    int s[4], d[4];  // x0 y0 x1 y1
};
const Case kCases[] = {
    {"half to whole", 40, 30, 80, 60, {0, 0, 40, 30}, {0, 0, 80, 60}},
    {"75%", 60, 45, 80, 60, {0, 0, 60, 45}, {0, 0, 80, 60}},
    {"67%", 54, 40, 80, 60, {0, 0, 54, 40}, {0, 0, 80, 60}},
    {"150%", 120, 90, 80, 60, {0, 0, 120, 90}, {0, 0, 80, 60}},
    {"twice", 160, 120, 80, 60, {0, 0, 160, 120}, {0, 0, 80, 60}},
    {"the same size", 80, 60, 80, 60, {0, 0, 80, 60}, {0, 0, 80, 60}},
    {"a part to a part", 80, 60, 80, 60, {11, 7, 50, 40}, {20, 10, 77, 31}},
    {"upside down", 50, 40, 80, 60, {0, 40, 50, 0}, {0, 0, 80, 60}},
    {"mirrored, the destination's way", 50, 40, 80, 60, {5, 0, 50, 40}, {80, 0, 0, 60}},
    {"upside down, the destination's way", 50, 40, 80, 60, {0, 3, 50, 40}, {0, 60, 80, 0}},
    {"both ways, to a part", 50, 40, 80, 60, {0, 3, 50, 40}, {71, 50, 9, 4}},
};
// the texel under the centre of pixel i of `d0` .. `d1`, as the blit defines it; `edge`: the centre is on the edge of that texel and the one
// before it, and a device's blit takes either (lavapipe's does both, by its floats' rounding)
int under(int i, int d0, int d1, int s0, int s1, bool& edge) {
    long long n = d1 - d0, a = (2LL * (i - d0) + 1) * (s1 - s0) + 2LL * n * s0;
    if (n < 0) n = -n, a = -a;
    edge = a % (2 * n) == 0;
    return static_cast<int>(a / (2 * n));
}
// (24 bits: a read, a draw or a blit may round the last one)
bool same(VkFormat f, uint32_t a, uint32_t b) { return a == b || (f == VK_FORMAT_D24_UNORM_S8_UINT && (a - b == 1 || b - a == 1)); }

void compare(VkFormat f, const char* fname, bool in_frame, bool blit_too) {
    for (const Case& c : kCases) {
        const std::string name = std::string(fname) + (in_frame ? ", in a frame, " : ", between frames, ") + c.name;
        vk::GpuImage src, dst[2];
        make(src, f, c.sw, c.sh);
        fill(src);
        const std::vector<uint32_t> from = depths(src);
        for (int k = 0; k < (blit_too ? 2 : 1); ++k) {
            make(dst[k], f, c.dw, c.dh);
            fill(dst[k], 0.25f);
            const std::vector<uint8_t> before = stencils(dst[k]);
            draw_only(k == 0 && g_can_blit);
            const int blits = g_depth_blits;
            if (in_frame) vk::begin_frame(64, 48, 0, 0, 0);
            vk::blit_image(src, c.s[0], c.s[1], c.s[2], c.s[3], dst[k], c.d[0], c.d[1], c.d[2], c.d[3], VK_FILTER_NEAREST, aspects(f), VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
            if (in_frame) vk::end_frame(), vk::wait_idle();
            check(g_depth_blits == blits + k, name + (k == 0 ? ": drawn, not blitted" : ": blitted"));
            check(src.layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL && dst[k].layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, name + ": the layouts");
            if (k == 0) check(stencils(dst[0]) == before, name + ": the stencil as it was");
        }
        const std::vector<uint32_t> got = depths(dst[0]), blitted = blit_too ? depths(dst[1]) : got;
        int wrong = 0, differ = 0;
        for (int y = 0; y < c.dh; ++y)
            for (int x = 0; x < c.dw; ++x) {
                const size_t at = static_cast<size_t>(y * c.dw + x);
                const bool in = x >= std::min(c.d[0], c.d[2]) && x < std::max(c.d[0], c.d[2]) && y >= std::min(c.d[1], c.d[3]) && y < std::max(c.d[1], c.d[3]);
                if (!in) {
                    wrong += !same(f, got[at], depth_bits(f, 0.25f)), differ += !same(f, blitted[at], got[at]);
                    continue;
                }
                bool ex, ey, ok = false;
                const int u = under(x, c.d[0], c.d[2], c.s[0], c.s[2], ex), v = under(y, c.d[1], c.d[3], c.s[1], c.s[3], ey);
                wrong += !same(f, got[at], from[static_cast<size_t>(v * c.sw + u)]);
                for (int j = 0; j <= (ey ? 1 : 0); ++j)
                    for (int i = 0; i <= (ex ? 1 : 0); ++i) ok = ok || same(f, blitted[at], from[static_cast<size_t>((v - j) * c.sw + u - i)]);
                differ += !ok;
            }
        check(wrong == 0, name + ": the draw's texels (" + std::to_string(wrong) + " wrong)");
        check(differ == 0, name + ": the blit's texels (" + std::to_string(differ) + " differ)");
        vk::destroy_image(src);
        for (vk::GpuImage& d : dst) vk::destroy_image(d);
    }
}

// the render scale: the scene's depth in the scaled buffer, then the window's as the effects are tested against it
void scaled_scene(int bw, int bh) {
    for (int k = 0; k < 3; ++k) {  // (a slot's descriptor pool come round again)
        vk::begin_frame(64, 48, 0, 0, 0);
        vk::scaled_scene_begin(64, 48, bw, bh);
        vk::clear_attachments(false, nullptr, true, 0.375f);
        vk::scaled_scene_end(64, 48);
        vk::ensure_rendering();
        vk::end_frame();
    }
    int wrong = 0;
    for (const uint32_t d : depths(vk::main_depth_image())) wrong += !same(vk::main_depth_image().format, d, depth_bits(vk::main_depth_image().format, 0.375f));
    check(wrong == 0, "a scene at " + std::to_string(bw) + "x" + std::to_string(bh) + ": its depth on the window (" + std::to_string(wrong) + " wrong)");
}

// a depth drawn in the middle of a pass: the pass goes on with its own viewport and scissor, not the draw's
void bound_again() {
    vk::GpuImage src, dst;
    make(src, vk::main_depth_image().format, 40, 30);
    make(dst, vk::main_depth_image().format, 80, 60);
    fill(src);
    fill(dst, 0.25f);
    const auto own = [] {
        return g_viewport.x == 3.0f && g_viewport.y == 5.0f && g_viewport.width == 41.0f && g_viewport.height == 29.0f && g_scissor.offset.x == 7 && g_scissor.offset.y == 9 &&
               g_scissor.extent.width == 23 && g_scissor.extent.height == 17;
    };
    vk::begin_frame(64, 48, 0, 0, 0);
    vk::ensure_rendering();
    vk::set_viewport(3, 5, 41, 29);
    vk::set_scissor(true, 7, 9, 23, 17);
    check(own(), "a pass: its viewport and scissor");
    vk::blit_image(src, 0, 0, 40, 30, dst, 0, 0, 80, 60, VK_FILTER_NEAREST, aspects(src.format), VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    check(g_viewport.width == 80.0f && g_scissor.extent.width == 80, "a depth drawn in a pass: with the draw's viewport and scissor");
    vk::ensure_rendering();
    vk::set_viewport(3, 5, 41, 29);  // (as a drawer does, which finds them set)
    vk::set_scissor(true, 7, 9, 23, 17);
    check(own(), "the pass after a depth drawn: its viewport and scissor again");
    vk::set_scissor(false);
    vk::end_frame();
    vk::wait_idle();
    vk::destroy_image(src);
    vk::destroy_image(dst);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    g_can_blit = std::strcmp(argv[1], "forced") == 0;
    vk::WindowSystem ws;
    ws.is_wayland = [] { return false; };
    vk::set_window_system(ws);
    draw_only(false);
    if (!vk::init(nullptr, true, true)) {
        std::printf("no Vulkan device here: %s\n", vk::init_failure_text().c_str());
        return 77;
    }
    g_blit = vkCmdBlitImage, vkCmdBlitImage = blit;
    g_props = vkGetPhysicalDeviceFormatProperties;
    if (!g_can_blit) vkGetPhysicalDeviceFormatProperties = props;
    g_set_viewport = vkCmdSetViewport, vkCmdSetViewport = viewport;
    g_set_scissor = vkCmdSetScissor, vkCmdSetScissor = scissor;

    const struct {
        VkFormat f;
        const char* name;
    } formats[] = {{VK_FORMAT_D32_SFLOAT_S8_UINT, "D32S8"}, {VK_FORMAT_D24_UNORM_S8_UINT, "D24S8"}, {VK_FORMAT_D32_SFLOAT, "D32"}};
    for (const auto& f : formats) {
        VkFormatProperties p{};
        g_props(vk::physical_device(), f.f, &p);
        const VkFormatFeatureFlags has = p.optimalTilingFeatures, need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        const VkFormatFeatureFlags both = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
        std::printf("%s: %s%s\n", f.name, (has & need) == need ? "tested" : "not this device's", (has & both) == both ? "" : ", no blit here");
        if ((has & need) != need) continue;
        compare(f.f, f.name, true, g_can_blit && (has & both) == both);
        compare(f.f, f.name, false, g_can_blit && (has & both) == both);
    }
    draw_only(g_can_blit);
    const int blits = g_depth_blits;
    scaled_scene(32, 24);
    scaled_scene(96, 72);
    bound_again();
    check(g_depth_blits == blits, "the scaled scene's depth drawn, not blitted");
    if (g_can_blit) {
        draw_only(false);
        scaled_scene(48, 36);  // (as the device can)
    }
    vk::shutdown();
    std::printf("depth_blit %s: %s\n", argv[1], g_bad == 0 ? "ok" : "BAD");
    return g_bad == 0 ? 0 : 1;
}
