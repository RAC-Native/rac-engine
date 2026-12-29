#pragma once
#include <rac/moby/local_pose.h>
namespace RAC_PS2_NS::moby {
// 2531e0 / 30b358 / 43c028. The caller supplies the two saved quadwords
// for the scratchpad. A negative output keeps matrices, zero compacts the
// translations in place, a positive address also receives a copy.
template <class G, class Transfer>
inline uint32_t moby_pose_matrices(Moby<G> object, int32_t n, int32_t out,
                                   const uint64_t (&saved)[4],
                                   Transfer transfer) {
    using namespace pose;
    const Animation<G> anim(object);

    // The collision cache keeps the halfword left by the last key iteration.
    uint32_t a3 = 0;
    auto sx16 = [](uint32_t a) {
        return static_cast<uint32_t>(static_cast<int32_t>(ee_read<int16_t>(a)));
    };
    constexpr uint32_t S = 0x70000000u;
    for (unsigned i = 0; i < 4; ++i)
        ee_write<uint64_t>(S + 0x3700 + i * 8, saved[i]);
    const uint32_t cls = object.class_record();
    const uint32_t fa = anim.frame(0) + 0x10, fb = anim.frame(1) + 0x10;
    const uint32_t un = static_cast<uint32_t>(n);
    const Q4 kZero = {};
    ee_write<uint32_t>(S + 0x3720, static_cast<uint32_t>(out));
    ee_write<uint64_t>(S + un * 16 + 0x2ff8, 0);
    transfer(0x3000, ee_read<uint32_t>(cls + 0x18), un);
    const int32_t na = ee_read<int16_t>(fa - 0xa),
                  na_rot = ee_read<int16_t>(fa - 6),
                  na_pos = ee_read<int16_t>(fa - 2);
    const uint32_t key_bytes =
        static_cast<uint32_t>(ee_read<uint8_t>(cls + 8)) * 8;
    sq4(S + static_cast<uint32_t>(na) * 16 + 0x1ff0, kZero);
    ee_write<uint32_t>(S + 0x3728, key_bytes);
    const Q4 one{{1.0f, 1.0f, 1.0f, 0.0f}};
    uint32_t ia = S - 0x80;
    int32_t ic = n;
    do {
        sq4(ia + 0x80, one);
        sq4(ia + 0x90, one);
        ia += 0x80;
        sq4(ia + 0x40, one);
        sq4(ia + 0x50, one);
        ic -= 2;
    } while (ic > 0);
    transfer(S + 0x2000, fa, static_cast<uint32_t>(na));
    uint32_t bs = S + 0x3000, br = S - 0x100;
    int32_t bc = n;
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
    auto joint =
        [un](uint32_t rec) -> uint32_t { // record's joint, or 0 when out of range
        const int32_t j = ee_read<uint8_t>(rec + 6);
        return static_cast<int32_t>(un) - j > 0
                   ? 0x70000000u + static_cast<uint32_t>(j) * 64
                   : 0u;
    };
    if (math::vu::bits(anim.elapsed()) != 0) {
        const float t = anim.elapsed(), tw = qsub(1.0f, t);
        const int32_t mix =
            (static_cast<int32_t>(anim.sequence(0)) - anim.sequence(1)) |
            (static_cast<int32_t>(anim.key(0)) + 1 - anim.key(1));
        ee_write<uint32_t>(S + 0x3724, static_cast<uint32_t>(mix));
        const int32_t nb = ee_read<int16_t>(fb - 0xa),
                      nb_rot = ee_read<int16_t>(fb - 6),
                      nb_pos = ee_read<int16_t>(fb - 2);
        sq4(S + static_cast<uint32_t>(nb) * 16 + 0x25f0, kZero);
        transfer(S + 0x2600, fb, static_cast<uint32_t>(nb));
        uint32_t lr = S + 0x2c00, lp = S + 0x2d00;
        uint32_t a = S + 0x2000 + ee_read<uint32_t>(S + 0x3728);
        uint32_t ap = a + static_cast<uint32_t>(na_rot) * 8;
        for (int32_t c = na_rot; c > 0; --c, a += 8) {
            const uint32_t r = joint(a);
            if (r == 0)
                break;
            if (top2(a) == 0)
                continue;
            ee_write<uint32_t>(lr, r);
            lr += 4;
            sq3w(r, rot_rec(a), 0.0f);
            ee_write<uint32_t>(r + 0xc, 0xfffffffcu); // joint listed
        }
        for (int32_t c = na_pos; c > 0; --c, ap += 8) {
            const uint32_t r = joint(ap);
            if (r == 0)
                break;
            ee_write<uint32_t>(lp, r);
            lp += 4;
            const uint32_t keep = ee_read<uint32_t>(r + 0x2c);
            sq4(r + 0x20, pos_rec(ap));
            ee_write<uint32_t>(r + 0x2c, keep);
            ee_write<uint32_t>(r + 0x3c, 0xfffffffcu);
        }
        a = S + 0x2600 + ee_read<uint32_t>(S + 0x3728);
        ap = a + static_cast<uint32_t>(nb_rot) * 8;
        if (nb_rot != 0) {
            for (int32_t c = nb_rot; c > 0; a += 8) {
                const uint32_t r = joint(a);
                if (r == 0)
                    break;
                ee_write<uint32_t>(lr, r);
                const uint32_t step = ee_read<uint32_t>(r + 0xc);
                --c;
                if (top2(a) == 0)
                    continue;
                sq3w(r + 0x10, rot_rec(a), 0.0f);
                lr += 4 + step; // a joint frame A already listed is not listed again
                if (c == 0)
                    break;
            }
        }
        for (int32_t c = nb_pos; c > 0; --c, ap += 8) {
            const uint32_t r = joint(ap);
            if (r == 0)
                break;
            ee_write<uint32_t>(lp, r);
            const uint32_t step = ee_read<uint32_t>(r + 0x3c);
            sq4(r + 0x30, pos_rec(ap));
            lp += 4 + step;
        }
        pose_blend_list(t, tw, S + 0x2c00, lr, 0, 0x10);
        pose_blend_list(t, tw, S + 0x2d00, lp, 0x20, 0x20);
        const uint32_t k2 = static_cast<uint32_t>(
            n > 2 ? (n + 1) / 2 : 1); // do-while, 2 joints a pass
        a3 = ee_read<uint32_t>(S + 0x3724) != 0
                 ? sx16(S + 0x2600 + 0x10 * k2)
                 : sx16(S + 0x2600 + 0x10 * (k2 - 1));
        pose_keys2(S + 0x2000, S + 0x2600, n, ee_read<uint32_t>(S + 0x3724) != 0, t,
                   tw);
    } else {
        uint32_t a = S + 0x2000 + ee_read<uint32_t>(S + 0x3728);
        uint32_t ap = a + static_cast<uint32_t>(na_rot) * 8;
        for (int32_t c = na_rot; c > 0; --c, a += 8) {
            const uint32_t r = joint(a);
            if (r == 0)
                break;
            if (top2(a) != 0)
                sq3w(r + 0x10, rot_rec(a), 0.0f);
        }
        for (int32_t c = na_pos; c > 0; --c, ap += 8) {
            const uint32_t r = joint(ap);
            if (r == 0)
                break;
            const uint32_t keep = ee_read<uint32_t>(r + 0x2c);
            sq4(r + 0x20, pos_rec(ap));
            ee_write<uint32_t>(r + 0x2c, keep);
        }
        const uint32_t k4 = static_cast<uint32_t>(
            n > 4 ? (n + 3) / 4 : 1); // do-while, 4 joints a pass
        a3 = sx16(S + 0x2000 + 0x20 * (k4 - 1) + 0x10);
        pose_keys1(S + 0x2000, n);
    }
    pose_layers(transfer, anim.layers(), 0x2000, S + un * 64);
    pose_overrides(anim.overrides(), S + un * 64);
    // quaternion + scale + translation -> matrix, times the parent matrix (record
    // +0x2c)
    const uint32_t end = S + un * 64;
    ee_write<uint32_t>(end + 0x2c, S);
    Q4 par[4] = {Q4{{1.0f, 0.0f, 0.0f, 0.0f}}, Q4{{0.0f, 1.0f, 0.0f, 0.0f}},
                 Q4{{0.0f, 0.0f, 1.0f, 0.0f}}, Q4{{0.0f, 0.0f, 0.0f, 1.0f}}};
    uint32_t j = S;
    do {
        const Q4 q = lq4(j);
        Q4 r0, r1, r2;
        quat_rows(q, r0, r1, r2);
        const Q4 sc = lq4(j + 0x10), tr = lq4(j + 0x20);
        r0 = scale4(r0, sc.v[0], 3);
        r1 = scale4(r1, sc.v[1], 3);
        r2 = scale4(r2, sc.v[2], 3);
        const uint32_t next_par = ee_read<uint32_t>(j + 0x6c);
        const Q4 r3 = Q4{
            {qadd(0.0f, tr.v[0]), qadd(0.0f, tr.v[1]), qadd(0.0f, tr.v[2]), 1.0f}};
        sq4(j, xform_row(par, r0, false));
        sq4(j + 0x10, xform_row(par, r1, false));
        sq4(j + 0x20, xform_row(par, r2, false));
        sq4(j + 0x30, xform_row(par, r3, true));
        for (uint32_t i = 0; i < 4; ++i)
            par[i] = lq4(next_par + i * 0x10);
        j += 0x40;
    } while (j != end);
    // translations: compacted to the scratchpad start, and copied to out when out
    // > 0
    if (out < 0)
        return a3;
    uint32_t src = S, dst = S - 0x20, ram = static_cast<uint32_t>(out);
    int32_t c = n;
    for (;;) {
        const Q4 t0 = lq4(src + 0x30), t1 = lq4(src + 0x70);
        dst += 0x20;
        src += 0x80;
        sq4(dst, t0);
        sq4(dst + 0x10, t1);
        c -= 2;
        if (out > 0) {
            ram += 0x20;
            sq4(ram - 0x20, t0);
            if (c < 0)
                break;
            sq4(ram - 0x10, t1);
        }
        if (!(c > 0))
            break;
    }
    return a3;
}
} // namespace RAC_PS2_NS::moby
