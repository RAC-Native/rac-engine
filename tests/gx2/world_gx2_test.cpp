// tests/gx2/world_gx2_test.cpp: rac/scene/world_renderer.h on the GX2 device (rac/gx2/gpu_gx2_device.h), a program of its own for a Wii U or Cemu:
// the made-up level of ../scene/made_level.h drawn into the TV's buffer and its pixels looked at where ../scene/world_render_test.cpp looks at the
// Vulkan device's; then what a layer of pixels, the things and the ground cost the GPU. build.sh makes it, its shaders in it.
//
// It reads and writes nothing on the console and goes back to the menu by itself. What it finds goes to the log (UDP, and Cemu's), each
// step said before it is taken: where the GPU stops, the last line says at what. The steps go from what asks the least of it on.
#include <rac/gx2/gpu_gx2_device.h>
#include <rac/scene/world_renderer.h>

#include "../scene/made_level.h"

#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/display.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <sys/iosupport.h>
#include <sysapp/launch.h>
#include <whb/gfx.h>
#include <whb/log.h>
#include <whb/log_cafe.h>
#include <whb/log_udp.h>
#include <whb/proc.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

extern "C" void GX2SampleBottomGPUCycle(uint64_t* result);
extern "C" unsigned long long __atomic_fetch_add_8(volatile void* p, unsigned long long by, int) {  // (devkitPPC has none; one thread here)
    auto* const v = static_cast<volatile unsigned long long*>(p);
    const unsigned long long was = *v;
    *v = was + by;
    return was;
}
#define BLOB(name) extern "C" const unsigned char blob_##name[], blob_##name##_end[]
BLOB(world_vert);
BLOB(world_frag);
BLOB(world_cutout_frag);
BLOB(world_fringe_frag);
BLOB(world_terrain_vert);
BLOB(world_stand_in_vert);
BLOB(world_still_vert);

using namespace rac::scene;
using namespace made;
namespace gpu = rac::gpu;

namespace {
int g_bad = 0, g_done = 0;
void say(const char* format, ...) __attribute__((format(printf, 1, 2)));
void say(const char* format, ...) {
    char line[400];
    va_list a;
    va_start(a, format);
    std::vsnprintf(line, sizeof line, format, a);
    va_end(a);
    WHBLogPrintf("probe: %s", line);
    OSSleepTicks(OSMillisecondsToTicks(4));  // (a datagram a line: not all at once)
}
void check(bool ok, const char* what) {
    say("%s: %s", what, ok ? "ok" : "FAILED");
    g_bad += !ok, ++g_done;
}
// stdout and stderr (the device's own words) into the log
ssize_t to_log(struct _reent*, void*, const char* p, size_t n) {
    static char line[300];
    static size_t at = 0;
    for (size_t i = 0; i < n; ++i) {
        if (p[i] != '\n') line[at++] = p[i];
        if (at != 0 && (p[i] == '\n' || at == sizeof line - 1)) line[at] = 0, at = 0, say("%s", line);
    }
    return static_cast<ssize_t>(n);
}

struct alignas(64) Cycles {
    uint64_t v;
    uint8_t pad[56];
};
Cycles* g_cycles = nullptr;

// The state the device leaves put back to what the menus and the clears expect (as a game's own Gx2Target::after)
void after(void*) {
    constexpr auto kNone = static_cast<GX2ChannelMask>(0);
    const GX2ColorBuffer* cb = WHBGfxGetTVColourBuffer();
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA, kNone, kNone, kNone, kNone, kNone, kNone, kNone);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    GX2SetViewport(0.0f, 0.0f, static_cast<float>(cb->surface.width), static_cast<float>(cb->surface.height), 0.0f, 1.0f);
    GX2SetScissor(0, 0, cb->surface.width, cb->surface.height);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
}

struct Screen {
    uint32_t w, h;
    GX2Surface lin{};         // the picture, copied
    GX2ColorBuffer direct{};  // the same memory drawn into itself,
    bool emulated = false;    // where a copy does not come back to the CPU (Cemu, which only gives back what was drawn into rows)
    Screen() {
        const GX2ColorBuffer* cb = WHBGfxGetTVColourBuffer();
        w = cb->surface.width, h = cb->surface.height;
        lin = cb->surface;
        lin.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED, lin.aa = GX2_AA_MODE1X, lin.mipLevels = 1, lin.mipmaps = nullptr, lin.mipmapSize = 0, lin.swizzle = 0;
        GX2CalcSurfaceSizeAndAlignment(&lin);
        lin.image = MEMAllocFromDefaultHeapEx(lin.imageSize, static_cast<int>(lin.alignment));
        if (lin.image != nullptr) std::memset(lin.image, 0, lin.imageSize), DCFlushRange(lin.image, lin.imageSize);
        direct = *cb, direct.surface = lin;
        GX2InitColorBufferRegs(&direct);
    }
    const GX2ColorBuffer* target() const { return emulated ? &direct : WHBGfxGetTVColourBuffer(); }
    uint32_t at(uint32_t x, uint32_t y) const {  // (R in the low byte)
        const uint8_t* p = static_cast<const uint8_t*>(lin.image) + (static_cast<size_t>(y) * lin.pitch + x) * 4;
        return p[0] | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
    }
    std::vector<uint32_t> picture() const {
        std::vector<uint32_t> out(static_cast<size_t>(w) * h);
        for (uint32_t y = 0; y < h; ++y) std::memcpy(&out[static_cast<size_t>(y) * w], static_cast<const uint8_t*>(lin.image) + static_cast<size_t>(y) * lin.pitch * 4, 4 * static_cast<size_t>(w));
        return out;
    }
    // (of a picture that is not what it should be) the box all that is not black is in
    void say_box() const {
        uint32_t x0 = w, y0 = h, x1 = 0, y1 = 0, n = 0, any = 0;
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x)
                if (const uint32_t c = at(x, y); (c & 0xffffffu) != 0) x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y), ++n, any = c;
        if (n == 0) say("  nothing drawn");
        else say("  drawn: %u pixels in %u,%u .. %u,%u, the last one %u %u %u", static_cast<unsigned>(n), static_cast<unsigned>(x0), static_cast<unsigned>(y0), static_cast<unsigned>(x1), static_cast<unsigned>(y1),
                 static_cast<unsigned>(any & 255), static_cast<unsigned>(any >> 8 & 255), static_cast<unsigned>(any >> 16 & 255));
    }
    // The pixel where the view sees `p` (the picture upright: its first row the highest)
    uint32_t at_point(const View& v, Vec3 p) const {
        const Vec3 d{p.x - v.eye.x, p.y - v.eye.y, p.z - v.eye.z};
        const auto dot = [&](const Vec3& a) { return a.x * d.x + a.y * d.y + a.z * d.z; };
        const float z = dot(v.forward), x = dot(v.right) / (z * v.tan_x), y = -dot(v.up) / (z * v.tan_y);
        const auto px = static_cast<int>(std::floor((x * 0.5f + 0.5f) * static_cast<float>(w))), py = static_cast<int>(std::floor((y * 0.5f + 0.5f) * static_cast<float>(h)));
        return px >= 0 && py >= 0 && px < static_cast<int>(w) && py < static_cast<int>(h) ? at(static_cast<uint32_t>(px), static_cast<uint32_t>(py)) : 0;
    }
};
bool is(uint32_t c, int r, int g, int b, int tol = 2) {
    const auto near = [&](uint32_t v, int want) { return std::abs(static_cast<int>(v & 255u) - want) <= tol; };
    return near(c, r) && near(c >> 8, g) && near(c >> 16, b);
}
void show(const char* what, uint32_t c) { say("  %s: %u %u %u", what, static_cast<unsigned>(c & 255), static_cast<unsigned>(c >> 8 & 255), static_cast<unsigned>(c >> 16 & 255)); }

// A frame of the console's: the TV's picture cleared, `ours`, the picture copied where it is asked for. The GPU's ms for `ours`
template <class F>
double shown(Screen& s, bool read, F&& ours, const float clear[3] = nullptr) {
    WHBGfxBeginRender();
    WHBGfxBeginRenderTV();
    const float none[3] = {};
    if (clear == nullptr) clear = none;
    WHBGfxClearColor(clear[0], clear[1], clear[2], 1);
    if (s.emulated) {
        GX2ClearColor(&s.direct, clear[0], clear[1], clear[2], 1);
        GX2SetContextState(WHBGfxGetTVContextState());
        GX2SetColorBuffer(&s.direct, GX2_RENDER_TARGET_0);
    }
    g_cycles[0].v = g_cycles[1].v = 0;
    DCFlushRange(g_cycles, 2 * sizeof(Cycles));
    GX2DrawDone();
    GX2SampleBottomGPUCycle(&g_cycles[0].v);
    ours();
    GX2SampleBottomGPUCycle(&g_cycles[1].v);
    GX2Surface& tv = WHBGfxGetTVColourBuffer()->surface;
    if (s.emulated) GX2CopySurface(&s.lin, 0, 0, &tv, 0, 0);  // (to be seen too)
    else if (read && s.lin.image != nullptr) GX2CopySurface(&tv, 0, 0, &s.lin, 0, 0);
    GX2SetContextState(WHBGfxGetTVContextState());
    GX2DrawDone();
    DCInvalidateRange(g_cycles, 2 * sizeof(Cycles));
    if (read && s.lin.image != nullptr) DCInvalidateRange(s.lin.image, s.lin.imageSize);
    WHBGfxFinishRenderTV();
    WHBGfxBeginRenderDRC();
    WHBGfxClearColor(0, 0, 0, 1);
    WHBGfxFinishRenderDRC();
    WHBGfxFinishRender();
    return static_cast<double>(g_cycles[1].v - g_cycles[0].v) / 27000.0;
}

struct Asks {  // of a frame, besides its view
    std::span<const Relit> relit;
    Wind wind;
    std::span<const Moved> moved;
    bool near_first = false, read = true;
};
struct Stage {
    Screen& s;
    gpu::Device& dev;
    int slot = 0;
    double ms = 0;  // the last frame's
    // The view's picture on the next slot, as the game's adapter asks for it
    void frame(WorldRenderer& r, const WorldLevel& level, const View& v, const Asks& a = {}) {
        static DrawList list;
        static std::vector<uint32_t> seen;
        cull_world(level, v, list);
        if (a.near_first) r.near_first(v, list);
        dev.wait_slot(slot);
        r.begin_frame(slot, a.relit, a.wind, a.moved);
        r.prepare(v, list, seen);
        ms = shown(s, a.read, [&] {
            const rac::gx2::Gx2Target target{s.target(), WHBGfxGetTVDepthBuffer(), after, nullptr};
            dev.begin_external(&target, slot, true);
            if (!dev.join_rendering(0, 0, 0)) return check(false, "join_rendering");
            dev.set_viewport(0, 0, static_cast<float>(s.w), static_cast<float>(s.h), 0, 1);
            dev.set_scissor({0, 0, s.w, s.h});
            if (!r.draw(v, list, {}, seen)) check(false, "draw");
            dev.leave_rendering();
            dev.end_external();
        });
        slot ^= 1;
    }
};

bool g_cemu = false;  // Gx2Tuning::cemu
constexpr gpu::ShaderId kStill = 40;  // (WorldRenderer::set_still)
std::unique_ptr<gpu::Device> device(const rac::gx2::Gx2Tuning& tuning) {
    using gpu::ShaderStage;
    static const gpu::ShaderBlob blobs[] = {
        {1 + kWorldVert, ShaderStage::Vertex, blob_world_vert, static_cast<uint64_t>(blob_world_vert_end - blob_world_vert)},
        {1 + kWorldFrag, ShaderStage::Fragment, blob_world_frag, static_cast<uint64_t>(blob_world_frag_end - blob_world_frag)},
        {1 + kWorldCutoutFrag, ShaderStage::Fragment, blob_world_cutout_frag, static_cast<uint64_t>(blob_world_cutout_frag_end - blob_world_cutout_frag)},
        {1 + kWorldFringeFrag, ShaderStage::Fragment, blob_world_fringe_frag, static_cast<uint64_t>(blob_world_fringe_frag_end - blob_world_fringe_frag)},
        {1 + kTerrainVert, ShaderStage::Vertex, blob_world_terrain_vert, static_cast<uint64_t>(blob_world_terrain_vert_end - blob_world_terrain_vert)},
        {1 + kStandInVert, ShaderStage::Vertex, blob_world_stand_in_vert, static_cast<uint64_t>(blob_world_stand_in_vert_end - blob_world_stand_in_vert)},
        {kStill, ShaderStage::Vertex, blob_world_still_vert, static_cast<uint64_t>(blob_world_still_vert_end - blob_world_still_vert)}};
    gpu::ShaderTable table;
    table.blobs = blobs, table.count = static_cast<uint32_t>(std::size(blobs));
    rac::gx2::Gx2Host host;
    host.restore = [](void*) { GX2SetContextState(WHBGfxGetTVContextState()); };
    host.tuning = tuning;
    host.tuning.cemu |= g_cemu;
    auto dev = rac::gx2::create_gpu_device(host);
    std::string error = "no device";
    if (dev == nullptr || !dev->init(table, 3, error)) return say("the device: %s", error.c_str()), nullptr;
    return dev;
}
// An array of layers with all their mips, `texel` (layer, x, y) their first ones'
template <class F>
gpu::Image* texture(gpu::Device& dev, uint32_t side, uint32_t layers, uint32_t mips, F&& texel) {
    std::vector<uint32_t> px;
    for (uint32_t l = 0; l < layers; ++l) {
        std::vector<uint32_t> at(static_cast<size_t>(side) * side);
        for (uint32_t y = 0; y < side; ++y)
            for (uint32_t x = 0; x < side; ++x) at[static_cast<size_t>(y) * side + x] = texel(l, x, y);
        for (uint32_t m = 0, n = side; m < mips; ++m, n /= 2) {
            px.insert(px.end(), at.begin(), at.end());
            std::vector<uint32_t> half(static_cast<size_t>(n / 2) * (n / 2));
            for (uint32_t y = 0; y < n / 2; ++y)
                for (uint32_t x = 0; x < n / 2; ++x) half[static_cast<size_t>(y) * (n / 2) + x] = at[static_cast<size_t>(2 * y) * n + 2 * x];
            at.swap(half);
        }
    }
    gpu::Image* im = dev.make_image(gpu::ImageKind::Texture, side, side, layers, mips);
    gpu::Buffer* staging = dev.make_buffer(gpu::BufferKind::Staging, 4 * px.size());
    if (im == nullptr || staging == nullptr) return nullptr;
    std::memcpy(staging->ptr, px.data(), 4 * px.size());
    WHBGfxBeginRender();  // (a context to come back to)
    WHBGfxBeginRenderTV();
    dev.begin_slot(2);
    uint64_t at = 0;
    for (uint32_t l = 0; l < layers; ++l)
        for (uint32_t m = 0; m < mips; ++m) dev.upload_image(im, l, m, staging, at), at += uint64_t{4} * (side >> m) * (side >> m);
    dev.sample(im);
    dev.submit_slot(2);
    dev.wait_slot(2);
    WHBGfxFinishRenderTV();
    WHBGfxFinishRender();
    dev.destroy(staging);
    return im;
}
gpu::Image* two_layers(gpu::Device& dev) {
    return texture(dev, 2, 2, 1, [](uint32_t l, uint32_t x, uint32_t) { return l == 1 && x == 1 ? 0x800000ffu : ~0u; });
}
WorldMeshes meshes(const Made& L, std::span<const Texture> tex) { return {L.vertices, L.terrain, L.indices, L.ranges, L.meshes, tex, L.stand_ins, L.colours}; }

View straight(const Screen& s) {  // z -w .. w between 0.1 and 1000, the rows from the bottom up: what the game asks of this device
    View v;
    v.tan_y = 0.6f, v.tan_x = 0.6f * static_cast<float>(s.w) / static_cast<float>(s.h);
    v.depth = {false, 1000.1f / 999.9f, -200.0f / 999.9f}, v.rows_up = true;
    return v;
}

// One square in the middle: is it drawn?
bool draws(Screen& s, gpu::Device& dev) {
    Stage t{s, dev};
    Made L;
    Mesh m;
    m.part[0] = L.quad(1, 0, Surface::Opaque);
    L.add_class(WorldKind::Shrub, m);
    L.add({0, 0, 10}, kGreen, kGreen);
    gpu::Image* const image = two_layers(dev);
    if (image == nullptr) return false;
    const Texture tex[1] = {{image, {}, 3}};
    WorldRenderer r(dev, 1, 2);
    std::string error;
    if (!r.load(L.level(), meshes(L, tex), error)) return false;
    const View v = straight(s);
    t.frame(r, L.level(), v);
    const uint32_t c = s.at_point(v, {0, 0, 10});
    show("one green square", c);
    dev.wait_idle();
    dev.destroy(image);
    return is(c, 0, 255, 0) && is(s.at_point(v, {0.95f, 0.95f, 10}), 0, 255, 0) && is(s.at_point(v, {1.05f, 0, 10}), 0, 0, 0);
}
// A flat ground of n x n vertices (n odd), each but one in four halfway between two others, which are its parents when it passes: on its way to
// them or not, none of it moves
void flat_ground(Made& L, int n, bool passes) {
    Mesh m;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            TerrainVertex q;
            q.pos = {static_cast<float>(x) * 0.5f - static_cast<float>(n / 2) * 0.5f, -3, 5 + static_cast<float>(y) * 0.5f};
            const int dx = x & 1, dy = y & 1;
            q.detail = passes && (dx | dy) != 0 ? 0 : 2;
            q.parents[0] = static_cast<uint32_t>((y - dy) * n + x - dx), q.parents[1] = static_cast<uint32_t>((y + dy) * n + x + dx);
            L.terrain.push_back(q);
        }
    for (int y = 0; y + 1 < n; ++y)
        for (int x = 0; x + 1 < n; ++x) {
            const auto k = static_cast<uint32_t>(y * n + x), o = static_cast<uint32_t>(n);
            for (uint32_t i : {k, k + 1, k + o, k + 1, k + o + 1, k + o}) L.indices.push_back(i);
        }
    L.ranges.push_back({0, static_cast<uint32_t>(L.indices.size()), 0, 0, Surface::Opaque, true});
    m.part[0] = {0, 1};
    WorldClass& c = L.add_class(WorldKind::Terrain, m);
    c.lod[0] = 6, c.lod[1] = 200, c.lod[2] = 400;  // (detail 0, and all of it past the first few units at the end of its way to detail 1)
    L.add({0, 0, 0}, kGreen, kGreen);
    L.instances.back().bounds = {{0, 0, 65}, 90};
    L.boxes.push_back({});
    for (int i = 0; i < 8; ++i) L.boxes[0].corner[i] = {(i & 1) ? 200.0f : -200.0f, (i & 2) ? 100.0f : -100.0f, (i & 4) ? 400.0f : 1.0f};
}

void pixels(Screen& s, gpu::Device& dev) {
    Stage t{s, dev};
    Made L;
    pixel_level(L);
    say("a texture's upload");
    gpu::Image* const image = two_layers(dev);
    if (image == nullptr) return check(false, "a texture of two layers");
    const Texture tex[1] = {{image, {}, 3}};
    WorldRenderer r(dev, 1, 2);
    std::string error;
    say("the level's");
    check(r.load(L.level(), meshes(L, tex), error), "the level on the GPU");
    const View v = straight(s);
    const auto px = [&](Vec3 p) { return s.at_point(v, p); };
    const auto only = [&](std::span<const size_t> kept) {
        for (size_t k = 0; k < L.classes.size(); ++k) L.classes[k].hidden = std::find(kept.begin(), kept.end(), k) == kept.end();
    };
    // (the classes, as pixel_level adds them: 0 a tie, 1 a cutout, 2 a small thing, 3 a far shrub's picture, 4 what mixes, 5 what fades, 6 the ground, 7 many colours)
    only({});
    say("a frame of ours without a draw");
    t.frame(r, L.level(), v);
    check(is(px({0, 0, 10}), 0, 0, 0) && r.stats().draws == 0, "nothing drawn, the game's state put back");
    const struct {
        size_t cls;
        const char* what;
        Vec3 at;
        int r, g, b;
    } alone[] = {{2, "one thing alone (world_vert, world_frag)", {7.7f, -0.6f, 14}, 0, 255, 0},
                 {0, "the ties alone, instances", {-5, -0.5f, 15}, 0, 255, 0},
                 {7, "many colours alone", {15, 10, 30}, 0, 0, 255},
                 {6, "the ground alone (world_terrain_vert)", {0.5f, -8, 45}, 0, 0, 255},
                 {3, "a far shrub's picture alone (world_stand_in_vert)", {-30, 10, 61}, 0, 0, 255},
                 {1, "a cutout alone (world_cutout_frag, world_fringe_frag)", {4.5f, 0, 10}, 255, 255, 255},
                 {4, "what mixes alone", {-4, 1.2f, 12}, 128, 0, 0}};
    for (const auto& a : alone) {
        const size_t one[1] = {a.cls};
        only(one);
        say("%s", a.what);
        t.frame(r, L.level(), v);
        const uint32_t c = px(a.at);
        if (!is(c, a.r, a.g, a.b)) show("there", c), s.say_box();
        check(is(c, a.r, a.g, a.b) && r.stats().not_drawn == 0, "  as it should be");
    }
    for (auto& c : L.classes) c.hidden = false;

    // the whole of it: what world_render_test.cpp's pixels() looks at
    say("all of it");
    t.frame(r, L.level(), v);
    say("  %u draws, %u instances, %.3f ms", static_cast<unsigned>(r.stats().draws), static_cast<unsigned>(r.stats().instances), t.ms);
    check(is(px({0, 0, 10}), 255, 0, 0), "the near one hides the far one");
    check(is(px({-5, -0.5f, 15}), 0, 255, 0), "another instance, its own colour");
    check(is(px({0, 7, 10}), 0, 0, 0), "nothing where nothing is");
    const uint32_t mid = px({2, 12, 30});
    show("halfway: red to blue, moved by 2", mid);
    check(is(mid, 128, 0, 128) && is(px({0.5f, 12, 30}), 0, 0, 0), "a tie halfway: its shape and its colour");
    check(is(px({15, 10, 30}), 0, 0, 255), "a vertex whose colour is past the first 1024");
    show("a cutout", px({4.5f, 0, 10})), show("its half opaque side over green", px({5.5f, 0, 10})), show("over nothing", px({5.5f, 0.7f, 10}));
    check(is(px({4.5f, 0, 10}), 255, 255, 255) && is(px({5.5f, 0, 10}), 128, 127, 0) && is(px({5.5f, 0.7f, 10}), 128, 0, 0), "a cutout: what covers, and what lets a thing behind it through");
    show("half red over green", px({-4, 0.4f, 12}));
    check(is(px({-4, 0.4f, 12}), 128, 127, 0), "what mixes, over what is behind");
    const uint32_t side = px({-7.5f, -4, 20});
    show("one that fades", side);
    check((side & 255) > 160 && (side & 255) < 250 && is(side, static_cast<int>(side & 255), static_cast<int>(side & 255), static_cast<int>(side & 255)), "one that fades: its near side hides its far one");
    check(is(px({0.5f, -8, 45}), 0, 0, 255) && is(px({1.1f, -8, 45}), 0, 0, 255) && is(px({-1.2f, -8, 45}), 0, 0, 0) && is(px({0.5f, -9.8f, 45}), 0, 0, 0) && is(px({0, -10, 30}), 0, 0, 0),
          "the terrain's vertices, each on its way to others on theirs");
    check(is(px({-30, 10, 61}), 0, 0, 255) && is(px({-30, 14, 61}), 0, 0, 0), "a far shrub's picture");
    check(r.stats().not_drawn == 0, "nothing left out");

    const std::vector<uint32_t> plain = s.picture();
    t.frame(r, L.level(), v);
    check(s.picture() == plain, "the other slot: the same picture");
    Asks near;
    near.near_first = true;
    t.frame(r, L.level(), v, near);
    check(s.picture() == plain, "the nearest first: the same picture");
    WorldRenderer small(dev, 1, 2);
    small.set_still(kStill);
    check(small.load(L.level(), meshes(L, tex), error), "the level in small vertices");
    t.frame(small, L.level(), v);
    check(s.picture() == plain && small.stats().still > 0, "from the small vertices: the same picture");
    View b = v;
    b.eye = {0, 0, 30}, b.forward = {0, 0, -1}, b.right = {-1, 0, 0};
    t.frame(r, L.level(), b);
    check(is(s.at_point(b, {0, 0, 15}), 0, 255, 0), "from behind, the other one is in front");

    say("a wide ground");
    {
        // (2.3 MB of vertices: a console's GPU read parents of theirs wrong from the memory it took the vertices themselves from)
        std::vector<uint32_t> seen[2];
        for (const bool passes : {false, true}) {
            Made G;
            flat_ground(G, 241, passes);
            WorldRenderer ground(dev, 1, 2);
            if (!ground.load(G.level(), meshes(G, tex), error)) {
                check(false, "the wide ground's level");
                break;
            }
            t.frame(ground, G.level(), v);
            seen[passes ? 1 : 0] = s.picture();
            dev.wait_idle();
        }
        std::size_t other = 0, ground_pixels = 0;
        for (std::size_t i = 0; i < std::min(seen[0].size(), seen[1].size()); ++i) other += seen[0][i] != seen[1][i], ground_pixels += seen[0][i] != seen[0][0];
        say("  %u pixels of it, %u another with every vertex read from its parents", static_cast<unsigned>(ground_pixels), static_cast<unsigned>(other));
        check(ground_pixels > 0 && !seen[1].empty() && other == 0, "a wide ground on its way to what it is: the same picture");
    }

    say("what changes: a colour, a place, the fog");
    const uint32_t blue[1] = {kBlue};
    const Relit relit[1] = {{0, blue}};
    Asks a;
    a.relit = relit;
    t.frame(r, L.level(), v, a);
    const bool one = is(px({0, 0, 10}), 0, 0, 255);
    t.frame(r, L.level(), v);
    check(one && is(px({0, 0, 10}), 0, 0, 255), "a changed colour, on every slot");
    Moved moved[1] = {{0, L.level().placements[0], L.instances[0].bounds}};
    moved[0].at.pos = moved[0].bounds.centre = {0, 4, 10};
    a = {}, a.moved = moved;
    t.frame(r, L.level(), v, a);
    const bool went = is(px({0, 4, 10}), 0, 0, 255) && !is(px({0, 0, 10}), 0, 0, 255);
    if (!went) show("where it went", px({0, 4, 10})), show("where it was", px({0, 0, 10}));
    t.frame(r, L.level(), v);
    check(went && is(px({0, 4, 10}), 0, 0, 255) && !is(px({0, 0, 10}), 0, 0, 255), "a thing the game moved, on every slot");
    moved[0] = {0, L.level().placements[0], L.instances[0].bounds};
    t.frame(r, L.level(), v, a);
    check(is(px({0, 4, 10}), 0, 0, 0) && is(px({0, 0, 10}), 0, 0, 255), "and back");
    View f = v;
    f.fog_colour = {1, 1, 1}, f.fog_near = 5, f.fog_far = 15, f.fog_far_clear = 0;
    t.frame(r, L.level(), f);
    show("half in the fog", px({0, 0, 10}));
    check(is(px({0, 0, 10}), 128, 128, 255), "the fog");

    say("nine thousand of one mesh");
    Made M;
    Mesh q;
    q.part[0] = M.quad(0.01f, 0, Surface::Opaque);
    M.add_class(WorldKind::Shrub, q);
    for (int i = 0; i < 9000; ++i) M.add({static_cast<float>(i % 100) * 0.05f - 2.5f, static_cast<float>(i / 100) * 0.05f - 2.5f, 8}, kWhite, kWhite);
    check(r.load(M.level(), meshes(M, tex), error), "another level in its place");
    t.frame(r, M.level(), v);
    check(r.stats().draws == 1 && r.stats().instances == 9000 && is(px({0, 0, 8}), 255, 255, 255) && is(px({2.45f, 1.95f, 8}), 255, 255, 255) && is(px({0.025f, 0.025f, 8}), 0, 0, 0), "nine thousand of one mesh: one draw");

    say("the wind");
    Made P;
    Mesh post;
    post.part[0] = P.quad(1, 0, Surface::Opaque);
    for (int i = 0; i < 4; ++i) P.vertices[static_cast<size_t>(i)].pos = {(i & 1) ? 0.3f : -0.3f, 0, (i & 2) ? 2.0f : 0.0f};
    P.add_class(WorldKind::Shrub, post).sway = 1;
    P.add({-3, 10, 0}, kRed, kRed);
    P.add({0, 30, 0}, kBlue, kBlue);
    P.add_class(WorldKind::Shrub, post).sway = 2;
    P.add({3, 10, 0}, kGreen, kGreen);
    check(r.load(P.level(), meshes(P, tex), error), "the posts on the GPU");
    View up = v;
    up.up = {0, 0, 1}, up.forward = {0, 1, 0};
    const auto see = [&](Vec3 p) { return s.at_point(up, p); };
    t.frame(r, P.level(), up);
    check(is(see({-3, 10, 1.9f}), 255, 0, 0) && is(see({3, 10, 1.9f}), 0, 255, 0) && is(see({0, 30, 1.9f}), 0, 0, 255), "no wind: upright");
    a = {}, a.wind.lean = 1, a.wind.gust_x = 0.8f, a.wind.stiff = 0.5f, a.wind.reach = 20;
    t.frame(r, P.level(), up, a);
    check(is(see({-3, 10, 0.05f}), 255, 0, 0) && is(see({-2.45f, 10, 1.9f}), 255, 0, 0) && is(see({-3.1f, 10, 1.9f}), 0, 0, 0), "a steady wind leans a stiff one from its foot");
    check(is(see({3, 10, 0.05f}), 0, 255, 0) && is(see({4.1f, 10, 1.9f}), 0, 255, 0) && is(see({3.6f, 10, 1.9f}), 0, 0, 0), "and a loose one twice as much");
    check(is(see({0, 30, 1.9f}), 0, 0, 255), "not what is out of its reach");
    dev.wait_idle();
    dev.destroy(image);
}

// ---- what it costs ----
double best(Stage& t, WorldRenderer& r, const Made& L, const View& v, bool near_first = false) {
    Asks a;
    a.near_first = near_first, a.read = false;
    double ms = 1e9;
    for (int i = 0; i < 5; ++i) t.frame(r, L.level(), v, a), ms = std::min(ms, t.ms);
    return ms;
}
void layers(Screen& s, gpu::Device& dev) {
    Stage t{s, dev};
    uint32_t seed = 1;
    gpu::Image* const image = texture(dev, 256, 2, 6, [&](uint32_t l, uint32_t, uint32_t) {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8 & 0xffffffu) | (l == 1 && (seed >> 28) < 6 ? 0x40000000u : 0xff000000u);  // (layer 1: a cutout's, a third of it open)
    });
    if (image == nullptr) return check(false, "the layers' texture");
    const Texture tex[1] = {{image, {}, 3}};
    const View v = straight(s);
    constexpr int kLayers = 8;
    const struct {
        const char* what;
        Surface surface;
        uint32_t layer, colour;
        bool near_first;
    } kinds[] = {{"what covers, from the farthest on", Surface::Opaque, 0, kWhite, false},
                 {"what covers, from the nearest on", Surface::Opaque, 0, kWhite, true},
                 {"cutouts, from the farthest on", Surface::Cutout, 1, kWhite, false},
                 {"cutouts, from the nearest on", Surface::Cutout, 1, kWhite, true},
                 {"what mixes", Surface::Blend, 0, 0x40808080u, false}};
    for (const auto& k : kinds) {
        double ms[2] = {};
        for (int n : {1, kLayers}) {
            Made L;
            Mesh m;
            m.part[0] = L.quad(60, k.layer, k.surface);
            for (Vertex& x : L.vertices) x.u *= 24, x.v *= 24;
            L.add_class(WorldKind::Shrub, m);
            for (int i = n; i > 0; --i) L.add({0, 0, 20.0f + static_cast<float>(i)}, k.colour, k.colour), L.instances.back().bounds.radius = 90;
            WorldRenderer r(dev, 1, 2);
            std::string error;
            if (!r.load(L.level(), meshes(L, tex), error)) return check(false, "the layers' level");
            ms[n != 1] = best(t, r, L, v, k.near_first);
        }
        say("%-34s %ux%u: 1 layer %.3f ms, %d %.3f ms: %.3f ms each more", k.what, static_cast<unsigned>(s.w), static_cast<unsigned>(s.h), ms[0], kLayers, ms[1], (ms[1] - ms[0]) / (kLayers - 1));
    }
    dev.wait_idle();
    dev.destroy(image);
}
// A chunk of n x n vertices, each on its way to the ones beside it
void ground_level(Made& L, int n) {
    Mesh m;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            TerrainVertex q;
            q.pos = {static_cast<float>(x) * 0.5f - static_cast<float>(n) * 0.25f, -3, 5 + static_cast<float>(y) * 0.5f};
            const int even = (y & ~1) * n + (x & ~1);
            q.detail = (x & 1) != 0 || (y & 1) != 0 ? 0 : 1;
            q.parents[0] = q.parents[1] = static_cast<uint32_t>(even);
            L.terrain.push_back(q);
        }
    for (int y = 0; y + 1 < n; ++y)
        for (int x = 0; x + 1 < n; ++x) {
            const auto k = static_cast<uint32_t>(y * n + x), o = static_cast<uint32_t>(n);
            for (uint32_t i : {k, k + 1, k + o, k + 1, k + o + 1, k + o}) L.indices.push_back(i);
        }
    L.ranges.push_back({0, static_cast<uint32_t>(L.indices.size()), 0, 0, Surface::Opaque, true});
    m.part[0] = {0, 1};
    WorldClass& c = L.add_class(WorldKind::Terrain, m);
    c.lod[0] = 60, c.lod[1] = 200, c.lod[2] = 400;  // (all of it of detail 0, its far half on its way to detail 1)
    L.add({0, 0, 0}, kGreen, kGreen);
    L.instances.back().bounds = {{0, 0, 40}, 60};
    L.boxes.push_back({});
    for (int i = 0; i < 8; ++i) L.boxes[0].corner[i] = {(i & 1) ? 200.0f : -200.0f, (i & 2) ? 100.0f : -100.0f, (i & 4) ? 400.0f : 1.0f};
}
void things(Screen& s, const rac::gx2::Gx2Tuning& tuning, const char* what) {
    const std::unique_ptr<gpu::Device> dev = device(tuning);
    if (dev == nullptr) return check(false, "another device");
    Stage t{s, *dev};
    gpu::Image* const image = two_layers(*dev);
    if (image == nullptr) return check(false, "a texture");
    const Texture tex[1] = {{image, {}, 3}};
    const View v = straight(s);
    std::string error;
    {
        static Made L;
        if (L.classes.empty()) crowd_level(L);
        WorldRenderer r(*dev, 1, 2);
        if (!r.load(L.level(), meshes(L, tex), error)) return check(false, "the crowd's level");
        const double ms = best(t, r, L, v);
        const auto tri = static_cast<double>(r.stats().triangles);
        say("%-28s things: %u draws, %u instances, %.0f triangles: %.3f ms, %.1f clocks a triangle", what, static_cast<unsigned>(r.stats().draws), static_cast<unsigned>(r.stats().instances), tri, ms, ms * 550000.0 / tri);
    }
    {
        static Made L;
        if (L.classes.empty()) ground_level(L, 180);
        WorldRenderer r(*dev, 1, 2);
        if (!r.load(L.level(), meshes(L, tex), error)) return check(false, "the ground's level");
        const double ms = best(t, r, L, v);
        say("%-28s ground: %u draws, %u vertices, %.0f triangles: %.3f ms, %.1f clocks a vertex", what, static_cast<unsigned>(r.stats().draws), static_cast<unsigned>(L.terrain.size()), static_cast<double>(r.stats().triangles), ms,
            ms * 550000.0 / static_cast<double>(L.terrain.size()));
    }
    dev->wait_idle();
    dev->destroy(image);
}
}  // namespace

int main() {
    WHBProcInit();
    WHBLogCafeInit();
    WHBLogUdpInit();
    static devoptab_t out{};
    out.name = "log", out.write_r = to_log;
    devoptab_list[STD_OUT] = devoptab_list[STD_ERR] = &out;
    std::setvbuf(stdout, nullptr, _IONBF, 0), std::setvbuf(stderr, nullptr, _IONBF, 0);
    say("start");
    WHBGfxInit();
    g_cycles = static_cast<Cycles*>(MEMAllocFromDefaultHeapEx(2 * sizeof(Cycles), 64));
    {
        Screen s;
        say("the TV's picture is %ux%u", static_cast<unsigned>(s.w), static_cast<unsigned>(s.h));
        say("a frame without us");
        const float clear[3] = {0.2f, 0.4f, 0.8f};
        shown(s, true, [] {}, clear);
        show("cleared to 51 102 204", s.at(s.w / 2, s.h / 2));
        s.emulated = !is(s.at(s.w / 2, s.h / 2), 51, 102, 204);
        say("the picture's copy %s", s.emulated ? "does not come back: an emulator, the frames drawn in rows of pixels" : "comes back");
        say("the device and its shaders");
        std::unique_ptr<gpu::Device> dev = device({});
        if (dev != nullptr && !draws(s, *dev)) {  // (an emulator's own limits, or a fault: said, not counted)
            say("not drawn: from here on as Cemu reads it (Gx2Tuning::cemu)");
            g_cemu = true;
            dev = device({});
        }
        if (dev != nullptr) {
            check(draws(s, *dev), "a square drawn");
            pixels(s, *dev);
            say("%d of %d checks failed", g_bad, g_done);
            layers(s, *dev);
        }
        check(dev != nullptr, "the device");
        const struct {
            const char* what;
            uint32_t gprs;
            bool pixels_off, base_instance;
        } ways[] = {{"128 registers", 128, false, true}, {"128, vertices alone", 128, true, true}, {"96, vertices alone", 96, true, true}, {"48, vertices alone", 0, true, true},
                    {"160, vertices alone", 160, true, true}, {"128, by address, vertices", 128, true, false}};
        for (const auto& w : ways) {
            rac::gx2::Gx2Tuning tuning;
            tuning.vs_gprs = w.gprs, tuning.pixels_off = w.pixels_off, tuning.base_instance = w.base_instance;
            things(s, tuning, w.what);
        }
        say("%s: %d of %d checks failed", g_bad == 0 ? "passed" : "FAILED", g_bad, g_done);
        if (s.lin.image != nullptr) MEMFreeToDefaultHeap(s.lin.image);
    }
    say("auto-exit");
    bool leaving = false;
    while (WHBProcIsRunning()) {
        if (!leaving) leaving = true, SYSLaunchMenu();
        OSSleepTicks(OSMillisecondsToTicks(16));
    }
    WHBGfxShutdown();
    say("exit");
    WHBLogUdpDeinit();
    WHBLogCafeDeinit();
    WHBProcShutdown();
    return 0;
}
