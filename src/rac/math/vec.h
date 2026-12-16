#pragma once
// rac/math/vec.h: the four games' vector and matrix routines, one copy (docs/shared-math.md has each one's address per game). Host
// functions on host references, each the original's operations in its order, so its bits. They want the thread in the EE's float mode
// (rac/ps2/ps2_fpu.h). A result may be one of the operands.
// "w a's": the original loads `a` into the register it writes x, y and z of, and stores it whole.
#include <rac/math/fpu.h>
#include <rac/math/vu.h>

#include <algorithm>
#include <bit>
#include <cstdint>

namespace RAC_PS2_NS::math {

struct alignas(16) Vec4 {
    float x, y, z, w;
};
struct alignas(16) Mat4 {
    Vec4 r[4];  // rows
};

namespace detail {
using namespace vu;
inline Vec4 xyz(const L3& v, float w) { return Vec4{v.x, v.y, v.z, w}; }
inline L3 l3(const Vec4& v) { return L3{v.x, v.y, v.z}; }
// ACC = r0 * v.x ; ACC += r1 * v.y ; r2 * v.z, four lanes
inline Vec4 rows3(const Vec4& r0, const Vec4& r1, const Vec4& r2, const Vec4& v) {
    const float x = clamp(v.x), y = clamp(v.y), z = clamp(v.z);
    const auto lane = [&](float a, float b, float c) { return cmadd(cmadd(cmul(clamp(a), x), clamp(b), y), clamp(c), z); };
    return Vec4{lane(r0.x, r1.x, r2.x), lane(r0.y, r1.y, r2.y), lane(r0.z, r1.z, r2.z), lane(r0.w, r1.w, r2.w)};
}
inline Vec4 rows4(const Vec4& r0, const Vec4& r1, const Vec4& r2, const Vec4& r3, const Vec4& v) {
    const Vec4 a = rows3(r0, r1, r2, v);
    return Vec4{qmadd(a.x, r3.x, v.w), qmadd(a.y, r3.y, v.w), qmadd(a.z, r3.z, v.w), qmadd(a.w, r3.w, v.w)};
}
inline constexpr Vec4 kUnitX{1.0f, 0.0f, 0.0f, 0.0f}, kUnitY{0.0f, 1.0f, 0.0f, 0.0f}, kUnitZ{0.0f, 0.0f, 1.0f, 0.0f}, kUnitW{0.0f, 0.0f, 0.0f, 1.0f};
}  // namespace detail

// --- vectors: x, y, z, the fourth lane a's unless said
inline void vec_clear(Vec4& d) { d = Vec4{0.0f, 0.0f, 0.0f, 0.0f}; }
inline void vec_set_unit_z(Vec4& d) { d = detail::kUnitZ; }
inline void vec_set_unit_w(Vec4& d) { d = detail::kUnitW; }
inline void vec_set_ones(Vec4& d) { d = Vec4{1.0f, 1.0f, 1.0f, 1.0f}; }
inline void vec3_add(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{vu::qadd(a.x, b.x), vu::qadd(a.y, b.y), vu::qadd(a.z, b.z), a.w}; }
inline void vec3_sub(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{vu::qsub(a.x, b.x), vu::qsub(a.y, b.y), vu::qsub(a.z, b.z), a.w}; }
inline void vec3_mul(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{vu::qmul(a.x, b.x), vu::qmul(a.y, b.y), vu::qmul(a.z, b.z), a.w}; }
inline void vec3_scale(Vec4& d, const Vec4& a, float s) { d = Vec4{vu::qmul(a.x, s), vu::qmul(a.y, s), vu::qmul(a.z, s), a.w}; }
inline void vec3_div(Vec4& d, const Vec4& a, float s) { vec3_scale(d, a, vu::qdiv(1.0f, s)); }
inline void vec4_add(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{vu::qadd(a.x, b.x), vu::qadd(a.y, b.y), vu::qadd(a.z, b.z), vu::qadd(a.w, b.w)}; }
inline void vec4_mul(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{vu::qmul(a.x, b.x), vu::qmul(a.y, b.y), vu::qmul(a.z, b.z), vu::qmul(a.w, b.w)}; }
inline void vec4_scale(Vec4& d, const Vec4& a, float s) { d = Vec4{vu::qmul(a.x, s), vu::qmul(a.y, s), vu::qmul(a.z, s), vu::qmul(a.w, s)}; }
inline void vec4_abs(Vec4& d, const Vec4& a) { d = Vec4{fpu::abs(a.x), fpu::abs(a.y), fpu::abs(a.z), fpu::abs(a.w)}; }
inline void vec4_max(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{vu::vmax(a.x, b.x), vu::vmax(a.y, b.y), vu::vmax(a.z, b.z), vu::vmax(a.w, b.w)}; }
inline void vec4_min(Vec4& d, const Vec4& a, const Vec4& b) { d = Vec4{vu::vmin(a.x, b.x), vu::vmin(a.y, b.y), vu::vmin(a.z, b.z), vu::vmin(a.w, b.w)}; }
// b x a; the original leaves d.w whatever the register held, 0 here
inline void vec3_cross_ba(Vec4& d, const Vec4& a, const Vec4& b) { d = detail::xyz(vu::opm(detail::l3(b), detail::l3(a)), 0.0f); }

inline float vec3_dot(const Vec4& a, const Vec4& b) { return vu::hsum(vu::mul3(detail::l3(a), detail::l3(b))); }
// (RAC3's second one, by the FPU)
inline float vec3_dot_fpu(const Vec4& a, const Vec4& b) { return fpu::madd(fpu::madd(fpu::mul(a.x, b.x), a.y, b.y), a.z, b.z); }
inline float vec3_length2(const Vec4& a) { return vec3_dot(a, a); }
inline float vec2_length2(const Vec4& a) { return vu::cadd(vu::qmul(a.x, a.x), vu::qmul(a.y, a.y)); }
inline float sqrt_f(float v) { return vu::cadd(0.0f, vu::qsqrt(v)); }  // of |v|
inline float vec3_length(const Vec4& a) { return sqrt_f(vec3_length2(a)); }
inline float vec2_length(const Vec4& a) { return sqrt_f(vec2_length2(a)); }
inline float vec3_distance2(const Vec4& a, const Vec4& b) {
    Vec4 d;
    vec3_sub(d, a, b);
    return vec3_length2(d);
}
inline float vec2_distance2(const Vec4& a, const Vec4& b) {
    const float x = vu::qsub(a.x, b.x), y = vu::qsub(a.y, b.y);
    return vu::cadd(vu::cmul(x, x), vu::cmul(y, y));
}
inline float vec3_distance(const Vec4& a, const Vec4& b) { return sqrt_f(vec3_distance2(a, b)); }
inline float vec2_distance(const Vec4& a, const Vec4& b) { return sqrt_f(vec2_distance2(a, b)); }

// a at the length `len` (on x, y, z; on x, y with z a's); a zero vector stays zero
inline void vec3_set_length(Vec4& d, const Vec4& a, float len) {
    const float l2 = vec3_length2(a);
    if (vu::bits(l2) == 0) d = Vec4{0.0f, 0.0f, 0.0f, a.w};
    else vec3_scale(d, a, vu::qrsqrt(len, l2));
}
inline void vec2_set_length(Vec4& d, const Vec4& a, float len) {
    const float l2 = vec2_length2(a);
    if (vu::bits(l2) == 0) {
        d = Vec4{0.0f, 0.0f, a.z, a.w};
        return;
    }
    const float q = vu::qrsqrt(len, l2);
    d = Vec4{vu::qmul(a.x, q), vu::qmul(a.y, q), a.z, a.w};
}
// a made no longer than `most`: 1 and d written when it was longer, else 0 and d left alone
inline int32_t vec3_clamp_length(Vec4& d, const Vec4& a, float most) {
    const float len = vec3_length(a);
    if (vu::bits(len) == 0 || vu::positive(vu::qsub(most, len))) return 0;
    vec3_scale(d, a, vu::qdiv(most, len));
    return 1;
}
inline int32_t vec2_clamp_length(Vec4& d, const Vec4& a, float most) {
    const float len = vec2_length(a);
    if (vu::bits(len) == 0 || vu::positive(vu::qsub(most, len))) return 0;
    const float q = vu::qdiv(most, len);
    d = Vec4{vu::qmul(a.x, q), vu::qmul(a.y, q), a.z, a.w};
    return 1;
}
// v off the plane of normal n (made a unit one here); v itself when it leaves the plane already
inline void vec3_reflect(Vec4& d, const Vec4& v, const Vec4& n) {
    const vu::L3 a{vu::qsub(0.0f, v.x), vu::qsub(0.0f, v.y), vu::qsub(0.0f, v.z)};
    vu::L3 u = vu::muls(detail::l3(n), vu::qrsqrt(1.0f, vec3_length2(n)));
    const float t = vu::chsum(vu::cmul3(a, u));
    if (vu::neg(t)) {
        d = v;
        return;
    }
    u = vu::csub3(vu::cmuls(u, t), a);
    d = detail::xyz(vu::cadd3(a, vu::cadd3(u, u)), v.w);
}
// the spheres (x, y, z, w the radius) touch; a point inside one; a point in front of the plane through `at` of normal n
inline int32_t spheres_overlap(const Vec4& a, const Vec4& b) {
    const float r = vu::qadd(a.w, b.w);
    Vec4 d;
    vec3_sub(d, a, b);
    return vu::neg(vu::cmsub(vec3_length2(d), 1.0f, vu::cmul(r, r))) ? 1 : 0;
}
inline int32_t point_in_sphere(const Vec4& p, const Vec4& s) { return vu::positive(vu::csub(vec3_distance2(p, s), vu::qmul(s.w, s.w))) ? 0 : 1; }
inline int32_t in_front_of(const Vec4& p, const Vec4& at, const Vec4& n) {
    Vec4 d;
    vec3_sub(d, p, at);
    return vu::neg(vec3_dot(d, n)) ? 0 : 1;
}
// x, y, z against +-|w|: the six outside bits, +x -x +y -y +z -z
inline int32_t clip_outcode(const Vec4& p) {
    const uint32_t w = vu::bits(p.w);
    const int32_t most = (w & 0x7f800000u) != 0 ? static_cast<int32_t>(w & 0x7fffffffu) : 0x007fffff;
    const float v[3] = {p.x, p.y, p.z};
    int32_t c = 0;
    for (int i = 0; i < 3; ++i) {
        if (static_cast<int32_t>(vu::bits(v[i])) > most) c |= 1 << (2 * i);
        if (static_cast<int32_t>(vu::bits(v[i]) ^ 0x80000000u) > most) c |= 2 << (2 * i);
    }
    return c;
}

// --- packed values
// four shorts, saturated, of a * scale; and back
inline uint64_t vec4_to_s16x4(const Vec4& a, float scale) {
    const float v[4] = {a.x, a.y, a.z, a.w};
    uint64_t o = 0;
    for (int i = 0; i < 4; ++i) o |= static_cast<uint64_t>(static_cast<uint16_t>(std::clamp(vu::ftoi0(vu::qmul(v[i], scale)), -32768, 32767))) << (16 * i);
    return o;
}
inline void s16x4_to_vec4(Vec4& d, uint64_t v) {
    const auto lane = [&](int i) { return static_cast<float>(static_cast<int16_t>(v >> (16 * i))); };
    d = Vec4{lane(0), lane(1), lane(2), lane(3)};
}
// a colour's four bytes as floats, 0 .. 255, and back (the low byte of each lane's integer)
inline void rgba_to_vec(Vec4& d, uint32_t c) {
    d = Vec4{static_cast<float>(c & 0xffu), static_cast<float>((c >> 8) & 0xffu), static_cast<float>((c >> 16) & 0xffu), static_cast<float>(c >> 24)};
}
inline uint32_t vec_to_rgba(const Vec4& a) {
    const auto byte = [](float f, int at) { return (static_cast<uint32_t>(vu::ftoi0(f)) & 0xffu) << at; };
    return byte(a.x, 0) | byte(a.y, 8) | byte(a.z, 16) | byte(a.w, 24);
}
inline uint32_t rgba_lerp(uint32_t a, uint32_t b, float t) {
    const float k = vu::qsub(1.0f, t);
    uint32_t o = 0;
    for (int i = 0; i < 32; i += 8) {
        const float c = vu::qmadd(vu::cmul(static_cast<float>((a >> i) & 0xffu), k), static_cast<float>((b >> i) & 0xffu), t);
        o |= (static_cast<uint32_t>(vu::ftoi0(c)) & 0xffu) << i;
    }
    return o;
}
// a * b / 128 per byte, at most 255
inline uint32_t rgba_mul(uint32_t a, uint32_t b) {
    uint32_t o = 0;
    for (int i = 0; i < 32; i += 8) o |= (std::min(((a >> i) & 0xffu) * ((b >> i) & 0xffu), 0x7fffu) >> 7) << i;
    return o;
}

// the highest bit set (of a negative number, the highest clear), -1 none
inline int32_t highest_bit_index(int32_t v) { return 31 - std::countl_zero(static_cast<uint32_t>(v < 0 ? ~v : v)); }

// --- matrices
inline void mat3_identity(Mat4& m) { m.r[0] = detail::kUnitX, m.r[1] = detail::kUnitY, m.r[2] = detail::kUnitZ; }  // (row 3 left alone)
inline void mat4_identity(Mat4& m) { mat3_identity(m), m.r[3] = detail::kUnitW; }
inline void mat4_scaling(Mat4& m, float s) {
    const float k = vu::qadd(0.0f, s);
    m = Mat4{{Vec4{k, 0.0f, 0.0f, 0.0f}, Vec4{0.0f, k, 0.0f, 0.0f}, Vec4{0.0f, 0.0f, k, 0.0f}, detail::kUnitW}};
}
inline void mat3_copy(Mat4& d, const Mat4& s) {
    const Vec4 a = s.r[0], b = s.r[1], c = s.r[2];
    d.r[0] = a, d.r[1] = b, d.r[2] = c;
}
inline void mat3_copy_affine(Mat4& d, const Mat4& s) { mat3_copy(d, s), d.r[3] = detail::kUnitW; }
inline void mat3_transform(Vec4& d, const Vec4& v, const Mat4& m) { d = detail::rows4(m.r[0], m.r[1], m.r[2], detail::kUnitW, v); }
inline void mat4_transform(Vec4& d, const Vec4& v, const Mat4& m) { d = detail::rows4(m.r[0], m.r[1], m.r[2], m.r[3], v); }
// the rows of b through a (b first, then a)
inline void mat3_mul(Mat4& d, const Mat4& a, const Mat4& b) {
    const Mat4 m = a;
    const Vec4 v[3] = {b.r[0], b.r[1], b.r[2]};
    for (int i = 0; i < 3; ++i) d.r[i] = detail::rows3(m.r[0], m.r[1], m.r[2], v[i]);
}
inline void mat4_mul(Mat4& d, const Mat4& a, const Mat4& b) {
    const Mat4 m = a;
    for (int i = 0; i < 4; ++i) mat4_transform(d.r[i], b.r[i], m);  // (a row read, then a row written, as the original)
}
inline void mat4_add(Mat4& d, const Mat4& a, const Mat4& b) {
    for (int i = 0; i < 4; ++i) vec4_add(d.r[i], a.r[i], b.r[i]);
}
inline void mat4_scale(Mat4& d, const Mat4& a, float s) {
    for (int i = 0; i < 4; ++i) vec4_scale(d.r[i], a.r[i], s);
}

// --- quaternions (x, y, z, w)
inline void quat_mul(Vec4& d, const Vec4& a, const Vec4& b) {
    const vu::L3 p = detail::l3(a), q = detail::l3(b);
    const float dot = vu::hsum(vu::mul3(q, p));
    const vu::L3 v = vu::cadd3(vu::cadd3(vu::muls(q, a.w), vu::muls(p, b.w)), vu::opm(p, q));
    d = detail::xyz(v, vu::csub(vu::qmul(b.w, a.w), dot));
}
// (b turned round when the two are more than half a turn apart)
inline void quat_nlerp(Vec4& d, const Vec4& a, const Vec4& b, float t) {
    const float s = vu::qsub(1.0f, t);
    Vec4 p, q, r;
    vec4_scale(p, a, s);
    vec4_scale(q, b, t);
    vec4_add(r, p, q);
    const float dot = vu::cmadd(vu::cmadd(vu::cadd(vu::cmul(p.y, q.y), vu::cmul(p.x, q.x)), 1.0f, vu::cmul(p.z, q.z)), 1.0f, vu::cmul(p.w, q.w));
    if (vu::neg(dot)) r = Vec4{vu::csub(p.x, q.x), vu::csub(p.y, q.y), vu::csub(p.z, q.z), vu::csub(p.w, q.w)};
    const float l2 = vu::cmadd(vu::cmadd(vu::cadd(vu::cmul(r.x, r.x), vu::cmul(r.y, r.y)), 1.0f, vu::cmul(r.z, r.z)), 1.0f, vu::cmul(r.w, r.w));
    vec4_scale(d, r, vu::qrsqrt(1.0f, l2));
}

// --- a joint's key: a rotation (four shorts / 32768), a scale (x, y, z: unsigned shorts / 4096) and a position (three shorts)
struct Pose {
    Vec4 rotation, scale, position;
};
inline void pose_unpack(Pose& d, const uint64_t key[3]) {
    const auto word = [&](int q, int i) { return static_cast<uint32_t>(static_cast<uint16_t>(key[q] >> (16 * i))); };
    const auto sword = [&](int q, int i) { return static_cast<int32_t>(static_cast<int16_t>(word(q, i))); };
    const auto f15 = [](int32_t v) { return static_cast<float>(v) * (1.0f / 32768.0f); };
    // (the last two's fourth lanes: the integers, not converted, as the original leaves them)
    d = Pose{Vec4{f15(sword(0, 0)), f15(sword(0, 1)), f15(sword(0, 2)), f15(sword(0, 3))},
             Vec4{f15(static_cast<int32_t>(word(1, 0) << 3)), f15(static_cast<int32_t>(word(1, 1) << 3)), f15(static_cast<int32_t>(word(1, 2) << 3)),
                  vu::flt(word(1, 3) << 3)},
             Vec4{static_cast<float>(sword(2, 0)), static_cast<float>(sword(2, 1)), static_cast<float>(sword(2, 2)), vu::flt(static_cast<uint32_t>(sword(2, 3)))}};
}
inline void pose_lerp(Pose& d, const Pose& a, const Pose& b, float t) {
    const float s = vu::qsub(1.0f, t);
    const auto mix = [&](const Vec4& p, const Vec4& q) {
        return Vec4{vu::qmadd(vu::qmul(p.x, s), q.x, t), vu::qmadd(vu::qmul(p.y, s), q.y, t), vu::qmadd(vu::qmul(p.z, s), q.z, t), vu::qmadd(vu::qmul(p.w, s), q.w, t)};
    };
    d = Pose{mix(a.rotation, b.rotation), mix(a.scale, b.scale), mix(a.position, b.position)};
}

}  // namespace RAC_PS2_NS::math
