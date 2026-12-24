#pragma once
// rac/math/motion.h: how the games move things (docs/shared-math.md): random numbers, curves, springs, values and angles brought to a
// target, with each game's own rules. The rules changed from game to game, and a thing moves a little differently for it: Motion<1> is
// RAC1's, 2 RAC2's, 3 RAC3's, 4 Deadlocked's. Host functions on host references, the original's bits, on a thread in the EE's float mode
// (rac/ps2/ps2_fpu.h).
#include <rac/math/trig.h>

#include <cstdint>

namespace RAC_PS2_NS::math {

// --- the same in all the games
inline float lerp_f(float a, float b, float t) { return fpu::add(a, fpu::mul(fpu::sub(b, a), t)); }
inline void vec4_lerp(Vec4& d, const Vec4& a, const Vec4& b, float t) { d = Vec4{lerp_f(a.x, b.x, t), lerp_f(a.y, b.y, t), lerp_f(a.z, b.z, t), lerp_f(a.w, b.w, t)}; }
inline float angle_lerp(float a, float b, float t) { return angle_add(a, fpu::mul(angle_sub(b, a), t)); }
// the cubic through p1 (t 0) and p2 (t 1), p0 and p3 the points around them
float cubic_interp(float p0, float p1, float p2, float p3, float t);
void vec3_cubic_interp(Vec4& d, const Vec4& p1, const Vec4& p2, const Vec4& p0, const Vec4& p3, float t);  // (d.w 0 but at the ends)
// v towards `target` by at most `step`: what is left to go
float approach_f(float& v, float target, float step);
float approach_i(int32_t& v, int32_t target, int32_t step);
// The host can keep vertices in a level view. Read x only for edges
// straddling the query, as in the original loop.
template <class X, class Y>
inline int32_t point_in_polygon_xy(const Vec4& p, int32_t n, const X& x, const Y& y) {
    int32_t in = 0;
    for (int32_t i = 0; i < n; ++i) {
        const int32_t j = i + 1 == n ? 0 : i + 1;
        const float ay = y(i), by = y(j);
        if (!((ay < p.y && p.y <= by) || (by < p.y && p.y <= ay))) continue;
        const float t = fpu::div(fpu::sub(p.y, ay), fpu::sub(by, ay));
        const float ax = x(i);
        if (fpu::add(ax, fpu::mul(t, fpu::sub(x(j), ax))) < p.x) in ^= 1;
    }
    return in;
}
int32_t point_in_polygon(const Vec4& p, const Vec4* points, int32_t count);  // in x and y
// the point of the segment a b nearest to c, and where it is on the line: 0 at a, 1 at b, not held to the segment
float closest_on_segment(Vec4& d, const Vec4& a, const Vec4& b, const Vec4& c);
void mat3_normalize_columns(Mat4& m);
float local_offset_coord(const Vec4& origin, const Mat4& axes, const Vec4& p, int32_t axis);  // p - origin along one of the axes
void vec_damp_along(Vec4& d, const Vec4& v, const Vec4& direction, float k);                  // v less k of its part along it
uint32_t rgba_pack(float r, float g, float b, float a);                                       // each 0 .. 1
void swap3_by_mask(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t mask);                      // bit 0 a b, then 1 b c, then 2 c a
uint32_t color_swap_channels(uint32_t colour, uint32_t mask);

template <int kGame>
struct Motion {
    using Trig = math::Trig<(kGame <= 2) ? Programs::First : Programs::Second>;

    // --- random numbers, from the game's own seed: RAC1's and RAC2's in their C library's state, RAC3's and Deadlocked's a word of theirs
    static int32_t random15(uint32_t& seed);                        // 0 .. 32767
    static int32_t rand_mod(uint32_t& seed, int32_t n);             // 0 .. n - 1
    static int32_t rand_range(uint32_t& seed, int32_t lo, int32_t hi);  // both ends in
    static float rand_range_f(uint32_t& seed, float lo, float hi);
    static float rand_range_signed_f(uint32_t& seed, float lo, float hi);  // or its opposite
    static float rand_angle(uint32_t& seed);
    static void rand_dir_scaled(uint32_t& seed, Vec4& d, float lo, float hi);    // (x, y, z; w left alone, as in rand_sphere_point)
    static void rand_sphere_point(uint32_t& seed, Vec4& d, float lo, float hi);

    // --- curves
    static void vec_from_spherical(Vec4& d, float length, float yaw, float pitch);  // (x, y, z)
    static void quat_from_euler(Vec4& d, const Vec4& angles);
    static float cos_ease(float a, float b, float t);
    static float angle_cos_ease(float a, float b, float t);
    static void angles_cos_ease(Vec4& d, const Vec4& a, const Vec4& b, float t);  // (x, y, z)
    static void vec3_cos_ease(Vec4& d, const Vec4& a, const Vec4& b, float t);
    // the roots of a t^2 + b t + c: 2 (hi and lo), 1 (hi), 0 (none: hi and lo hold those of the discriminant turned round)
    static int32_t solve_quadratic(float& hi, float& lo, float a, float b, float c);

    // --- angles by a way round: the sign of `dir`, 0 the short one
    static float turn_diff(int32_t dir, float a, float b);  // a - b; 0 when it is the other way by under 0.1 degrees
    static float turn_towards(float& angle, int32_t dir, float target, float step);  // by at most `step`: what is left to go

    // --- springs: a speed, `to_go` the distance left; k pulls, damp brakes, vmax holds it (0: nothing)
    // Also return the signed distance bound left in f0 by the first game.
    static float spring_step_bound(float& speed, float to_go, float k, float damp, float vmax);
    static void spring_step(float& speed, float to_go, float k, float damp, float vmax);
    // v (a point, an angle) brought to the target by one; there once the rest is under a hundredth of vmax. What is left to go
    static float spring_to(float& v, float& speed, float target, float k, float damp, float vmax);
    static float spring_angle(float& angle, float& speed, int32_t dir, float target, float k, float damp, float vmax);  // dir 2: by the signs
    static float spring_vec(Vec4& p, const Vec4& target, float& speed, float k, float damp, float vmax);
    // an angle by a spring that pulls less within 9 degrees
    static float angle_seek_rate(float& speed, float angle, float target, float k, float damp, float vmax);

    // --- a value or an angle brought to rest on the target: `turn` the acceleration towards it, `brake` the one it stops with. The
    // speed, or what was left when it got there
    static float seek_1d(float& v, float& speed, float target, float turn, float brake, float vmax);
    static float yaw_seek(float& angle, float& speed, int32_t dir, float target, float turn, float brake, float vmax);  // (RAC1's has no dir: 0)
};
extern template struct Motion<1>;
extern template struct Motion<2>;
extern template struct Motion<3>;
extern template struct Motion<4>;

}  // namespace RAC_PS2_NS::math
