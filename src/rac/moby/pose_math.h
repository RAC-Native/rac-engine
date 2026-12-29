#pragma once
#include <rac/math/vu.h>
#include <rac/moby/animation.h>

namespace RAC_PS2_NS::moby {
namespace pose {
using math::vu::neg;
using math::vu::qadd;
using math::vu::qmadd;
using math::vu::qmsub;
using math::vu::qmul;
using math::vu::qrsqrt;
using math::vu::qsub;
struct Q4 {
    float v[4];
};
inline Q4 lq4(uint32_t a) {
    return Q4{{ee_read<float>(a), ee_read<float>(a + 4), ee_read<float>(a + 8),
               ee_read<float>(a + 12)}};
}
inline void sq4(uint32_t a, const Q4 &q) {
    for (uint32_t i = 0; i < 4; ++i)
        ee_write<float>(a + i * 4, q.v[i]);
}
// a joint rotation record (8 bytes): three u16 * 8 as 1.15 fixed point, the
// joint byte at +6
inline Q4 rot_rec(uint32_t a) {
    Q4 q{{0.0f, 0.0f, 0.0f, 0.0f}};
    for (uint32_t i = 0; i < 3; ++i)
        q.v[i] = static_cast<float>(static_cast<int32_t>(
                     static_cast<uint32_t>(ee_read<uint16_t>(a + i * 2)) << 3)) *
                 (1.0f / 32768.0f);
    return q;
}
// a joint translation record: three s16 as integers
inline Q4 pos_rec(uint32_t a) {
    Q4 q{{0.0f, 0.0f, 0.0f, 1.0f}};
    for (uint32_t i = 0; i < 3; ++i)
        q.v[i] = static_cast<float>(ee_read<int16_t>(a + i * 2));
    return q;
}
// a key quaternion: four s16 as 1.15 fixed point
inline Q4 key_q(uint32_t a) {
    Q4 q{};
    for (uint32_t i = 0; i < 4; ++i)
        q.v[i] =
            static_cast<float>(ee_read<int16_t>(a + i * 2)) * (1.0f / 32768.0f);
    return q;
}
inline void sq3w(uint32_t a, const Q4 &q, float w) {
    ee_write<float>(a, q.v[0]);
    ee_write<float>(a + 4, q.v[1]);
    ee_write<float>(a + 8, q.v[2]);
    ee_write<float>(a + 12, w);
}
// The two reductions start in different lanes. Preserve their order
// when the shorter quaternion arc is chosen and normalized.
inline float len4(const Q4 &v) { // vadday.x, vmaddaz.x, vmaddw.x of v * v
    Q4 s{};
    for (int i = 0; i < 4; ++i)
        s.v[i] = qmul(v.v[i], v.v[i]);
    return qmadd(qmadd(qadd(s.v[0], s.v[1]), 1.0f, s.v[2]), 1.0f, s.v[3]);
}
inline float dot4y(const Q4 &a,
                   const Q4 &b) { // vaddax.y, vmaddaz.y, vmaddw.y of a * b
    Q4 p{};
    for (int i = 0; i < 4; ++i)
        p.v[i] = qmul(a.v[i], b.v[i]);
    return qmadd(qmadd(qadd(p.v[1], p.v[0]), 1.0f, p.v[2]), 1.0f, p.v[3]);
}

inline Q4 nlerp_q(const Q4 &a, const Q4 &b) {
    Q4 v{};
    const bool invert = neg(dot4y(a, b));
    for (int i = 0; i < 4; ++i)
        v.v[i] = invert ? qsub(a.v[i], b.v[i]) : qadd(a.v[i], b.v[i]);
    const float factor = qrsqrt(1.0f, len4(v));
    for (auto &x : v.v)
        x = qmul(x, factor);
    return v;
}
inline Q4 scale4(const Q4 &a, float s, int lanes) {
    Q4 o = a;
    for (int i = 0; i < lanes; ++i)
        o.v[i] = qmul(a.v[i], s);
    return o;
}
// rows * parent: r' = p0 * r.x + p1 * r.y + p2 * r.z (+ p3 for the translation
// row)
inline Q4 xform_row(const Q4 p[4], const Q4 &r, bool trans) {
    Q4 o{};
    for (int i = 0; i < 4; ++i) {
        float acc = qmadd(qmul(p[0].v[i], r.v[0]), p[1].v[i], r.v[1]);
        if (!trans) {
            o.v[i] = qmadd(acc, p[2].v[i], r.v[2]);
        } else {
            acc = qmadd(acc, p[2].v[i], r.v[2]);
            o.v[i] = qmadd(acc, p[3].v[i], 1.0f);
        }
    }
    return o;
}
inline uint32_t top2(uint32_t rec) {
    return static_cast<uint32_t>(ee_read<uint64_t>(rec) >> 62);
}
inline void pose_overrides_one(uint32_t cur, uint32_t at) {
    const uint32_t mode = ee_read<uint8_t>(cur + 3);
    Q4 q = lq4(at), sc = lq4(at + 0x10), tr = lq4(at + 0x20);
    const Q4 oq = lq4(cur + 0x10), os = lq4(cur + 0x20), ot = lq4(cur + 0x30);
    if (mode == 0) {
        const float w = qmul(oq.v[3], q.v[3]);
        const float dot = qmadd(qadd(qmul(oq.v[0], q.v[0]), qmul(oq.v[1], q.v[1])),
                                1.0f, qmul(oq.v[2], q.v[2]));
        const float cr[3] = {qmsub(qmul(q.v[1], oq.v[2]), oq.v[1], q.v[2]),
                             qmsub(qmul(q.v[2], oq.v[0]), oq.v[2], q.v[0]),
                             qmsub(qmul(q.v[0], oq.v[1]), oq.v[0], q.v[1])};
        Q4 r = q;
        for (int i = 0; i < 3; ++i)
            r.v[i] = qadd(qadd(qmul(oq.v[i], q.v[3]), qmul(q.v[i], oq.v[3])), cr[i]);
        r.v[3] = qsub(w, dot);
        q = r;
        for (int i = 0; i < 3; ++i) {
            sc.v[i] = qmul(sc.v[i], os.v[i]);
            tr.v[i] = qadd(tr.v[i], ot.v[i]);
        }
    } else {
        const float t = ee_read<float>(cur + 0xc), tw = qsub(1.0f, t);
        const Q4 pa = scale4(q, tw, 4), pb = scale4(oq, t, 4);
        const Q4 s1 = scale4(sc, tw, 3), s2 = scale4(os, t, 3),
                 t1 = scale4(tr, tw, 3), t2 = scale4(ot, t, 3);
        for (int i = 0; i < 3; ++i) {
            sc.v[i] = qadd(s1.v[i], s2.v[i]);
            tr.v[i] = qadd(t1.v[i], t2.v[i]);
        }
        q = nlerp_q(pa, pb);
    }
    sq4(at, q);
    sq4(at + 0x10, sc);
    sq4(at + 0x20, tr);
}
inline void quat_rows(const Q4 &q, Q4 &r0, Q4 &r1, Q4 &r2) {
    Q4 q2{};
    for (int i = 0; i < 4; ++i)
        q2.v[i] = qadd(q.v[i], q.v[i]);
    float a[3], b[3];
    for (int i = 0; i < 3; ++i) {
        a[i] = qmul(q2.v[i], q.v[3]);
        b[i] = qmul(q2.v[i], q.v[0]);
    }
    const float c1 = qmul(q2.v[1], q.v[1]), c2 = qmul(q2.v[2], q.v[1]),
                d2 = qmul(q2.v[2], q.v[2]);
    r0 = Q4{{1.0f, 0.0f, 0.0f, 0.0f}};
    r1 = Q4{{0.0f, 1.0f, 0.0f, 0.0f}};
    r2 = Q4{{0.0f, 0.0f, 1.0f, 0.0f}};
    r1.v[0] = qadd(0.0f, a[2]);
    r2.v[0] = qsub(0.0f, a[1]);
    r2.v[1] = qadd(0.0f, a[0]);
    r0.v[0] = qsub(r0.v[0], c1);
    r1.v[1] = qsub(r1.v[1], b[0]);
    r2.v[2] = qsub(r2.v[2], b[0]);
    r0.v[1] = qsub(b[1], a[2]);
    r0.v[2] = qadd(b[2], a[1]);
    r1.v[2] = qsub(c2, a[0]);
    r1.v[0] = qadd(r1.v[0], b[1]);
    r2.v[0] = qadd(r2.v[0], b[2]);
    r2.v[1] = qadd(r2.v[1], c2);
    r0.v[0] = qsub(r0.v[0], d2);
    r1.v[1] = qsub(r1.v[1], d2);
    r2.v[2] = qsub(r2.v[2], c1);
}
inline bool sign64(uint32_t a) { return (ee_read<uint64_t>(a) >> 63) != 0; }
// End after a flagged joint. A zero flag skips even the end test.
inline void matrices(uint32_t mask) {
    constexpr uint32_t S = 0x70000000u;
    const uint32_t end =
        S + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(
                                      ee_read<uint8_t>(mask + 0x7f))) *
                                  64);
    uint32_t j = S, mp = mask;
    do {
        const int8_t f = static_cast<int8_t>(ee_read<uint8_t>(mp));
        ++mp;
        const uint32_t rec = j;
        j += 0x40;
        if (f == 0)
            continue;
        Q4 r0, r1, r2;
        quat_rows(lq4(rec), r0, r1, r2);
        const uint32_t scaled = ee_read<uint32_t>(rec + 0x1c),
                       par = ee_read<uint32_t>(rec + 0x2c);
        const Q4 sc = lq4(rec + 0x10), tr = lq4(rec + 0x20);
        if (scaled != 0) {
            r0 = scale4(r0, sc.v[0], 3);
            r1 = scale4(r1, sc.v[1], 3);
            r2 = scale4(r2, sc.v[2], 3);
        }
        Q4 p[4] = {Q4{{1.0f, 0.0f, 0.0f, 0.0f}}, Q4{{0.0f, 1.0f, 0.0f, 0.0f}},
                   Q4{{0.0f, 0.0f, 1.0f, 0.0f}}, Q4{{0.0f, 0.0f, 0.0f, 1.0f}}};
        if (par != 0)
            for (uint32_t i = 0; i < 4; ++i)
                p[i] = lq4(par + i * 0x10);
        const Q4 r3 = Q4{
            {qadd(0.0f, tr.v[0]), qadd(0.0f, tr.v[1]), qadd(0.0f, tr.v[2]), 1.0f}};
        sq4(rec, xform_row(p, r0, false));
        sq4(rec + 0x10, xform_row(p, r1, false));
        sq4(rec + 0x20, xform_row(p, r2, false));
        sq4(rec + 0x30, xform_row(p, r3, true));
        if (j == end)
            break;
    } while (true);
}

// Each layer record is blended into its joint in turn.
template <class Transfer>
inline void apply_layers(uint32_t layer, Transfer &transfer) {
    constexpr uint32_t S = 0x70000000u;
    while (layer != 0) {
        const uint32_t cnt = ee_read<uint16_t>(layer + 2) * 3;
        transfer(0x2000, ee_read<uint32_t>(layer + 0x10), cnt);
        const float w = ee_read<float>(layer + 8), ww = qsub(1.0f, w);
        const uint32_t end = S + 0x2000 + cnt * 16;
        layer = ee_read<uint32_t>(layer + 0x1c);
        uint32_t src = S + 0x2000;
        do {
            const uint32_t at = ee_read<uint32_t>(src + 0x2c);
            src += 0x30;
            const Q4 l0 = scale4(lq4(src - 0x30), w, 4),
                     l1 = scale4(lq4(src - 0x20), w, 3),
                     l2 = scale4(lq4(src - 0x10), w, 3);
            const Q4 d0 = scale4(lq4(at), ww, 4);
            Q4 d1 = scale4(lq4(at + 0x10), ww, 3), d2 = scale4(lq4(at + 0x20), ww, 3);
            for (int i = 0; i < 3; ++i) {
                d1.v[i] = qadd(d1.v[i], l1.v[i]);
                d2.v[i] = qadd(d2.v[i], l2.v[i]);
            }
            const Q4 q = nlerp_q(d0, l0);
            sq4(at + 0x10, d1);
            sq4(at + 0x20, d2);
            if (ee_read<uint32_t>(at + 0x1c) == 0)
                ee_write<uint32_t>(at + 0x1c, ee_read<uint32_t>(src - 0x14));
            sq4(at, q);
        } while (src != end);
    }
}

} // namespace pose
} // namespace RAC_PS2_NS::moby
