#pragma once
#include <rac/moby/pose_math.h>

namespace RAC_PS2_NS::moby {

// 254108 / 30c2c0 / 43cf90. The scratchpad contains 64 bytes per joint.
// Its scale and translation slots also carry the links for interpolating
// sparse frame records. Keep those links alive through the blend.
template <class G, class Transfer>
inline void moby_pose_matrices_masked(Moby<G> object, uint32_t mask,
                                      uint32_t tags, Transfer transfer) {
    using namespace pose;
    const uint32_t S = 0x70000000u;
    const uint32_t cls = object.class_record();
    const Animation<G> animation(object);
    const uint32_t n = ee_read<uint8_t>(cls + 8);
    if (n == 0)
        return;
    const uint32_t fa = animation.frame(0) + 0x10, fb = animation.frame(1) + 0x10;
    const uint32_t blend = math::vu::bits(animation.elapsed());
    const int32_t na = ee_read<int16_t>(fa - 0xa);
    const uint32_t nb = ee_read<uint16_t>(fb - 0xa);
    ee_write<uint16_t>(tags, n);
    ee_write<uint16_t>(tags + 2, 0x3000);
    ee_write<uint32_t>(tags + 4, ee_read<uint32_t>(cls + 0x18));
    ee_write<uint16_t>(tags + 0x12, 0x3000);
    ee_write<uint16_t>(tags + 0x10, static_cast<uint16_t>(na));
    ee_write<uint32_t>(tags + 0x14, fa);
    ee_write<uint32_t>(tags + 0x24, fb);
    ee_write<uint32_t>(tags + 0x20, nb);
    if (blend == 0)
        ee_write<uint16_t>(tags + 0x12, 0);
    const uint32_t ka = S + 0x2000 + n * 16,
                   kb = ka + static_cast<uint32_t>(na) * 16, kend = kb + nb * 16;
    ee_write<uint32_t>(ka - 4, 0xffffffffu);
    ee_write<uint32_t>(kb - 4, 0xffffffffu);
    ee_write<uint32_t>(kend - 4, 0xffffffffu);
    // the chain: bind pose (n), frame A (na) and, when blending, frame B (nb),
    // back to back
    if constexpr (requires { transfer.chain(tags); }) {
        transfer.chain(tags);
    } else {
        transfer(0x2000, ee_read<uint32_t>(cls + 0x18), n);
        transfer(ka - S, fa, static_cast<uint32_t>(na));
        if (blend != 0)
            transfer(kb - S, fb, nb);
    }
    const int32_t na_rot = ee_read<int16_t>(fa - 6),
                  na_pos = ee_read<int16_t>(fa - 2),
                  nb_rot = ee_read<int16_t>(fb - 6),
                  nb_pos = ee_read<int16_t>(fb - 2);
    const Q4 one{{1.0f, 1.0f, 1.0f, 0.0f}};
    for (uint32_t r = S; r != S + n * 64; r += 0x40) {
        sq4(r, one);
        sq4(r + 0x10, one);
    }
    const int32_t d =
        ((static_cast<int32_t>(animation.key(1)) - animation.key(0)) & 0xfffe) +
        (static_cast<int32_t>(animation.sequence(0)) - animation.sequence(1));
    const bool linear = d == 0;
    uint32_t bs = S + 0x2000, br = S - 0x100;
    int32_t bc = static_cast<int32_t>(n);
    do {
        br += 0x100;
        bc -= 4;
        const Q4 b[4] = {lq4(bs), lq4(bs + 0x10), lq4(bs + 0x20), lq4(bs + 0x30)};
        for (uint32_t i = 0; i < 4; ++i) {
            sq4(br + i * 0x40 + 0x20, b[i]);
            Q4 w = b[i];
            w.v[3] = qmul(w.v[3], 0.0f);
            sq4(br + i * 0x40 + 0x30, w);
        }
        bs += 0x40;
    } while (bc > 0);
    const float t = animation.elapsed(), tw = qsub(1.0f, t);
    const int32_t count = ee_read<uint8_t>(mask + 0x7f);
    sq4(S + 0x2000, Q4{});
    if (blend != 0) {
        // frame A: rotations (records with the top bit set) and translations into
        // linked lists
        uint32_t a = ka + n * 8, tail = S + 0x1ff4;
        for (int32_t c = na_rot; c != 0;) {
            const uint32_t rec = a;
            --c;
            a += 8;
            if (!sign64(rec))
                continue;
            const uint32_t r =
                S + static_cast<uint32_t>(ee_read<uint8_t>(rec + 6)) * 64;
            ee_write<uint32_t>(tail + 0xc, r);
            tail = r;
            ee_write<uint32_t>(r + 0x1c, top2(rec) - 1);
            sq3w(r, rot_rec(rec), 0.0f);
        }
        uint32_t ptail = S + 0x1fc8;
        for (int32_t c = na_pos; c != 0; --c, a += 8) {
            const uint32_t r =
                S + static_cast<uint32_t>(ee_read<uint8_t>(a + 6)) * 64;
            const uint32_t keep = ee_read<uint32_t>(r + 0x2c);
            ee_write<uint32_t>(ptail + 0x3c, r);
            ptail = r;
            sq3w(r + 0x20, pos_rec(a), 0.0f);
            ee_write<uint32_t>(r + 0x2c, keep);
        }
        ee_write<uint32_t>(ptail + 0x3c, 0);
        // frame B: joints not yet listed are appended
        a = kb + n * 8;
        for (int32_t c = nb_rot; c != 0;) {
            const uint32_t rec = a;
            --c;
            a += 8;
            const uint32_t r =
                S + static_cast<uint32_t>(ee_read<uint8_t>(rec + 6)) * 64;
            const uint32_t next = ee_read<uint32_t>(r + 0xc);
            if (!sign64(rec))
                continue;
            Q4 q = rot_rec(rec);
            q.v[3] = 0.0f;
            sq4(r + 0x10, q);
            ee_write<uint32_t>(r + 0x1c, top2(rec) - 1);
            if (next != 0)
                continue;
            ee_write<uint32_t>(tail + 0xc, r);
            tail = r;
            ee_write<uint32_t>(tail + 0xc, 0);
        }
        for (int32_t c = nb_pos; c != 0; --c, a += 8) {
            const uint32_t r =
                S + static_cast<uint32_t>(ee_read<uint8_t>(a + 6)) * 64;
            const uint32_t next = ee_read<uint32_t>(r + 0x3c);
            sq3w(r + 0x30, pos_rec(a), 0.0f);
            ee_write<uint32_t>(r + 0x3c, next);
            if (next != 0)
                continue;
            ee_write<uint32_t>(ptail + 0x3c, r);
            ptail = r;
            ee_write<uint32_t>(ptail + 0x3c, 0);
        }
        for (uint32_t r = ee_read<uint32_t>(S + 0x2000); r != 0;) {
            const Q4 x = lq4(r), y = lq4(r + 0x10);
            Q4 o = y;
            for (int i = 0; i < 3; ++i)
                o.v[i] = qmadd(qmul(x.v[i], tw), y.v[i], t);
            const uint32_t next = ee_read<uint32_t>(r + 0xc);
            sq4(r + 0x10, o);
            r = next;
        }
        for (uint32_t r = ee_read<uint32_t>(S + 0x2004); r != 0;) {
            const Q4 x = lq4(r + 0x20), y = lq4(r + 0x30);
            Q4 o = x;
            for (int i = 0; i < 3; ++i)
                o.v[i] = qmadd(qmul(x.v[i], tw), y.v[i], t);
            const uint32_t next = ee_read<uint32_t>(r + 0x3c);
            sq4(r + 0x20, o);
            r = next;
        }
        // key quaternions, two joints per step
        uint32_t qa = ka, qb = kb, r = S - 0x80;
        for (int32_t c = count; c > 0; c -= 2, qa += 0x10, qb += 0x10) {
            r += 0x80;
            for (uint32_t h = 0; h < 2; ++h) {
                const Q4 A = key_q(qa + h * 8), B = key_q(qb + h * 8);
                Q4 o{};
                if (linear) {
                    for (int i = 0; i < 4; ++i)
                        o.v[i] = qmadd(qmul(A.v[i], tw), B.v[i], t);
                } else {
                    const float dt = dot4y(A, B);
                    for (int i = 0; i < 4; ++i) {
                        const float acc = qmul(A.v[i], tw);
                        o.v[i] = neg(dt) ? qmadd(acc, qmul(B.v[i], -1.0f), t)
                                         : qmadd(acc, B.v[i], t);
                    }
                    const float q = qrsqrt(1.0f, len4(o));
                    for (int i = 0; i < 4; ++i)
                        o.v[i] = qmul(o.v[i], q);
                }
                sq4(r + h * 0x40, o);
            }
        }
    } else {
        uint32_t a = ka + n * 8;
        for (int32_t c = na_rot; c != 0;) {
            const uint32_t rec = a;
            --c;
            a += 8;
            if (!sign64(rec))
                continue;
            const uint32_t r =
                S + static_cast<uint32_t>(ee_read<uint8_t>(rec + 6)) * 64;
            sq3w(r + 0x10, rot_rec(rec), 0.0f);
            ee_write<uint32_t>(r + 0x1c, top2(rec) - 1);
        }
        for (int32_t c = na_pos; c != 0; --c, a += 8) {
            const uint32_t r =
                S + static_cast<uint32_t>(ee_read<uint8_t>(a + 6)) * 64;
            const uint32_t keep = ee_read<uint32_t>(r + 0x2c);
            const Q4 w1 = Q4{{0.0f, 0.0f, 0.0f, 1.0f}};
            sq4(r + 0x30, w1);
            sq4(r + 0x20, pos_rec(a));
            ee_write<uint32_t>(r + 0x2c, keep);
        }
        uint32_t qa = ka, r = S - 0x80;
        for (int32_t c = count; c > 0; c -= 2, qa += 0x10) {
            r += 0x80;
            sq4(r, key_q(qa));
            sq4(r + 0x40, key_q(qa + 8));
        }
    }
    apply_layers(animation.layers(), transfer);
    // overrides; each marks its joint scaled (+0x1c = 1)
    for (uint32_t o = animation.overrides(); o != 0;) {
        const uint32_t at = ee_read<uint32_t>(o + 4);
        const uint32_t next = ee_read<uint32_t>(o + 8);
        pose_overrides_one(o, at);
        ee_write<uint32_t>(at + 0x1c, 1);
        o = next;
    }
    matrices(mask);
}

} // namespace RAC_PS2_NS::moby
