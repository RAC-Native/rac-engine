// rac/scene/light.h: the frame's light (rac/facade/scene.h's SunLight) as the LIT shaders read it. The renderers' alone, but for the
// shaders' list, which whoever makes the device's shader table fills.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>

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
                {l.key_colour.x, l.key_colour.y, l.key_colour.z, l.strength}, {}, {}, {}};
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

}  // namespace rac::scene
