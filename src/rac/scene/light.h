// rac/scene/light.h: the frame's light (rac/facade/scene.h's SunLight) as the LIT shaders read it. The renderers' alone, but for the
// shaders' list, which whoever makes the device's shader table fills.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>
#include <rac/scene/frame_data.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

namespace rac::scene {

// The shaders a lit frame needs besides WorldShader's, from an id of the caller's on. All are compiled with LIT
enum LitShader : std::uint32_t {
    kLitWorldVert,        // world.vert
    kLitTerrainVert,      // world.vert, TERRAIN
    kLitStandInVert,      // world.vert, STAND_IN
    kLitWorldFrag,        // world.frag
    kLitWorldCutoutFrag,  // world.frag, CUTOUT
    kLitWorldFringeFrag,  // world.frag, FRINGE
    kLitObjectVert,        // object.vert
    kLitObjectFrag,        // world.frag, OBJECT
    kLitObjectCutoutFrag,  // world.frag, OBJECT CUTOUT
    kLitObjectFringeFrag,  // world.frag, OBJECT FRINGE
    kLitShaders
};

struct LightData {  // light.glsl's Light
    float eye[4];
    float sun[4];
    float key[4];
    float key_colour[4];
    float sky[4];
    float texel[4];
    float part[4];
    float to_map[3][16];
};
static_assert(sizeof(LightData) <= gpu::kInlineBytes);

// Bindings::inline_id for a view's: the device copies it once, and its draws share their sets (a game's own ids are below)
inline std::uint64_t light_id() {
    static std::atomic<std::uint64_t> n{0};
    return std::uint64_t{1} << 63 | ++n;
}
inline LightData light_data(const SunLight& l, const View& v) {
    LightData d{{v.eye.x, v.eye.y, v.eye.z, 0},
                {l.to_sun.x, l.to_sun.y, l.to_sun.z, l.weight},
                {l.to_key.x, l.to_key.y, l.to_key.z, l.key_away},
                {l.key_colour.x, l.key_colour.y, l.key_colour.z, l.strength}, {l.sky.x, l.sky.y, l.sky.z, l.clock}, {}, {}, {}};
    const std::uint32_t n = std::min<std::uint32_t>(l.cascade_count, 3);
    d.eye[3] = static_cast<float>(n);
    for (std::uint32_t k = 0; k < n; ++k) {
        d.texel[k] = l.cascades[k].texel, d.part[k] = l.cascades[k].part;
        std::memcpy(d.to_map[k], l.cascades[k].to_map, sizeof d.to_map[k]);
    }
    return d;
}
// What a lit draw binds besides: the view's light (`data` outlives the draws) and the cascades' image (null: none)
inline void bind_light(gpu::Bindings& b, const LightData& data, const gpu::Image* cascades) {
    b.inline_data = &data, b.inline_size = sizeof data, b.inline_id = light_id();
    b.frame1 = cascades;
    b.frame1_sampler = {1, 0, 1, 1, 0, 1};
}


inline constexpr int kTilesX = 32, kTilesY = 18;
struct alignas(256) PointData {  // points.glsl's Points (aligned: a buffer is bound from where it starts)
    float across[4], up[4], ahead[4];
    std::uint32_t tiles[kTilesX * kTilesY][4];
    struct {
        float at[4], colour[4], aim[4];
    } points[kMostPointLights];
};
// The lights as a view has them: each in the tiles its reach's box covers. A light behind the eye, or outside the picture, is in none
// (`objects`: those on_objects come first, and they alone light a colour)
inline void point_data(std::span<const PointLight> lights, const View& v, PointData& d, bool objects = false) {
    const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    d = {};
    const Vec3 r{v.right.x / v.tan_x, v.right.y / v.tan_x, v.right.z / v.tan_x}, u{v.up.x / v.tan_y, v.up.y / v.tan_y, v.up.z / v.tan_y};
    std::memcpy(d.across, &r, 12), std::memcpy(d.up, &u, 12), std::memcpy(d.ahead, &v.forward, 12);
    const std::size_t n = std::min(lights.size(), kMostPointLights);
    d.ahead[3] = static_cast<float>(objects ? std::count_if(lights.begin(), lights.begin() + static_cast<std::ptrdiff_t>(n), [](const PointLight& l) { return l.on_objects; }) : static_cast<std::ptrdiff_t>(n));
    for (std::size_t i = 0; i < n; ++i) {
        const PointLight& l = lights[i];
        const bool aimed = l.aim.x != 0 || l.aim.y != 0 || l.aim.z != 0;
        d.points[i] = {{l.at.x, l.at.y, l.at.z, l.radius}, {l.colour.x, l.colour.y, l.colour.z, l.down}, {l.aim.x, l.aim.y, l.aim.z, aimed ? 2 + l.cone : 0}};
        const Vec3 to{l.at.x - v.eye.x, l.at.y - v.eye.y, l.at.z - v.eye.z};
        const float z = dot(to, v.forward), near = std::max(z - l.radius, 0.01f), far = z + l.radius;
        if (far <= near || !(l.radius > 0)) continue;
        // (the tiles from the nearest and the farthest of the box's sides; one more each way is a rounding's)
        const auto span = [&](float at, float reach, int n, int& from, int& to_) {
            const float a = at - reach, b = at + reach;
            const float lo = std::min(a / near, a / far), hi = std::max(b / near, b / far);
            if (hi < -1 || lo > 1) return false;
            const float half = 0.5f * static_cast<float>(n);
            from = static_cast<int>(std::clamp(lo * half + half - 0.01f, 0.0f, static_cast<float>(n - 1)));
            to_ = static_cast<int>(std::clamp(hi * half + half + 0.01f, 0.0f, static_cast<float>(n - 1)));
            return true;
        };
        int x0, x1, y0, y1;
        if (!span(dot(to, r), l.radius / v.tan_x, kTilesX, x0, x1) || !span(dot(to, u), l.radius / v.tan_y, kTilesY, y0, y1)) continue;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) d.tiles[y * kTilesX + x][i >> 5] |= 1u << (i & 31);
    }
}
// Those of a view, for its lit draws: in the slot's memory, bound where points.glsl reads them. None, or no memory: none are lit
inline void bind_points(gpu::Bindings& b, LightData& light, FrameData& memory, std::span<const PointLight> lights, const View& v, bool objects = false) {
    if (lights.empty()) return;
#if defined(__PROSPERO__)  // (a thread's own variable is aligned to 32 bytes at most there, PointData to 256)
    static thread_local const std::unique_ptr<PointData> own = std::make_unique<PointData>();
    PointData& d = *own;
#else
    static thread_local PointData d;
#endif
    point_data(lights, v, d, objects);
    const FrameData::Place p = memory.add(std::span<const PointData>(&d, 1));
    if (p.buffer == nullptr) return;
    b.buffers[7] = p.buffer, b.offsets[7] = std::uint64_t{p.first} * sizeof(PointData);
    light.texel[3] = static_cast<float>(std::min(lights.size(), kMostPointLights));
}

// The frame's glows, bound where world.frag reads them. Returns how many: 0, none or no memory
inline std::uint32_t bind_glows(gpu::Bindings& b, FrameData& memory, std::span<const Glow> glows) {
    struct alignas(256) Block {  // (a buffer is bound from where it starts)
        Glow of[32];
    };
    static_assert(sizeof(Block) == 32 * sizeof(Glow) && sizeof(Glow) == 24);
    if (glows.empty()) return 0;
    static thread_local std::vector<Block> all;
    all.assign((glows.size() + 31) / 32, {});
    for (std::size_t i = 0; i < glows.size(); ++i) all[i / 32].of[i % 32] = glows[i];
    const FrameData::Place p = memory.add(std::span<const Block>(all));
    if (p.buffer == nullptr) return 0;
    b.buffers[6] = p.buffer, b.offsets[6] = std::uint64_t{p.first} * sizeof(Block);
    return static_cast<std::uint32_t>(glows.size());
}

}  // namespace rac::scene
