#pragma once
// rac/math/trig.h: the four games' angles, sines and rotations, one copy (docs/shared-math.md). The sine, the rotation from three
// angles and the one from a quaternion are VU0 micro programs, and the games have two sets of them: RAC1's, RAC2's too (Programs::First),
// and RAC3's, Deadlocked's too (Programs::Second: pi by one unit in the last place, another coefficient, the series summed in another
// order, the quaternion scaled by the square root of 2 first). A game names its own once:
//   using Trig = rac::math::Trig<rac::math::Programs::Second>;
// Host functions on host references, the original's bits, on a thread in the EE's float mode (rac/ps2/ps2_fpu.h).
#include <rac/math/vec.h>

#include <cstdint>

namespace RAC_PS2_NS::math {

inline constexpr float kPi = 3.14159274f, kHalfPi = 1.57079637f;  // 0x40490fdb, 0x3fc90fdb

// --- angles, the same in all the games
float asin_f(float v);
float atan2_f(float y, float x);
float angle_add(float a, float b);         // a + b, within a turn of [-pi, pi)
float angle_sub(float a, float b);
float angle_dist(float a, float b);        // how far apart, 0 .. pi
float angle_wrap_turns(float a);           // into [-pi, pi), a turn at a time (RAC1's)
float angle_wrap(float a);                 // into [-pi, pi), by the number of turns (RAC2's, RAC3's and Deadlocked's)
float split_int_frac(float& whole, float v);
float fraction(float v);                   // v without its whole part
float fmod_f(float v, float by);
float log2_rough(float v);                 // the exponent, and the mantissa as if it were its logarithm
int32_t frame_scale_i(int32_t frames, float scale);  // frames * the game's frame scale, rounded

// --- timers: 1 the timer was at zero, 2 it got there now, 0 it runs
template <class T>
inline int32_t timer_tick(T& t) {  // int32_t, int16_t, uint8_t; uint16_t in Deadlocked
    if (t == 0) return 1;
    const int32_t v = std::max<int32_t>(t, 1) - 1;
    t = static_cast<T>(v);
    return v > 0 ? 0 : 2;
}
int32_t timer_tick_f(float& t, float step);  // a timer in seconds: -1, -2, 0

// --- rotations, the same in all the games
void euler_to_mat4_fpu(Mat4& d, const Vec4& angles);  // x last (z, y, x), by the FPU's sine
// a vector turned by the quaternion, and three by one (RAC3's); the fourth lanes are the vectors'
void quat_rotate(Vec4& d, const Vec4& v, const Vec4& q);
void quat_rotate3(Vec4& d0, Vec4& d1, Vec4& d2, const Vec4& v0, const Vec4& v1, const Vec4& v2, const Vec4& q);
// a quaternion, a scale and a position as a matrix
void quat_scale_to_mat4(Mat4& d, const Vec4& q, const Vec4& scale, const Vec4& at);

// --- RAC1's and RAC2's overlay helpers (RAC1's ovl_24_25, RAC2's level overlays: docs/shared-math.md)
// the rotation rows 0 .. 2 as a quaternion: by the trace when it is positive, else from the largest of the diagonal; the FPU's
void mat_to_quat(Vec4& q, const Mat4& m);
// xyz the axis at length s, w sqrt(1 - s^2)
void quat_from_axis_sin(Vec4& q, const Vec4& axis, float s);
// v turned by q as two products, q (v, 0) q*: w q's own product's (not quat_rotate's routine, nor its bits)
void quat_rotate_product(Vec4& d, const Vec4& v, const Vec4& q);

enum class Programs { First, Second };

template <Programs P>
struct Trig {
    static float sin_vu(float a);
    static float cos_vu(float a);
    static void euler_to_mat3(Mat4& d, const Vec4& angles);  // rows 0 .. 2: x, then y, then z
    static void euler_to_mat4(Mat4& d, const Vec4& angles) { euler_to_mat3(d, angles), d.r[3] = detail::kUnitW; }
    static void quat_to_mat3(Mat4& d, const Vec4& q);
    static void quat_to_mat4(Mat4& d, const Vec4& q) { quat_to_mat3(d, q), d.r[3] = detail::kUnitW; }
    static void quat_from_axis_angle(Vec4& d, int32_t axis, float angle);  // the axis 0 x, 1 y, 2 z
    // a vector turned about an axis of any length (RAC3's); an angle under 2^-13 leaves it alone
    static void rotate_about(Vec4& d, const Vec4& v, const Vec4& axis, float angle);
    static void vec3_lerp(Vec4& d, const Vec4& a, const Vec4& b, float t);
    static void mat3_transpose(Mat4& d, const Mat4& s);  // rows 0 .. 2
    static void mat3_transpose_affine(Mat4& d, const Mat4& s) { mat3_transpose(d, s), d.r[3] = detail::kUnitW; }
    // RAC1's and RAC2's overlay helpers: xyz the axis scaled by sin(angle / 2), w its cosine (the axis as given, w the axis's);
    // v turned about an axis (made unit first) by quat_rotate_product, v itself when |angle| < 1e-5
    static void quat_axis_angle(Vec4& q, const Vec4& axis, float angle);
    static void vec_rotate_axis(Vec4& d, const Vec4& v, const Vec4& axis, float angle);
};
extern template struct Trig<Programs::First>;
extern template struct Trig<Programs::Second>;

// Deadlocked's product of two quaternions: quat_mul's, its terms added in another order
void quat_mul_2(Vec4& d, const Vec4& a, const Vec4& b);

}  // namespace RAC_PS2_NS::math
