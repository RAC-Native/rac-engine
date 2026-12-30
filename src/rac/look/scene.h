// Adapt the light file to the native scene and to packet renderers using its shaders.
#pragma once

#include <rac/facade/scene.h>
#include <rac/look/look.h>

#include <cmath>

namespace rac::look {

inline scene::Glow scene_glow(const Surface& s, bool detail, bool lights) {
    using M = scene::Material;
    constexpr M types[MAT_COUNT] = {M::Plain, M::Metal, M::Wet, M::Puddle, M::Lava, M::Water, M::Mud, M::Quicksand, M::Grass, M::Glass};
    scene::Glow g;
    if (detail && s.type > 0 && s.type < MAT_COUNT) {
        g.material = types[s.type];
        g.a = s.p[0], g.b = s.p[1], g.c = s.p[2];
    }
    if (lights) {
        g.strength = s.type == MAT_EMISSIVE ? s.strength : s.glow;
        g.from = s.type == MAT_EMISSIVE ? s.threshold : s.glow_threshold;
    }
    return g;
}

inline scene::PointLight point_light(scene::Vec3 at, const float rgb[3], float strength, float radius, float flicker, float time) {
    scene::PointLight p;
    p.at = at;
    p.radius = radius;
    strength *= 1.f + flicker * (0.25f * std::sin(time * 17.f) + 0.15f * std::sin(time * 39.f));
    p.colour = {rgb[0] * strength, rgb[1] * strength, rgb[2] * strength};
    return p;
}

// Offsets are world units in the instance's local axes. Placements can carry a model's fixed-point scale.
inline scene::PointLight emitter_light(const Emit& e, const scene::Placement& place, float time) {
    using scene::Vec3;
    const auto unit = [](Vec3 v) {
        const float n = std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z);
        return n > 0 ? Vec3{v.x/n, v.y/n, v.z/n} : Vec3{};
    };
    const Vec3 x = unit(place.ax), y = unit(place.ay), z = unit(place.az);
    const auto rotate = [&](const float v[3]) {
        return Vec3{x.x*v[0] + y.x*v[1] + z.x*v[2], x.y*v[0] + y.y*v[1] + z.y*v[2], x.z*v[0] + y.z*v[1] + z.z*v[2]};
    };
    const Vec3 d = rotate(e.off), a = place.pos;
    auto p = point_light({a.x + d.x, a.y + d.y, a.z + d.z}, e.col, e.intensity, e.radius, e.flicker, time);
    p.down = e.down;
    if (e.cone > 0) p.aim = unit(rotate(e.aim)), p.cone = std::cos(e.cone * 0.01745329252f);
    return p;
}
}  // namespace rac::look
