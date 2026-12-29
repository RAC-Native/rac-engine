#pragma once
#include <rac/moby/anim_record.h>
#include <rac/moby/local_pose.h>
namespace RAC_PS2_NS::moby {
// 252990 / 30ab00 / 43b7d0. A layer blends only its selected joints.
// Build the inverse map first. An unused joint maps to scratch record
// 127 and does not enter the compact output.
template <class Transfer, class Store>
inline void moby_pose_blend(AnimationRecord layer, Transfer transfer,
                            Store store) {
    using namespace pose;

    constexpr uint32_t S = 0x70000000u;
    const uint32_t cls = layer.class_record();
    const uint32_t fa = layer.frame(0) + 0x10, fb = layer.frame(1) + 0x10;
    const int32_t n = layer.count();
    const uint32_t idx = layer.indices();
    const uint32_t bind_qwc = ee_read<uint8_t>(cls + 8);
    const Q4 kZero = {};
    auto rec_of = [](uint32_t r) {
        return 0x70000000u + static_cast<uint32_t>(ee_read<uint8_t>(
                                 0x70002800u + ee_read<uint8_t>(r + 6))) *
                                 64;
    };
    ee_write<uint64_t>(S + bind_qwc * 16 + 0x1ff8, 0);
    transfer(0x2000, ee_read<uint32_t>(cls + 0x18), bind_qwc);
    for (uint32_t o = 0; o < 0x80; o += 8)
        ee_write<uint64_t>(S + 0x2800 + o, 0x7f7f7f7f7f7f7f7full);
    uint32_t ma = idx, mk = 0;
    do {
        ee_write<uint8_t>(S + 0x2800 + ee_read<uint8_t>(ma), mk);
        ++ma;
        ++mk;
    } while (ma != idx + static_cast<uint32_t>(n));
    const int32_t na = ee_read<int16_t>(fa - 0xa),
                  na_rot = ee_read<int16_t>(fa - 6),
                  na_pos = ee_read<int16_t>(fa - 2);
    sq4(S + static_cast<uint32_t>(na) * 16 + 0x2ff0, kZero);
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
    sq4(S + 0x1fc0, one);
    sq4(S + 0x1fd0, one);
    transfer(0x3000, fa, static_cast<uint32_t>(na));
    uint32_t br = S - 0x40, ba = idx;
    do {
        br += 0x40;
        sq4(br + 0x20,
            lq4(S + 0x2000 + static_cast<uint32_t>(ee_read<uint8_t>(ba)) * 16));
        sq4(br + 0x30,
            lq4(S + 0x2000 + static_cast<uint32_t>(ee_read<uint8_t>(ba)) * 16));
        ee_write<uint32_t>(br + 0x3c, 0);
        ++ba;
    } while (ba != idx + static_cast<uint32_t>(n));
    sq4(S + 0x1fe0, kZero);
    sq4(S + 0x1ff0, kZero);
    if (math::vu::bits(layer.time()) == 0) {
        // a single key frame
        uint32_t a = S + 0x3000 + bind_qwc * 8;
        if (na_rot != 0) {
            int32_t c = na_rot;
            do {
                const uint32_t r = rec_of(a);
                sq3w(r + 0x10, rot_rec(a), 0.0f);
                ee_write<uint32_t>(
                    r + 0x1c, static_cast<uint32_t>(ee_read<uint64_t>(a) >> 62) - 1);
                a += 8;
            } while (--c > 0);
        }
        if (na_pos != 0) {
            int32_t c = na_pos;
            do {
                sq4(rec_of(a) + 0x20, pos_rec(a));
                a += 8;
            } while (--c > 0);
        }
        uint32_t r = S - 0x40, a2 = idx;
        do {
            const uint32_t b = ee_read<uint8_t>(a2);
            r += 0x40;
            ee_write<uint32_t>(r + 0x2c, S + b * 64);
            sq4(r, key_q(S + 0x3000 + b * 8));
            ++a2;
        } while (a2 != idx + static_cast<uint32_t>(n));
    } else {
        const float t = layer.time(), tw = qsub(1.0f, t);
        const int32_t nb = ee_read<int16_t>(fb - 0xa),
                      nb_rot = ee_read<int16_t>(fb - 6),
                      nb_pos = ee_read<int16_t>(fb - 2);
        sq4(S + static_cast<uint32_t>(nb) * 16 + 0x35f0, kZero);
        transfer(0x3600, fb, static_cast<uint32_t>(nb));
        uint32_t la = S + 0x3c00, lb = S + 0x3d00;
        uint32_t a = S + 0x3000 + bind_qwc * 8;
        if (na_rot != 0) {
            int32_t c = na_rot;
            do {
                const uint32_t r = rec_of(a);
                ee_write<uint32_t>(la, r);
                la += 4;
                ee_write<uint32_t>(
                    r + 0x1c, static_cast<uint32_t>(ee_read<uint64_t>(a) >> 62) - 1);
                sq3w(r, rot_rec(a), 0.0f);
                ee_write<uint32_t>(r + 0xc, 0xfffffffcu); // joint listed
                a += 8;
            } while (--c > 0);
        }
        if (na_pos != 0) {
            int32_t c = na_pos;
            do {
                const uint32_t r = rec_of(a);
                ee_write<uint32_t>(lb, r);
                lb += 4;
                const uint32_t keep = ee_read<uint32_t>(r + 0x2c);
                sq4(r + 0x20, pos_rec(a));
                ee_write<uint32_t>(r + 0x2c, keep);
                ee_write<uint32_t>(r + 0x3c, 0xfffffffcu);
                a += 8;
            } while (--c > 0);
        }
        a = S + 0x3600 + bind_qwc * 8;
        if (nb_rot != 0) {
            int32_t c = nb_rot;
            do {
                const uint32_t r = rec_of(a);
                ee_write<uint32_t>(la, r);
                const uint32_t step = ee_read<uint32_t>(r + 0xc);
                sq3w(r + 0x10, rot_rec(a), 0.0f);
                ee_write<uint32_t>(
                    r + 0x1c, static_cast<uint32_t>(ee_read<uint64_t>(a) >> 62) - 1);
                la += 4 + step; // a joint frame A already listed is not listed again
                a += 8;
            } while (--c != 0);
        }
        if (nb_pos != 0) {
            int32_t c = nb_pos;
            do {
                const uint32_t r = rec_of(a);
                ee_write<uint32_t>(lb, r);
                const uint32_t step = ee_read<uint32_t>(r + 0x3c);
                sq4(r + 0x30, pos_rec(a));
                ee_write<uint32_t>(r + 0x3c, step);
                lb += 4 + step;
                a += 8;
            } while (--c > 0);
        }
        // blend the listed joints: (1 - t) * frame A + t * frame B (xyz; w kept)
        pose_blend_list(t, tw, S + 0x3c00, la, 0,
                        0x10); // rotations: A +0x00, B +0x10 -> +0x10
        pose_blend_list(t, tw, S + 0x3d00, lb, 0x20,
                        0x20); // translations: A +0x20, B +0x30 -> +0x20
        const bool nlerp =
            ((static_cast<int32_t>(layer.sequence(0)) - layer.sequence(1)) |
             (static_cast<int32_t>(layer.key(0)) + 1 - layer.key(1))) != 0;
        uint32_t r = S - 0x40;
        for (uint32_t a2 = idx;;) {
            const uint32_t b = ee_read<uint8_t>(a2);
            const Q4 ka = key_q(S + 0x3000 + b * 8), kb = key_q(S + 0x3600 + b * 8);
            Q4 o{};
            if (!nlerp) {
                for (int i = 0; i < 4; ++i)
                    o.v[i] = qmadd(qmul(ka.v[i], tw), kb.v[i], t);
            } else {
                o = nlerp_q(scale4(ka, tw, 4), scale4(kb, t, 4));
            }
            r += 0x40;
            ee_write<uint32_t>(r + 0x2c, S + b * 64);
            sq4(r, o);
            ++a2;
            if (a2 == idx + static_cast<uint32_t>(n))
                break;
        }
    }
    // compact the 0x40-byte joint records to 3 quadwords and DMA them out
    uint32_t ca = S, cv = S - 0x30;
    int32_t cc = n;
    do {
        const uint64_t q[6] = {
            ee_read<uint64_t>(ca),        ee_read<uint64_t>(ca + 8),
            ee_read<uint64_t>(ca + 0x10), ee_read<uint64_t>(ca + 0x18),
            ee_read<uint64_t>(ca + 0x20), ee_read<uint64_t>(ca + 0x28)};
        cv += 0x30;
        ca += 0x40;
        for (uint32_t i = 0; i < 6; ++i)
            ee_write<uint64_t>(cv + i * 8, q[i]);
    } while (--cc > 0);
    store(layer.output(), 0, static_cast<uint32_t>(n) * 3);
}
} // namespace RAC_PS2_NS::moby
