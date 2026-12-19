#pragma once
// rac/control/shot.h — a shot turned onto the aim: from the weapon's point toward the point under the screen's centre (the
// first thing the centre ray meets, else that ray `distance` far). rac1's aim_shot / advanced_aim_frame_hand, without its
// collision: the game casts the ray and gives the hit. Over the shoulder the view is beside the hand, so a shot parallel
// to the view misses the centre up close; turned this way it lands where the reticle is.

#include <cmath>

namespace rac::control {

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator*(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float length(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

// The aim point: `hit` when the ray met something past `min_hit` from the eye (a hit right at the camera ignored),
// else the eye plus `forward` (unit) times `distance`.
inline Vec3 aim_point(Vec3 eye, Vec3 forward, float distance, const Vec3* hit, float min_hit = 2.0f) {
    if (hit && length(*hit - eye) > min_hit) return *hit;
    return eye + forward * distance;
}

// The shot's direction from `from` toward `target`, of length `speed` (0 length: `fallback` kept).
inline Vec3 shot_toward(Vec3 from, Vec3 target, float speed, Vec3 fallback) {
    const Vec3 d = target - from;
    const float l = length(d);
    if (l < 1e-6f) return fallback;
    return d * (speed / l);
}

// A weapon's frame (forward, side level, up square to both) on a forward direction (z up); false when it points straight
// up or down (keep the weapon's own frame).
inline bool frame_on(Vec3 f, Vec3& forward, Vec3& side, Vec3& up) {
    const float lf = length(f);
    if (lf < 1e-6f) return false;
    forward = f * (1.0f / lf);
    side = {-forward.y, forward.x, 0.0f};
    const float ls = length(side);
    if (ls < 1e-4f) return false;
    side = side * (1.0f / ls);
    up = {forward.y * side.z - forward.z * side.y, forward.z * side.x - forward.x * side.z, forward.x * side.y - forward.y * side.x};
    return true;
}

}  // namespace rac::control
