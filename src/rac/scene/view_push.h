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
    float glow[4];  // (LIT) where the texture's layers start among the frame's glows, how many those are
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
    row(v.forward, v.depth.reversed ? 0.0f : v.depth.scale, v.depth.reversed ? v.near_z : v.depth.offset, 2);
    row(v.forward, 1.0f, 0.0f, 3);
    p.fog[0] = v.fog_near;
    p.fog[1] = v.fog_far > v.fog_near ? 1.0f / (v.fog_far - v.fog_near) : 0.0f;
    p.fog[2] = v.fog_near_clear, p.fog[3] = v.fog_far_clear;
    p.fog_colour[0] = v.fog_colour.x, p.fog_colour[1] = v.fog_colour.y, p.fog_colour[2] = v.fog_colour.z;
    return p;
}
// What the fog leaves of a colour at depth z
inline float fog_left(const ViewPush& p, float z) {
    return std::lerp(p.fog[2], p.fog[3], std::clamp((std::max(z, 0.0f) - p.fog[0]) * p.fog[1], 0.0f, 1.0f));
}

constexpr std::uint8_t depth_test_of(const View& v) { return v.depth.reversed ? 6 + 1 : 3 + 1; }  // VkCompareOp + 1: what is nearer or as near
constexpr std::uint8_t kSrcAlpha = 6, kOneMinusSrcAlpha = 7;  // VkBlendFactor

}  // namespace rac::scene
