// rac/scene/cast.h: the maps of what the sun meets first (rac/facade/scene.h's CastView), drawn from the same meshes as the views.
// The shaders' list is whoever makes the device's shader table's; the rest the renderers' and who fills SunLight::cascades.
#pragma once

#include <rac/facade/scene.h>
#include <rac/scene/view_push.h>

#include <cmath>
#include <cstdint>

namespace rac::scene {

// The shaders casting needs besides WorldShader's and the objects', from an id of the caller's on
enum CastShader : std::uint32_t {
    kCastTerrainVert,  // world.vert, TERRAIN and CAST
    kCastFrag,         // cast.frag
    kCastCutoutFrag,   // cast.frag, CUTOUT
    kCastKeptFrag,     // cast_kept.frag, with shadow.vert COVER
    kCastShaders
};

// What is pushed for a map: the world to its clip space; the depth in the view `eye` in the fog's place, for the terrain's vertices
inline ViewPush cast_push(const CastView& c, const View& eye) {
    ViewPush p{};
    const auto row = [](float* m, int r, const Vec3& a, const Vec3& from, float k, float add) {
        m[r] = a.x * k, m[4 + r] = a.y * k, m[8 + r] = a.z * k;
        m[12 + r] = -(a.x * from.x + a.y * from.y + a.z * from.z) * k + add;
    };
    const float deep = 1.0f / (c.towards + c.away);
    row(p.clip, 0, c.right, c.at, 1.0f / c.side, 0.0f);
    row(p.clip, 1, c.up, c.at, (c.rows_up ? 1.0f : -1.0f) / c.side, 0.0f);
    row(p.clip, 2, c.to_sun, c.at, -deep, c.towards * deep);
    p.clip[15] = 1.0f;
    p.fog[0] = eye.forward.x, p.fog[1] = eye.forward.y, p.fog[2] = eye.forward.z;
    p.fog[3] = -(eye.forward.x * eye.eye.x + eye.forward.y * eye.eye.y + eye.forward.z * eye.eye.z);
    return p;
}
// The same map as what it falls on reads it: `texels` a side, `part` of the layer's side
inline SunLight::Cascade cascade_of(const CastView& c, float texels, float part = 1.0f) {
    SunLight::Cascade k;
    const ViewPush p = cast_push(c, View{});
    for (int i = 0; i < 16; ++i) k.to_map[i] = i % 4 < 2 ? 0.5f * p.clip[i] + (i >= 12 ? 0.5f : 0.0f) : p.clip[i];
    k.texel = 2.0f * c.side / texels, k.part = part;
    return k;
}
// Whether a sphere is in the box, or between it and the sun
inline bool casts(const CastView& c, const Sphere& s) {
    const Vec3 d{s.centre.x - c.at.x, s.centre.y - c.at.y, s.centre.z - c.at.z};
    const auto along = [&](const Vec3& a) { return d.x * a.x + d.y * a.y + d.z * a.z; };
    const float z = along(c.to_sun), r = s.radius;
    return std::fabs(along(c.right)) <= c.side + r && std::fabs(along(c.up)) <= c.side + r && z - r <= c.towards && z + r >= -c.away;
}

}  // namespace rac::scene
