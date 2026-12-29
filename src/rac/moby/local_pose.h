#pragma once
#include <rac/moby/pose_math.h>
namespace RAC_PS2_NS::moby {
namespace pose {
// blend the joints listed from list to end: (1 - t) * the quadword at +off + t
// * the one at +off + 0x10, xyz into +dst (its w kept); the list end gets a
// dummy entry
inline void pose_blend_list(float t, float tw, uint32_t list, uint32_t end,
                            uint32_t off, uint32_t dst,
                            uint32_t dummy = 0x70001e00u) {
    uint32_t at = list, v0 = ee_read<uint32_t>(at);
    ee_write<uint32_t>(end, dummy);
    if (at == end)
        return;
    Q4 x = lq4(v0 + off), y = lq4(v0 + off + 0x10);
    do {
        Q4 o{};
        for (int i = 0; i < 3; ++i)
            o.v[i] = qmadd(qmul(x.v[i], tw), y.v[i], t);
        const uint32_t w = ee_read<uint32_t>(v0 + dst + 0xc), cur = v0;
        v0 = ee_read<uint32_t>(at + 4);
        at += 4;
        x = lq4(v0 + off);
        y = lq4(v0 + off + 0x10);
        sq3w(cur + dst, o, 0.0f);
        ee_write<uint32_t>(cur + dst + 0xc, w);
    } while (at != end);
}
// key quaternions of two frames (s16 1.15 at ka / kb, 8 bytes per joint)
// blended into the joint records +0, two joints per step: linear, or normalised
// (shorter way) when nlerp is set
inline void pose_keys2(uint32_t ka, uint32_t kb, int32_t n, bool nlerp, float t,
                       float tw) {
    uint32_t r = 0x70000000u - 0x80;
    int32_t c = n;
    do {
        r += 0x80;
        for (uint32_t h = 0; h < 2; ++h) {
            const Q4 qa = key_q(ka + h * 8), qb = key_q(kb + h * 8);
            Q4 o{};
            if (!nlerp) {
                for (int i = 0; i < 4; ++i)
                    o.v[i] = qmadd(qmul(qa.v[i], tw), qb.v[i], t);
            } else {
                o = nlerp_q(scale4(qa, tw, 4), scale4(qb, t, 4));
            }
            sq4(r + h * 0x40, o);
        }
        ka += 0x10;
        kb += 0x10;
        c -= 2;
    } while (c > 0);
}
// key quaternions of one frame into the joint records +0, four joints per step
inline void pose_keys1(uint32_t k, int32_t n) {
    uint32_t r = 0x70000000u - 0x100;
    int32_t c = n;
    do {
        r += 0x100;
        for (uint32_t h = 0; h < 4; ++h)
            sq4(r + h * 0x40, key_q(k + h * 8));
        k += 0x20;
        c -= 4;
    } while (c > 0);
}
// blend layers over the joint records (layer records as moby_pose_blend makes
// them: quaternion, scale, translation -> joint at +0x2c), DMA'd to the
// scratchpad at spr_off; limit (if nonzero) ends a layer at the first joint
// record at or past it
template <class Transfer>
inline void pose_layers(Transfer transfer, uint32_t layer, uint32_t spr_off,
                        uint32_t limit, uint32_t dummy = 0x70001e00u) {
    constexpr uint32_t S = 0x70000000u;
    while (layer != 0) {
        const uint32_t cnt = ee_read<uint16_t>(layer + 2) * 3;
        transfer(spr_off, ee_read<uint32_t>(layer + 0x10), cnt);
        const uint32_t end = S + spr_off + cnt * 16;
        const float t = ee_read<float>(layer + 8), tw = qsub(1.0f, t);
        layer = ee_read<uint32_t>(layer + 0x1c);
        ee_write<uint32_t>(end + 0x2c, dummy);
        uint32_t src = S + spr_off, dst = ee_read<uint32_t>(src + 0x2c);
        Q4 l0 = lq4(src), l1 = lq4(src + 0x10), l2 = lq4(src + 0x20);
        Q4 d0 = lq4(dst), d1 = lq4(dst + 0x10), d2 = lq4(dst + 0x20);
        for (;;) {
            d0 = scale4(d0, tw, 4);
            l0 = scale4(l0, t, 4);
            d1 = scale4(d1, tw, 3);
            if (limit != 0 && static_cast<int32_t>(limit - dst) <= 0)
                break;
            l1 = scale4(l1, t, 3);
            d2 = scale4(d2, tw, 3);
            l2 = scale4(l2, t, 3);
            for (int i = 0; i < 3; ++i) {
                d1.v[i] = qadd(d1.v[i], l1.v[i]);
                d2.v[i] = qadd(d2.v[i], l2.v[i]);
            }
            const Q4 q = nlerp_q(d0, l0);
            const uint32_t w = ee_read<uint32_t>(src + 0x1c),
                           next = ee_read<uint32_t>(src + 0x5c);
            l0 = lq4(src + 0x30);
            l1 = lq4(src + 0x40);
            l2 = lq4(src + 0x50);
            sq4(dst + 0x10, d1);
            sq4(dst + 0x20, d2);
            d0 = lq4(next);
            d1 = lq4(next + 0x10);
            d2 = lq4(next + 0x20);
            if (ee_read<uint32_t>(dst + 0x1c) == 0)
                ee_write<uint32_t>(dst + 0x1c, w);
            sq4(dst, q);
            src += 0x30;
            dst = next;
            if (src == end)
                break;
        }
    }
}
// the per-joint override list from o; limit (if nonzero) skips joint records at
// or past it
inline void pose_overrides(uint32_t o, uint32_t limit) {
    while (o != 0) {
        const uint32_t at = ee_read<uint32_t>(o + 4);
        const uint32_t cur = o;
        o = ee_read<uint32_t>(o + 8);
        if (limit != 0 && static_cast<int32_t>(limit - at) <= 0)
            continue;
        pose_overrides_one(cur, at);
    }
}
} // namespace pose
namespace pose {
// Capture also keeps scales without the high bits and records their type
// for the key encoder. Local evaluation skips these entries.
enum class ScaleMode { Filter, KeepType };
template <ScaleMode mode, class G, class Transfer>
inline uint32_t evaluate_keys(Moby<G> object, Transfer transfer,
                              uint32_t dummy) {
    const Animation<G> anim(object);

    constexpr uint32_t S = 0x70000000u;
    const uint32_t cls = object.class_record();
    const uint32_t fa = anim.frame(0) + 0x10, fb = anim.frame(1) + 0x10;
    const uint32_t n = ee_read<uint8_t>(cls + 8);
    const int32_t sn = static_cast<int32_t>(n);
    const Q4 kZero = {};
    auto rec_at = [](uint32_t a) {
        return 0x70000000u + static_cast<uint32_t>(ee_read<uint8_t>(a + 6)) * 64;
    };
    ee_write<uint64_t>(S + n * 16 + 0x1ff8, 0);
    transfer(0x2000, ee_read<uint32_t>(cls + 0x18), n);
    const int32_t na = ee_read<int16_t>(fa - 0xa),
                  na_rot = ee_read<int16_t>(fa - 6),
                  na_pos = ee_read<int16_t>(fa - 2);
    sq4(S + static_cast<uint32_t>(na) * 16 + 0x2ff0, kZero);
    const Q4 one{{1.0f, 1.0f, 1.0f, 0.0f}};
    uint32_t ia = S - 0x80;
    int32_t ic = sn;
    do {
        sq4(ia + 0x80, one);
        sq4(ia + 0x90, one);
        ia += 0x80;
        sq4(ia + 0x40, one);
        sq4(ia + 0x50, one);
        ic -= 2;
    } while (ic > 0);
    transfer(0x3000, fa, static_cast<uint32_t>(na));
    uint32_t bs = S + 0x2000, br = S - 0x100;
    int32_t bc = sn;
    do {
        br += 0x100;
        bc -= 4;
        for (uint32_t i = 0; i < 4; ++i) {
            const Q4 b = lq4(bs + i * 0x10);
            sq4(br + i * 0x40 + 0x20, b);
            Q4 bw = scale4(b, 1.0f, 3);
            bw.v[3] = 0.0f;
            sq4(br + i * 0x40 + 0x30, bw);
        }
        bs += 0x40;
    } while (bc > 0);
    if (math::vu::bits(anim.elapsed()) != 0) {
        const float t = anim.elapsed(), tw = qsub(1.0f, t);
        const int32_t mix =
            (static_cast<int32_t>(anim.sequence(0)) - anim.sequence(1)) |
            (static_cast<int32_t>(anim.key(0)) + 1 - anim.key(1));
        const int32_t nb = ee_read<int16_t>(fb - 0xa),
                      nb_rot = ee_read<int16_t>(fb - 6),
                      nb_pos = ee_read<int16_t>(fb - 2);
        sq4(S + static_cast<uint32_t>(nb) * 16 + 0x35f0, kZero);
        transfer(0x3600, fb, static_cast<uint32_t>(nb));
        uint32_t lr = S + 0x3c00, lp = S + 0x3d00;
        uint32_t a = S + 0x3000 + n * 8;
        for (int32_t c = na_rot; c > 0; --c, a += 8) {
            if (mode == ScaleMode::Filter && top2(a) == 0)
                continue;
            const uint32_t r = rec_at(a);
            ee_write<uint32_t>(lr, r);
            lr += 4;
            if constexpr (mode == ScaleMode::KeepType)
                ee_write<uint32_t>(r + 0x1c, top2(a) - 1);
            sq3w(r, rot_rec(a), 0.0f);
            ee_write<uint32_t>(r + 0xc, 0xfffffffcu); // joint listed
        }
        if (na_pos != 0) {
            int32_t c = na_pos;
            do {
                const uint32_t r = rec_at(a);
                ee_write<uint32_t>(lp, r);
                lp += 4;
                const uint32_t keep = ee_read<uint32_t>(r + 0x2c);
                sq4(r + 0x20, pos_rec(a));
                ee_write<uint32_t>(r + 0x2c, keep);
                ee_write<uint32_t>(r + 0x3c, 0xfffffffcu);
                a += 8;
            } while (--c > 0);
        }
        a = S + 0x3600 + n * 8;
        for (int32_t c = nb_rot; c > 0;) {
            const uint32_t rec = a;
            a += 8;
            const uint32_t r = rec_at(rec);
            ee_write<uint32_t>(lr, r);
            const uint32_t step = ee_read<uint32_t>(r + 0xc);
            --c;
            if (mode == ScaleMode::Filter && top2(rec) == 0)
                continue;
            sq3w(r + 0x10, rot_rec(rec), 0.0f);
            lr += 4 + step; // a joint frame A already listed is not listed again
            if constexpr (mode == ScaleMode::KeepType)
                ee_write<uint32_t>(r + 0x1c, top2(rec) - 1);
        }
        if (nb_pos != 0) {
            int32_t c = nb_pos;
            do {
                const uint32_t r = rec_at(a);
                ee_write<uint32_t>(lp, r);
                const uint32_t step = ee_read<uint32_t>(r + 0x3c);
                sq4(r + 0x30, pos_rec(a));
                lp += 4 + step;
                a += 8;
            } while (--c > 0);
        }
        pose_blend_list(t, tw, S + 0x3c00, lr, 0, 0x10, dummy);
        pose_blend_list(t, tw, S + 0x3d00, lp, 0x20, 0x20, dummy);
        pose_keys2(S + 0x3000, S + 0x3600, sn, mix != 0, t, tw);
    } else {
        uint32_t a = S + 0x3000 + n * 8;
        for (int32_t c = na_rot; c > 0; --c, a += 8) {
            const uint32_t r = rec_at(a);
            if (mode == ScaleMode::KeepType || top2(a) != 0)
                sq3w(r + 0x10, rot_rec(a), 0.0f);
            if constexpr (mode == ScaleMode::KeepType)
                ee_write<uint32_t>(r + 0x1c, top2(a) - 1);
        }
        if (na_pos != 0) {
            int32_t c = na_pos;
            do {
                const uint32_t r = rec_at(a);
                const uint32_t keep = ee_read<uint32_t>(r + 0x2c);
                sq4(r + 0x20, pos_rec(a));
                ee_write<uint32_t>(r + 0x2c, keep);
                a += 8;
            } while (--c > 0);
        }
        pose_keys1(S + 0x3000, sn);
    }
    return n;
}
} // namespace pose
// 254b58 / 30cd20 / 43d9d8. Evaluate a non-empty local skeleton.
template <class G, class Transfer>
inline void moby_pose_eval(Moby<G> object, Transfer transfer) {
    using namespace pose;
    constexpr uint32_t dummy = 0x70002000u;
    const Animation<G> anim(object);
    evaluate_keys<ScaleMode::Filter>(object, transfer, dummy);
    pose_layers(transfer, anim.layers(), 0x2000, 0, dummy);
    pose_overrides(anim.overrides(), 0);
}
} // namespace RAC_PS2_NS::moby
