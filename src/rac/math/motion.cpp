// rac/math/motion.cpp: see motion.h. First made by rac1-native-game (its src/game/ovl), here with the rules of the three games after it.
#include <rac/math/motion.h>

#include <utility>

namespace RAC_PS2_NS::math {
namespace {

using fpu::add;
using fpu::div;
using fpu::madd;
using fpu::mul;
using fpu::neg;
using fpu::sub;

const float kHundredth = vu::flt(0x3c23d70au);

// v held to +-most
float within(float v, float most) {
    if (most < v) return most;
    const float least = neg(most);
    return v < least ? least : v;
}

// the square root of |v|: RAC1 and RAC2 call the VU's, the others use the FPU's, to nearest
template <int kGame>
float root(float v) {
    if constexpr (kGame <= 2) return sqrt_f(v);
    else return fpu::sqrt(v);
}

// 0 at t 0, 1 at t 1
template <class Trig>
float ease(float t) {
    return mul(sub(1.0f, Trig::cos_vu(mul(t, kPi))), 0.5f);
}

// dir 2: the way round that does not pass through the half turn, when the two are on either side of 0
int32_t resolve(int32_t dir, float target, float angle) {
    if (dir != 2) return dir;
    if ((0.0f < target && angle < 0.0f) || (target < 0.0f && 0.0f < angle)) return target < 0.0f ? -1 : 1;
    return 0;
}

}  // namespace

float cubic_interp(float p0, float p1, float p2, float p3, float t) {
    const float before = sub(p0, p1), t2 = mul(t, t), b = sub(sub(p3, p2), before), a = sub(before, b);
    return add(add(add(mul(b, mul(t2, t)), mul(a, t2)), mul(sub(p2, p0), t)), p1);
}
void vec3_cubic_interp(Vec4& d, const Vec4& p1, const Vec4& p2, const Vec4& p0, const Vec4& p3, float t) {
    if (t == 0.0f) d = p1;
    else if (t == 1.0f) d = p2;
    else d = Vec4{cubic_interp(p0.x, p1.x, p2.x, p3.x, t), cubic_interp(p0.y, p1.y, p2.y, p3.y, t), cubic_interp(p0.z, p1.z, p2.z, p3.z, t), 0.0f};
}

float approach_f(float& v, float target, float step) {
    v = add(v, within(sub(target, v), step));
    return fpu::abs(sub(target, v));
}
float approach_i(int32_t& v, int32_t target, int32_t step) {
    const auto minus = [](int32_t a, int32_t b) { return static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b)); };
    int32_t d = minus(target, v);
    if (step < d) d = step;
    else if (d < minus(0, step)) d = minus(0, step);
    v = minus(v, minus(0, d));
    const int32_t rest = minus(target, v);
    return fpu::from_int(rest <= 0 ? minus(0, rest) : rest);
}

int32_t point_in_polygon(const Vec4& p, const Vec4* v, int32_t n) {
    int32_t in = 0;
    for (int32_t i = 0; i < n; ++i) {
        const Vec4 &a = v[i], &b = v[i + 1 == n ? 0 : i + 1];
        if (!((a.y < p.y && p.y <= b.y) || (b.y < p.y && p.y <= a.y))) continue;
        if (add(a.x, mul(div(sub(p.y, a.y), sub(b.y, a.y)), sub(b.x, a.x))) < p.x) in ^= 1;
    }
    return in;
}

float closest_on_segment(Vec4& d, const Vec4& a, const Vec4& b, const Vec4& c) {
    const vu::L3 ab = vu::sub3(detail::l3(b), detail::l3(a)), ac = vu::sub3(detail::l3(c), detail::l3(a));
    const float t = vu::cadd(0.0f, vu::qdiv(vu::hsum(vu::mul3(ab, ac)), vu::hsum(vu::mul3(ab, ab))));
    const float held = vu::vmax(vu::vmin(t, 1.0f), 0.0f);
    d = Vec4{vu::qmadd(vu::qmul(ab.x, held), a.x, 1.0f), vu::qmadd(vu::qmul(ab.y, held), a.y, 1.0f), vu::qmadd(vu::qmul(ab.z, held), a.z, 1.0f), a.w};
    return t;
}

void mat3_normalize_columns(Mat4& m) {
    const auto column = [&m](float Vec4::*lane) {
        Vec4 v{m.r[0].*lane, m.r[1].*lane, m.r[2].*lane, 0.0f};
        vec3_set_length(v, v, 1.0f);
        m.r[0].*lane = v.x, m.r[1].*lane = v.y, m.r[2].*lane = v.z;
    };
    column(&Vec4::x), column(&Vec4::y), column(&Vec4::z);
}

// (row 3 of the turned axes is 0 0 0 1: the fourth coordinate, if asked for, is the difference's)
float local_offset_coord(const Vec4& origin, const Mat4& axes, const Vec4& p, int32_t axis) {
    Mat4 turned;
    Vec4 d;
    math::Trig<Programs::First>::mat3_transpose_affine(turned, axes);
    vec3_sub(d, p, origin);
    mat4_transform(d, d, turned);
    return axis == 0 ? d.x : axis == 1 ? d.y : axis == 2 ? d.z : d.w;
}

void vec_damp_along(Vec4& d, const Vec4& v, const Vec4& direction, float k) {
    Vec4 u;
    vec3_set_length(u, direction, 1.0f);
    vec3_scale(u, u, mul(vec3_dot(u, v), k));
    vec3_sub(d, v, u);
}

uint32_t rgba_pack(float r, float g, float b, float a) {
    const auto byte = [](float v) { return static_cast<uint32_t>(fpu::to_int(mul(v, 255.0f))); };
    return (byte(r) & 0xffu) | (byte(g) & 0xffu) << 8 | (byte(b) & 0xffu) << 16 | byte(a) << 24;
}
void swap3_by_mask(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t mask) {
    if ((mask & 1u) != 0) std::swap(a, b);
    if ((mask & 2u) != 0) std::swap(b, c);
    if ((mask & 4u) != 0) std::swap(c, a);
}
uint32_t color_swap_channels(uint32_t colour, uint32_t mask) {
    uint32_t r = colour & 0xffu, g = (colour >> 8) & 0xffu, b = (colour >> 16) & 0xffu;
    swap3_by_mask(r, g, b, mask);
    return (colour & 0xff000000u) | b << 16 | g << 8 | r;
}

// ---- random numbers

template <int kGame>
int32_t Motion<kGame>::random15(uint32_t& seed) {
    if constexpr (kGame <= 2) seed = seed * 0x41c64e6du + 0x3039u;
    else seed = seed * (kGame == 3 ? 0x343fdu : 0x3343fdu) + 0x269ec3u;
    return static_cast<int32_t>((seed >> 16) & 0x7fffu);
}
// (n 0: the original stops on a trap)
template <int kGame>
int32_t Motion<kGame>::rand_mod(uint32_t& seed, int32_t n) {
    const int32_t r = random15(seed);
    return n == 0 ? r : n == -1 ? 0 : r % n;
}
template <int kGame>
int32_t Motion<kGame>::rand_range(uint32_t& seed, int32_t lo, int32_t hi) {
    const auto n = static_cast<int32_t>(static_cast<uint32_t>(hi) - static_cast<uint32_t>(lo) + 1u);
    return static_cast<int32_t>(static_cast<uint32_t>(rand_mod(seed, n)) + static_cast<uint32_t>(lo));
}
template <int kGame>
float Motion<kGame>::rand_range_f(uint32_t& seed, float lo, float hi) {
    const float r = fpu::from_int(random15(seed));
    return add(lo, mul(mul(r, sub(hi, lo)), 1.0f / 32768.0f));
}
// RAC1 and RAC2: 12 bits of it, in steps of a 4096th
template <int kGame>
float Motion<kGame>::rand_range_signed_f(uint32_t& seed, float lo, float hi) {
    const int32_t r = random15(seed), n = kGame <= 2 ? r & 0xfff : r;
    const float v = add(lo, mul(mul(fpu::from_int(n), sub(hi, lo)), kGame <= 2 ? 1.0f / 4096.0f : 1.0f / 32768.0f));
    return (r & 1) != 0 ? neg(v) : v;
}
template <int kGame>
float Motion<kGame>::rand_angle(uint32_t& seed) {
    const int32_t r = random15(seed);
    return kGame <= 2 ? mul(mul(fpu::from_int((r & 0xfff) - 0x800), kPi), 1.0f / 2048.0f) : mul(mul(fpu::from_int(r - 0x4000), kPi), 1.0f / 16384.0f);
}
template <int kGame>
void Motion<kGame>::rand_dir_scaled(uint32_t& seed, Vec4& d, float lo, float hi) {
    const float yaw = rand_angle(seed), pitch = rand_angle(seed);
    vec_from_spherical(d, rand_range_f(seed, lo, hi), yaw, pitch);
}
template <int kGame>
void Motion<kGame>::rand_sphere_point(uint32_t& seed, Vec4& d, float lo, float hi) {
    const float r = rand_range_f(seed, lo, hi), a = rand_angle(seed), b = rand_angle(seed);
    d.x = mul(mul(Trig::cos_vu(a), Trig::sin_vu(b)), r);
    d.y = mul(mul(Trig::sin_vu(a), Trig::sin_vu(b)), r);
    d.z = mul(Trig::cos_vu(b), r);
}

// ---- curves

template <int kGame>
void Motion<kGame>::vec_from_spherical(Vec4& d, float length, float yaw, float pitch) {
    const float flat = Trig::cos_vu(pitch);
    d.x = mul(mul(Trig::cos_vu(yaw), length), flat);
    d.y = mul(mul(Trig::sin_vu(yaw), length), flat);
    d.z = mul(Trig::sin_vu(pitch), length);
}
template <int kGame>
void Motion<kGame>::quat_from_euler(Vec4& d, const Vec4& angles) {
    Vec4 x, y, z;
    Trig::quat_from_axis_angle(x, 0, angles.x);
    Trig::quat_from_axis_angle(y, 1, angles.y);
    Trig::quat_from_axis_angle(z, 2, angles.z);
    quat_mul(d, x, y);
    quat_mul(d, d, z);
}
template <int kGame>
float Motion<kGame>::cos_ease(float a, float b, float t) {
    return t == 0.0f ? a : t == 1.0f ? b : add(a, mul(sub(b, a), ease<Trig>(t)));
}
template <int kGame>
float Motion<kGame>::angle_cos_ease(float a, float b, float t) {
    return angle_add(a, mul(angle_sub(b, a), ease<Trig>(t)));
}
template <int kGame>
void Motion<kGame>::angles_cos_ease(Vec4& d, const Vec4& a, const Vec4& b, float t) {
    const float s = ease<Trig>(t);
    d.x = angle_add(a.x, mul(angle_sub(b.x, a.x), s));
    d.y = angle_add(a.y, mul(angle_sub(b.y, a.y), s));
    d.z = angle_add(a.z, mul(angle_sub(b.z, a.z), s));
}
template <int kGame>
void Motion<kGame>::vec3_cos_ease(Vec4& d, const Vec4& a, const Vec4& b, float t) {
    if (t == 0.0f || t == 1.0f) {
        d = t == 0.0f ? a : b;
        return;
    }
    Vec4 ab;
    vec3_sub(ab, b, a);
    vec3_scale(ab, ab, ease<Trig>(t));
    vec3_add(d, a, ab);
}
template <int kGame>
int32_t Motion<kGame>::solve_quadratic(float& hi, float& lo, float a, float b, float c) {
    const float disc = sub(mul(b, b), mul(mul(a, 4.0f), c)), a2 = add(a, a);
    if (disc == 0.0f) {
        hi = div(neg(b), a2);
        return 1;
    }
    const float r = root<kGame>(fpu::abs(disc)), p = div(add(neg(b), r), a2), q = div(sub(neg(b), r), a2);
    hi = p < q ? q : p, lo = p < q ? p : q;
    return 0.0f < disc ? 2 : 0;
}

// ---- angles by a way round

// (RAC2's whole turn and 0.1 degrees are a unit or two in the last place larger)
template <int kGame>
float Motion<kGame>::turn_diff(int32_t dir, float a, float b) {
    const float d = angle_sub(a, b), turn = vu::flt(kGame == 2 ? 0x40c90fdcu : 0x40c90fdbu);
    if (dir == 0 || 0.0f < mul(d, fpu::from_int(dir))) return d;
    if (fpu::abs(d) <= vu::flt(kGame == 2 ? 0x3ae4c38au : 0x3ae4c388u)) return 0.0f;
    return 0.0f < d ? sub(d, turn) : add(d, turn);
}
template <int kGame>
float Motion<kGame>::turn_towards(float& angle, int32_t dir, float target, float step) {
    angle = angle_add(angle, within(turn_diff(dir, target, angle), step));
    return turn_diff(dir, target, angle);
}

// ---- springs

// from RAC2 on the speed is held to the distance before the pull too
template <int kGame>
void Motion<kGame>::spring_step(float& speed, float to_go, float k, float damp, float vmax) {
    spring_step_bound(speed, to_go, k, damp, vmax);
}
template <int kGame>
float Motion<kGame>::spring_step_bound(float& speed, float to_go, float k, float damp, float vmax) {
    float v = speed;
    const float most = fpu::abs(to_go);
    if constexpr (kGame >= 2) v = within(v, most);
    v = add(v, sub(mul(k, to_go), mul(damp, v)));
    if (0.0f < vmax) v = within(v, vmax);
    speed = within(v, most);
    return most < v ? most : neg(most);
}
template <int kGame>
float Motion<kGame>::spring_to(float& v, float& speed, float target, float k, float damp, float vmax) {
    spring_step(speed, sub(target, v), k, damp, vmax);
    v = add(v, speed);
    const float rest = sub(target, v);
    if (!(fpu::abs(rest) < mul(vmax, kHundredth))) return rest;
    v = target;
    return speed = 0.0f;
}
template <int kGame>
float Motion<kGame>::spring_angle(float& angle, float& speed, int32_t dir, float target, float k, float damp, float vmax) {
    dir = resolve(dir, target, angle);
    spring_step(speed, turn_diff(dir, target, angle), k, damp, vmax);
    angle = angle_add(angle, speed);
    const float rest = turn_diff(dir, target, angle);
    if (!(fpu::abs(rest) < mul(vmax, kHundredth))) return rest;
    angle = target;
    return speed = 0.0f;
}
template <int kGame>
float Motion<kGame>::spring_vec(Vec4& p, const Vec4& target, float& speed, float k, float damp, float vmax) {
    Vec4 d;
    vec3_sub(d, target, p);
    const float far = vec3_length(d);
    spring_step(speed, far, k, damp, vmax);
    vec3_set_length(d, d, speed);
    vec3_add(p, p, d);
    const float rest = sub(far, speed);
    if (!(fpu::abs(rest) < mul(vmax, kHundredth))) return rest;
    p = target;
    return speed = 0.0f;
}
// (RAC2 multiplies by the inverse of the 9 degrees, the others divide by them)
template <int kGame>
float Motion<kGame>::angle_seek_rate(float& speed, float angle, float target, float k, float damp, float vmax) {
    const float gap = angle_sub(target, angle);
    const float pull = within(kGame == 2 ? mul(gap, vu::flt(0x40cbb7e3u)) : div(gap, vu::flt(0x3e20d97cu)), 1.0f);
    float v = add(speed, sub(mul(k, pull), mul(damp, speed)));
    if (vmax != 0.0f) v = within(v, vmax);
    speed = within(v, fpu::abs(gap));
    return angle_add(angle, speed);
}

// ---- brought to rest on the target

namespace {
// The speed for `to_go`, in the target's direction already: braked when it would not stop in time, else brought to the fastest it still
// can stop from. `faster` is how the speed goes to that one
template <int kGame, class Faster>
void steer(float& speed, float to_go, float brake, float vmax, const Faster& faster) {
    const float far = fpu::abs(to_go), stop = mul(div(mul(speed, speed), brake), 0.5f);
    if (far < stop) {
        approach_f(speed, 0.0f, stop < add(far, fpu::abs(speed)) ? brake : mul(brake, vu::flt(0x3f8ccccdu)));
        return;
    }
    float top = root<kGame>(mul(add(brake, brake), to_go));
    if (vmax < top) top = vmax;
    faster(to_go < 0.0f ? neg(top) : top);
}
// (from RAC2 on, the speed the other way is not stopped at 0)
float braked(float speed, float brake) { return speed < 0.0f ? add(speed, brake) : sub(speed, brake); }
}  // namespace

template <int kGame>
float Motion<kGame>::seek_1d(float& v, float& speed, float target, float turn, float brake, float vmax) {
    const float to_go = sub(target, v);
    if (kGame >= 2 && speed == 0.0f && to_go == 0.0f) return 0.0f;
    if (!(0.0f <= mul(speed, to_go)) || (kGame == 1 && to_go == 0.0f)) {
        if constexpr (kGame == 1) approach_f(speed, 0.0f, brake);
        else speed = braked(speed, brake);
        v = add(v, speed);
        return speed;
    }
    steer<kGame>(speed, to_go, brake, vmax, [&](float top) { approach_f(speed, top, turn); });
    if (fpu::abs(speed) < fpu::abs(to_go)) {
        v = add(v, speed);
        return speed;
    }
    v = target;
    if constexpr (kGame == 4) speed = to_go;
    return to_go;
}

template <int kGame>
float Motion<kGame>::yaw_seek(float& angle, float& speed, int32_t dir, float target, float turn, float brake, float vmax) {
    if constexpr (kGame >= 2) dir = resolve(dir, target, angle);
    else dir = 0;
    const float to_go = turn_diff(dir, target, angle);
    if (kGame >= 2 && speed == 0.0f && to_go == 0.0f) return 0.0f;
    float left = 0.0f;
    if (!(0.0f <= mul(speed, to_go)) || (kGame == 1 && to_go == 0.0f)) {
        if constexpr (kGame == 1) turn_towards(speed, 0, 0.0f, brake);
        else speed = braked(speed, brake);
        angle = angle_add(speed, angle);
        left = speed;
    } else {
        steer<kGame>(speed, to_go, brake, vmax, [&](float top) { turn_towards(speed, 0, top, turn); });
        const bool there = !(fpu::abs(speed) < fpu::abs(to_go));
        angle = there ? target : angle_add(speed, angle);
        left = there ? to_go : speed;
    }
    return kGame == 4 ? turn_diff(dir, target, angle) : left;  // (Deadlocked's: what is left to go)
}

template struct Motion<1>;
template struct Motion<2>;
template struct Motion<3>;
template struct Motion<4>;

}  // namespace RAC_PS2_NS::math
