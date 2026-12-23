// rac/math/trig.cpp: see trig.h. First made by rac1-native-game (its src/game/math/vecmath.cpp), here by the VU's and the FPU's rules
// throughout.
#include <rac/math/trig.h>

namespace RAC_PS2_NS::math {
namespace {

using namespace vu;

// the rotation m applied to the rows a, b, c
void turn(const Vec4 (&m)[3], Vec4& a, Vec4& b, Vec4& c) {
    a = detail::rows3(m[0], m[1], m[2], a);
    b = detail::rows3(m[0], m[1], m[2], b);
    c = detail::rows3(m[0], m[1], m[2], c);
}

// ---- the VU0 micro programs

template <Programs P>
struct Sine;

// RAC1's at 0x192 (the cosine from 0x190, the angles' at 0x1c4), RAC2's: x folded into [-pi/2, pi/2] against pi - x and -pi - x, then the
// terms x, x^3 .. x^9 added one by one
template <>
struct Sine<Programs::First> {
    static constexpr float kHalf = 1.57079625f;  // 0x3fc90fda
    static float of(float x) {
        const float pi = flt(0x40490fdau);
        x = vmax(vmin(x, qsub(pi, x)), qsub(-pi, x));
        const float x2 = qmul(x, x), x3 = qmul(x, x2), x5 = cmul(x3, x2), x7 = cmul(x5, x2), x9 = cmul(x7, x2);
        const float s = cmadd(cmadd(cmadd(qmul(x, 1.0f), x3, flt(0xbe2aaaa4u)), x5, flt(0x3c08873eu)), x7, flt(0xb94fb21du));
        return cmadd(s, x9, flt(0x362e9c14u));
    }
};
// RAC3's at 0x1b6 (the cosine from 0x1b4), Deadlocked's at 0x191 (0x18f): x + c3 x x^2, and x^4 times the rest
template <>
struct Sine<Programs::Second> {
    static constexpr float kHalf = kHalfPi;
    static float of(float x) {
        x = vmax(vmin(x, qmsub(kPi, x, 1.0f)), qmsub(-kPi, x, 1.0f));
        const float x2 = qmul(x, x), x4 = cmul(x2, x2);
        const float rest = qmadd(qmadd(qmul(x, flt(0x3c08873eu)), qmul(x, flt(0xb94fb21fu)), x2), qmul(x, flt(0x362e9c14u)), x4);
        return cmadd(qmadd(qmul(x, 1.0f), qmul(x, flt(0xbe2aaaa4u)), x2), rest, x4);
    }
};

// a lane moved (Second) or added to 0 (First: -0 becomes +0)
template <Programs P>
float put(float v) {
    return P == Programs::First ? cadd(0.0f, v) : v;
}

// the rows of a unit quaternion's rotation, from the products of 2 q and q
void quat_rows_first(const Vec4& q, Vec4& r0, Vec4& r1, Vec4& r2) {
    const L3 t = add3(detail::l3(q), detail::l3(q));
    const L3 w = muls(t, q.w), x = muls(t, q.x);
    const float yy = qmul(t.y, q.y), zy = qmul(t.z, q.y), zz = qmul(t.z, q.z);
    r0 = Vec4{csub(csub(1.0f, yy), zz), csub(x.y, w.z), cadd(x.z, w.y), 0.0f};
    r1 = Vec4{cadd(cadd(0.0f, w.z), x.y), csub(csub(1.0f, x.x), zz), csub(zy, w.x), 0.0f};
    r2 = Vec4{cadd(csub(0.0f, w.y), x.z), cadd(cadd(0.0f, w.x), zy), csub(csub(1.0f, x.x), yy), 0.0f};
}
// RAC3's at 0x1d3: the squares, and the outer product of q * sqrt(2) with itself
void quat_rows_second(const Vec4& q, Vec4& r0, Vec4& r1, Vec4& r2) {
    const auto twice = [](float a) { return qmadd(qmul(a, a), a, a); };
    const float xx = twice(q.x), yy = twice(q.y), zz = twice(q.z), root2 = flt(0x3fb504f3u);
    const float x = qmul(q.x, root2), y = qmul(q.y, root2), z = qmul(q.z, root2), w = qmul(q.w, root2);
    const float yz = cmul(y, z), zx = cmul(z, x), xy = cmul(x, y);
    r0 = Vec4{cmsub(cmsub(1.0f, 1.0f, yy), 1.0f, zz), cmsub(xy, z, w), cadd(0.0f, cmadd(zx, y, w)), 0.0f};
    r1 = Vec4{cmadd(xy, z, w), cmsub(cmsub(1.0f, 1.0f, xx), 1.0f, zz), cmsub(yz, x, w), 0.0f};
    r2 = Vec4{cmsub(zx, y, w), cadd(0.0f, cmadd(yz, x, w)), cmsub(cmsub(1.0f, 1.0f, xx), 1.0f, yy), 0.0f};
}

// the same rotation by columns, as RAC3's macro code makes it to turn vectors
struct Columns {
    L3 c0, c1, c2;
    explicit Columns(const Vec4& q) {
        const L3 t = add3(detail::l3(q), detail::l3(q));
        const L3 w = muls(t, q.w), x = muls(t, q.x);
        const float yy = qmul(t.y, q.y), zy = qmul(t.z, q.y), zz = qmul(t.z, q.z);
        c0 = L3{csub(csub(1.0f, yy), zz), cadd(cadd(0.0f, w.z), x.y), cadd(csub(0.0f, w.y), x.z)};
        c1 = L3{csub(cadd(0.0f, x.y), w.z), csub(csub(1.0f, x.x), zz), cadd(cadd(0.0f, w.x), zy)};
        c2 = L3{cadd(cadd(0.0f, x.z), w.y), csub(cadd(0.0f, zy), w.x), csub(csub(1.0f, x.x), yy)};
    }
    Vec4 turn(const Vec4& v) const { return detail::xyz(madds(madds(muls(c0, v.x), c1, v.y), c2, v.z), v.w); }
};

// the FPU's sine of euler_to_mat4_fpu (x^7's coefficient is the second set's)
float fpu_sine(float x) {
    if (!(x < kHalfPi)) x = fpu::sub(kPi, x);
    else if (x < -kHalfPi) x = fpu::sub(-kPi, x);
    const float x2 = fpu::mul(x, x), x3 = fpu::mul(x, x2), x5 = fpu::mul(x3, x2), x7 = fpu::mul(x5, x2), x9 = fpu::mul(x7, x2);
    const float s = fpu::madd(fpu::madd(fpu::add(x, 0.0f), x3, flt(0xbe2aaaa4u)), x5, flt(0x3c08873eu));
    return fpu::madd(fpu::madd(s, x7, flt(0xb94fb21fu)), x9, flt(0x362e9c14u));
}

}  // namespace

// --- angles

// +- (pi/2 - sqrt(1 - |x|) * a cubic in |x|)
float asin_f(float v) {
    const float sign = v < 0.0f ? -1.0f : 1.0f;
    if (v < 0.0f) v = fpu::abs(v);
    const float v2 = fpu::mul(v, v), v3 = fpu::mul(v, v2);
    const float root = sqrt_f(fpu::sub(1.0f, v));
    const float p = fpu::madd(fpu::madd(fpu::madd(fpu::add(flt(0x3fc90da4u), 0.0f), v, flt(0xbe593484u)), v2, flt(0x3d981627u)), v3, flt(0xbc996e30u));
    return fpu::mul(sign, fpu::sub(kHalfPi, fpu::mul(p, root)));
}

// t = (the smaller - the larger) / (their sum), an odd polynomial of degree 15 in t, then the octant's scale and offset
float atan2_f(float y, float x) {
    constexpr float kHalf = kHalfPi;
    static constexpr float kOctant[8][2] = {{1.0f, 0.0f}, {-1.0f, kHalf}, {-1.0f, 0.0f}, {1.0f, -kHalf}, {-1.0f, kPi}, {1.0f, kHalf}, {1.0f, -kPi}, {-1.0f, -kHalf}};
    const float ay = fpu::abs(y), ax = fpu::abs(x), d = fpu::sub(ay, ax);
    const bool x_larger = neg(d);
    const float lo = x_larger ? ay : ax, hi = x_larger ? ax : ay;
    if (hi <= 0.0f) return 0.0f;
    const float t = fpu::div(fpu::sub(lo, hi), fpu::add(lo, hi));
    const float* const o = kOctant[(x_larger ? 1 : 0) + (neg(x) ? 2 : 0) + (neg(y) ? 4 : 0)];
    const float t2 = cmul(t, t), t4 = cmul(t2, t2), t8 = cmul(t4, t4);
    const float p[4] = {t, cmul(t, t2), cmul(t, t4), cmul(cmul(t, t4), t2)};
    const float q[4] = {cmul(p[0], t8), cmul(p[1], t8), cmul(p[2], t8), cmul(p[3], t8)};
    float s = cadd(cmul(p[0], flt(0x3f7ffff5u)), cmul(p[1], flt(0xbeaaa61cu)));
    s = cadd(s, cmul(p[2], flt(0x3e4c40a6u)));
    s = cadd(s, cmul(p[3], flt(0xbe0e6c63u)));
    s = cadd(s, cmul(q[0], flt(0x3dc577dfu)));
    s = cadd(s, cmul(q[1], flt(0xbd6501c4u)));
    s = cadd(s, cmul(q[2], flt(0x3cb31652u)));
    s = cadd(s, cmul(q[3], flt(0xbb84d7e7u)));
    return fpu::add(fpu::mul(fpu::add(flt(0x3f490fdbu), s), o[0]), o[1]);
}

namespace {
float within_a_turn(float a) {
    if (!(a < kPi)) return fpu::sub(fpu::sub(a, kPi), kPi);
    if (a < -kPi) return fpu::add(fpu::add(a, kPi), kPi);
    return a;
}
}  // namespace
float angle_add(float a, float b) { return within_a_turn(fpu::add(a, b)); }
float angle_sub(float a, float b) { return within_a_turn(fpu::sub(a, b)); }
float angle_dist(float a, float b) {
    const float d = fpu::abs(fpu::sub(a, b));
    return d < kPi ? d : fpu::sub(fpu::add(kPi, kPi), d);
}
float angle_wrap_turns(float a) {
    while (!(a < kPi)) a = fpu::sub(fpu::sub(a, kPi), kPi);
    while (a < -kPi) a = fpu::add(fpu::add(a, kPi), kPi);
    return a;
}
float angle_wrap(float a) {
    const float turns = fpu::add(fpu::mul(a, flt(0x3e22f983u)), 0.5f);
    const int32_t whole = static_cast<int32_t>(static_cast<uint32_t>(fpu::to_int(turns)) - (neg(turns) ? 1u : 0u));
    return fpu::mul(fpu::sub(fpu::sub(turns, fpu::from_int(whole)), 0.5f), flt(0x40c90fdbu));
}
float split_int_frac(float& whole, float v) {
    whole = fpu::from_int(fpu::to_int(v));
    return fpu::sub(v, whole);
}
float fraction(float v) { return fpu::sub(v, fpu::from_int(fpu::to_int(v))); }
float fmod_f(float v, float by) {
    const float n = cadd(0.0f, qdiv(v, by));
    return qmul(csub(n, static_cast<float>(ftoi0(n))), by);
}
float log2_rough(float v) { return fpu::madd(-127.0f, fpu::from_int(static_cast<int32_t>(bits(v))), flt(0x34000000u)); }
int32_t frame_scale_i(int32_t frames, float scale) { return fpu::to_int(fpu::madd(0.5f, fpu::from_int(frames), scale)); }

int32_t timer_tick_f(float& t, float step) {
    if (!(t <= step)) {
        t = fpu::sub(t, step);
        return 0;
    }
    const bool idle = !positive(t);
    t = 0.0f;
    return idle ? -1 : -2;
}

// --- rotations

void euler_to_mat4_fpu(Mat4& d, const Vec4& a) {
    Vec4 r0 = detail::kUnitX, r1 = detail::kUnitY, r2 = detail::kUnitZ;
    const auto sines = [](float v, float& s, float& c) {
        c = cadd(0.0f, fpu_sine(fpu::add(v, kHalfPi)));
        s = fpu_sine(v);
    };
    float s = 0.0f, c = 0.0f;
    const Vec4 angles = a;
    if (bits(angles.z) != 0) {
        sines(angles.z, s, c);
        r0.x = c, r0.y = cadd(0.0f, s);
        r1.y = c, r1.x = csub(0.0f, s);
    }
    if (bits(angles.y) != 0) {
        sines(angles.y, s, c);
        turn({Vec4{c, 0.0f, csub(0.0f, s), 0.0f}, detail::kUnitY, Vec4{cadd(0.0f, s), 0.0f, c, 0.0f}}, r0, r1, r2);
    }
    if (bits(angles.x) != 0) {
        sines(angles.x, s, c);
        turn({detail::kUnitX, Vec4{0.0f, c, cadd(0.0f, s), 0.0f}, Vec4{0.0f, csub(0.0f, s), c, 0.0f}}, r0, r1, r2);
    }
    d = Mat4{{r0, r1, r2, detail::kUnitW}};
}

// by two outer products with q * sqrt(2)
void quat_rotate(Vec4& d, const Vec4& v, const Vec4& q) {
    const float root2 = flt(0x3fb504f3u);
    const L3 p = muls(detail::l3(q), root2), u = detail::l3(v);
    const float w = qmul(q.w, root2);
    const auto cross_add = [](const L3& a, const L3& b, const L3& e, float k) {  // a x b + e * k (opmula, maddaw, opmsub b, a)
        const L3 m = madds(mul3(L3{a.y, a.z, a.x}, L3{b.z, b.x, b.y}), e, k);
        return L3{qmsub(m.x, b.y, a.z), qmsub(m.y, b.z, a.x), qmsub(m.z, b.x, a.y)};
    };
    d = detail::xyz(cross_add(p, cross_add(p, u, u, w), u, 1.0f), v.w);
}
void quat_rotate3(Vec4& d0, Vec4& d1, Vec4& d2, const Vec4& v0, const Vec4& v1, const Vec4& v2, const Vec4& q) {
    const Columns m(q);
    const Vec4 a = m.turn(v0), b = m.turn(v1), c = m.turn(v2);
    d0 = a, d1 = b, d2 = c;
}
void quat_scale_to_mat4(Mat4& d, const Vec4& q, const Vec4& scale, const Vec4& at) {
    Vec4 r0, r1, r2;
    quat_rows_first(q, r0, r1, r2);
    const Vec4 s = scale, t = at;
    vec3_scale(d.r[0], r0, s.x);
    vec3_scale(d.r[1], r1, s.y);
    vec3_scale(d.r[2], r2, s.z);
    d.r[3] = Vec4{t.x, t.y, t.z, 1.0f};
}

void quat_mul_2(Vec4& d, const Vec4& a, const Vec4& b) {
    const L3 p = detail::l3(a), q = detail::l3(b);
    const L3 m = madds(madds(mul3(L3{p.y, p.z, p.x}, L3{q.z, q.x, q.y}), p, b.w), q, a.w);
    const L3 v{qmsub(m.x, q.y, p.z), qmsub(m.y, q.z, p.x), qmsub(m.z, q.x, p.y)};
    const float w = cmsub(cmsub(csub(qmul(a.w, b.w), qmul(p.x, q.x)), 1.0f, qmul(p.y, q.y)), 1.0f, qmul(p.z, q.z));
    d = detail::xyz(v, w);
}

template <Programs P>
float Trig<P>::sin_vu(float a) {
    return Sine<P>::of(a);
}
template <Programs P>
float Trig<P>::cos_vu(float a) {
    return Sine<P>::of(qadd(a, Sine<P>::kHalf));
}

// an angle of zero is passed over
template <Programs P>
void Trig<P>::euler_to_mat3(Mat4& d, const Vec4& angles) {
    Vec4 r0 = detail::kUnitX, r1 = detail::kUnitY, r2 = detail::kUnitZ;
    const float x = clamp(angles.x), y = clamp(angles.y), z = clamp(angles.z);
    if (x != 0.0f) {
        const float s = sin_vu(x), c = cos_vu(x);
        r1.y = cadd(0.0f, c), r1.z = cadd(0.0f, s);
        r2.z = cadd(0.0f, c), r2.y = csub(0.0f, s);
    }
    if (y != 0.0f) {
        const float s = sin_vu(y), c = cos_vu(y);
        turn({Vec4{put<P>(c), 0.0f, csub(0.0f, s), 0.0f}, detail::kUnitY, Vec4{cadd(0.0f, s), 0.0f, cadd(0.0f, c), 0.0f}}, r0, r1, r2);
    }
    if (z != 0.0f) {
        const float s = sin_vu(z), c = cos_vu(z);
        turn({Vec4{put<P>(c), put<P>(s), 0.0f, 0.0f}, Vec4{csub(0.0f, s), cadd(0.0f, c), 0.0f, 0.0f}, detail::kUnitZ}, r0, r1, r2);
    }
    d.r[0] = r0, d.r[1] = r1, d.r[2] = r2;
}

template <Programs P>
void Trig<P>::quat_to_mat3(Mat4& d, const Vec4& q) {
    Vec4 r0, r1, r2;
    if constexpr (P == Programs::First) quat_rows_first(q, r0, r1, r2);
    else quat_rows_second(q, r0, r1, r2);
    d.r[0] = r0, d.r[1] = r1, d.r[2] = r2;
}

// the half angle's sine and cosine from the whole one's: sqrt(2 + 2 |cos|) / 2, and the other by a division
template <Programs P>
void Trig<P>::quat_from_axis_angle(Vec4& d, int32_t axis, float angle) {
    const float s = fpu::neg(sin_vu(angle)), c = cos_vu(angle), c2 = fpu::add(c, c);
    const float root = qsqrt(qadd(fpu::abs(c2), 2.0f));
    const float half = qmul(0.5f, root), other = cadd(0.0f, qdiv(s, cadd(0.0f, root)));
    const float v = neg(c2) ? half : other, w = neg(c2) ? other : half;
    if (axis == 0) d = Vec4{v, 0.0f, 0.0f, w};
    else if (axis == 1) d = Vec4{0.0f, cadd(0.0f, v), 0.0f, w};
    else d = Vec4{0.0f, 0.0f, cadd(0.0f, v), w};
}

template <Programs P>
void Trig<P>::rotate_about(Vec4& d, const Vec4& v, const Vec4& axis, float angle) {
    if (((bits(angle) >> 23) & 0xffu) <= 0x71u) {
        d = v;
        return;
    }
    const float half = qmul(angle, 0.5f);
    Vec4 q;
    vec3_scale(q, axis, qrsqrt(sin_vu(half), vec3_length2(axis)));
    q.w = qmul(1.0f, cos_vu(half));
    d = Columns(q).turn(v);
}

template <Programs P>
void Trig<P>::vec3_lerp(Vec4& d, const Vec4& a, const Vec4& b, float t) {
    const auto lane = [t](float p, float q) {
        if constexpr (P == Programs::First) return qadd(p, qmul(qsub(q, p), t));
        else return qmadd(qmsub(qadd(p, 0.0f), p, t), q, t);
    };
    d = Vec4{lane(a.x, b.x), lane(a.y, b.y), lane(a.z, b.z), a.w};
}

template <Programs P>
void Trig<P>::mat3_transpose(Mat4& d, const Mat4& s) {
    const Vec4 a = s.r[0], b = s.r[1], c = s.r[2];
    const auto lane = [](float v) { return P == Programs::First ? qadd(0.0f, v) : v; };
    d.r[0] = Vec4{lane(a.x), lane(b.x), lane(c.x), 0.0f};
    d.r[1] = Vec4{lane(a.y), lane(b.y), lane(c.y), 0.0f};
    d.r[2] = Vec4{lane(a.z), lane(b.z), lane(c.z), 0.0f};
}

// --- RAC1's and RAC2's overlay helpers (RAC2 L1 0x314a28, 0x3167d8, 0x316748, 0x314d18, 0x316820; RAC1 0x25cef0, -, 0x25fb78,
// 0x25d1d0, 0x25fc08)

void mat_to_quat(Vec4& q, const Mat4& m) {
    const float m00 = m.r[0].x, m11 = m.r[1].y, m22 = m.r[2].z;
    const float tr = fpu::add(fpu::add(m00, m11), m22);
    if (0.0f < tr) {
        const float s = sqrt_f(fpu::add(tr, 1.0f));
        q.w = fpu::mul(s, 0.5f);
        const float k = fpu::div(0.5f, s);
        q.x = fpu::mul(fpu::sub(m.r[2].y, m.r[1].z), k);
        q.y = fpu::mul(fpu::sub(m.r[0].z, m.r[2].x), k);
        q.z = fpu::mul(fpu::sub(m.r[1].x, m.r[0].y), k);
        return;
    }
    const float a[9] = {m00, m.r[0].y, m.r[0].z, m.r[1].x, m11, m.r[1].z, m.r[2].x, m.r[2].y, m22};  // 3 by 3
    static constexpr int32_t next[3] = {1, 2, 0};
    int32_t i = (m00 < m11) ? 1 : 0;
    if (a[i * 4] < m22) i = 2;
    const int32_t j = next[i], k = next[j];
    float out[3] = {q.x, q.y, q.z};
    const float s = sqrt_f(fpu::add(fpu::sub(a[i * 4], fpu::add(a[j * 4], a[k * 4])), 1.0f));
    out[i] = fpu::mul(s, 0.5f);
    const float h = (s == 0.0f) ? s : fpu::div(0.5f, s);
    q.w = fpu::mul(fpu::sub(a[k * 3 + j], a[j * 3 + k]), h);
    out[j] = fpu::mul(fpu::add(a[j * 3 + i], a[i * 3 + j]), h);
    out[k] = fpu::mul(fpu::add(a[k * 3 + i], a[i * 3 + k]), h);
    q.x = out[0], q.y = out[1], q.z = out[2];
}

void quat_from_axis_sin(Vec4& q, const Vec4& axis, float s) {
    vec3_set_length(q, axis, s);
    q.w = sqrt_f(fpu::sub(1.0f, fpu::mul(s, s)));
}

void quat_rotate_product(Vec4& d, const Vec4& v, const Vec4& q) {
    Vec4 c;
    vec3_scale(c, q, -1.0f);
    c.w = q.w;
    const Vec4 p{v.x, v.y, v.z, 0.0f};
    Vec4 t;
    quat_mul(t, q, p);
    quat_mul(d, t, c);
}

template <Programs P>
void Trig<P>::quat_axis_angle(Vec4& q, const Vec4& axis, float angle) {
    const float h = fpu::mul(angle, 0.5f);
    vec3_scale(q, axis, sin_vu(h));
    q.w = cos_vu(h);
}

template <Programs P>
void Trig<P>::vec_rotate_axis(Vec4& d, const Vec4& v, const Vec4& axis, float angle) {
    if (fpu::abs(angle) < flt(0x3727c5acu)) {
        d = v;
        return;
    }
    Vec4 q;
    vec3_set_length(q, axis, 1.0f);
    quat_axis_angle(q, q, angle);
    quat_rotate_product(d, v, q);
}

template struct Trig<Programs::First>;
template struct Trig<Programs::Second>;

}  // namespace RAC_PS2_NS::math
