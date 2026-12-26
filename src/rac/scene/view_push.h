// rac/scene/view_push.h: what the scene's renderers push for a view (the shaders' Push: world.vert, object.vert, world.frag) and
// the pipeline state they share. Theirs alone, and cast.h's: no one else includes it.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace rac::scene {

struct ViewPush {
    float clip[16];
    float fog[4];
    float fog_colour[4];
    float bands[4];
    float glow[4];  // (LIT) where the texture's layers start among the frame's glows, how many those are; (CUT) the plane
};
static_assert(sizeof(ViewPush) <= gpu::kPushBytes);

// World to clip, column by column: x and y over the tangents (y down, or as the picture's rows go), z as View::depth says, w the depth
inline ViewPush view_push(const View& v) {
    ViewPush p{};
    const auto row = [&](const Vec3& a, float k, float add, int r) {
        p.clip[r] = a.x * k, p.clip[4 + r] = a.y * k, p.clip[8 + r] = a.z * k;
        p.clip[12 + r] = -(a.x * v.eye.x + a.y * v.eye.y + a.z * v.eye.z) * k + add;
    };
    row(v.right, 1.0f / v.tan_x, 0.0f, 0);
    row(v.up, (v.rows_up ? 1.0f : -1.0f) / v.tan_y, 0.0f, 1);
    const bool reciprocal = v.depth.reversed && !v.depth.affine_reversed;
    row(v.forward, reciprocal ? 0.0f : v.depth.scale, reciprocal ? v.near_z : v.depth.offset, 2);
    row(v.forward, 1.0f, 0.0f, 3);
    p.fog[0] = v.fog_near;
    p.fog[1] = v.fog_far > v.fog_near ? 1.0f / (v.fog_far - v.fog_near) : 0.0f;
    p.fog[2] = v.fog_near_clear, p.fog[3] = v.fog_far_clear;
    p.fog_colour[0] = v.fog_colour.x, p.fog_colour[1] = v.fog_colour.y, p.fog_colour[2] = v.fog_colour.z;
    if (v.cut.on) p.glow[0] = v.cut.normal.x, p.glow[1] = v.cut.normal.y, p.glow[2] = v.cut.normal.z, p.glow[3] = -v.cut.from;
    return p;
}
// Whether the view's cut leaves nothing of a sphere
inline bool cut_away(const View& v, const Sphere& s) {
    return v.cut.on && v.cut.normal.x * s.centre.x + v.cut.normal.y * s.centre.y + v.cut.normal.z * s.centre.z + s.radius < v.cut.from;
}
// VkCullModeFlagBits: what is seen from behind. A mirrored view (its three axes the other hand) turns every triangle over
inline std::uint8_t back_of(const View& v) {
    const Vec3 &r = v.right, &u = v.up, &f = v.forward;
    const float hand = (r.y * u.z - r.z * u.y) * f.x + (r.z * u.x - r.x * u.z) * f.y + (r.x * u.y - r.y * u.x) * f.z;
    return hand > 0.0f ? 2 : 1;
}
// What the fog leaves of a colour at depth z
inline float fog_left(const ViewPush& p, float z) {
    return std::lerp(p.fog[2], p.fog[3], std::clamp((std::max(z, 0.0f) - p.fog[0]) * p.fog[1], 0.0f, 1.0f));
}

constexpr std::uint8_t depth_test_of(const View& v) { return v.depth.reversed ? 6 + 1 : 3 + 1; }  // VkCompareOp + 1: what is nearer or as near
constexpr std::uint8_t kSrcAlpha = 6, kOneMinusSrcAlpha = 7;  // VkBlendFactor
// Mixed by its alpha; the picture's own alpha left as it is, or what is covered (View::covers)
inline void mix_by_alpha(gpu::PipeKey& k, const View& v) {
    k.blend = 1, k.src = kSrcAlpha, k.dst = kOneMinusSrcAlpha;
    k.src_a = v.covers ? 1 : 0, k.dst_a = v.covers ? kOneMinusSrcAlpha : 1;
}

}  // namespace rac::scene
