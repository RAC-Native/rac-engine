#pragma once
#include <algorithm>
#include <rac/moby/local_pose.h>
namespace RAC_PS2_NS::moby {
namespace pose {
// VFTOIn as the interpreter models it: f * scale, saturating
inline int32_t vftoi_s(float f, float scale) {
    f *= scale;
    const uint32_t u = math::vu::bits(f);
    if ((u & 0x7f800000u) >= 0x4f000000u)
        return (u & 0x80000000u) != 0 ? INT32_MIN : INT32_MAX;
    return static_cast<int32_t>(f);
}
inline uint64_t pack_h4(const uint32_t h[4]) {
    uint64_t v = 0;
    for (int i = 3; i >= 0; --i)
        v = (v << 16) | (h[i] & 0xffffu);
    return v;
}
} // namespace pose

// 251ce8 / 309e40 / 43aaf8. Compress the current pose into a frame slot.
// Keep the original sentinel following the final packed record.
template <class G, class Transfer, class Store>
inline void moby_pose_capture(Moby<G> object, uint32_t flags, uint32_t captures,
                              Transfer transfer, Store store) {
    using namespace pose;
    constexpr uint32_t S = 0x70000000u;
    const Animation<G> anim(object);
    const uint32_t n =
        evaluate_keys<ScaleMode::KeepType>(object, transfer, S + 0x1e00);
    if (!(flags & 0x200))
        pose_layers(transfer, anim.layers(), 0x2800, 0);
    if (!(flags & 0x100))
        pose_overrides(anim.overrides(), 0);
    // encode: quaternions at +0x10, scale records at 0x2800, translation records
    // at 0x2c00
    uint32_t qp = S + 0x10, rp = S + 0x2800, pp = S + 0x2c00;
    uint32_t k = 0;
    do {
        const uint32_t r = S + k * 64, b = S + 0x2000 + k * 16;
        uint32_t q[4], sc[4], tr[4], bd[4];
        for (uint32_t i = 0; i < 4; ++i) {
            q[i] = static_cast<uint32_t>(std::min(
                std::max(vftoi_s(ee_read<float>(r + i * 4), 32768.0f), -32768),
                32767));
            const uint32_t s = static_cast<uint32_t>(vftoi_s(
                                   ee_read<float>(r + 0x10 + i * 4), 32768.0f)) >>
                               3;
            sc[i] = std::min<uint32_t>(s, 0xffff);
            tr[i] = static_cast<uint32_t>(
                vftoi_s(ee_read<float>(r + 0x20 + i * 4), 1.0f));
            bd[i] = static_cast<uint32_t>(vftoi_s(ee_read<float>(b + i * 4), 1.0f));
        }
        ee_write<uint64_t>(qp, pack_h4(q));
        qp += 8;
        if (!(sc[0] == 0x1000 && sc[1] == 0x1000 && sc[2] == 0x1000)) {
            const uint32_t w = ee_read<uint32_t>(r + 0x1c);
            ee_write<uint64_t>(rp, pack_h4(sc));
            ee_write<uint8_t>(rp + 6, k);
            ee_write<uint8_t>(rp + 7, (w & 0x80) ^ 0x80);
            rp += 8;
        }
        if (((tr[0] ^ bd[0]) | (tr[1] ^ bd[1]) | (tr[2] ^ bd[2])) & 0xffffu) {
            ee_write<uint64_t>(pp, pack_h4(tr));
            ee_write<uint16_t>(pp + 6, k);
            pp += 8;
        }
        ++k;
    } while (k != n);
    const uint32_t rb = rp - (S + 0x2800), pb = pp - (S + 0x2c00), kb = n * 8;
    ee_write<uint16_t>(S + 8, kb);
    ee_write<uint16_t>(S + 0xc, kb + rb);
    ee_write<uint64_t>(S, 0);
    const uint32_t qwc = (kb + rb + pb + 8) >> 4;
    ee_write<uint16_t>(S + 6, qwc);
    ee_write<uint16_t>(S + 0xa, rb >> 3);
    ee_write<uint16_t>(S + 0xe, pb >> 3);
    for (uint32_t a = S + 0x2800; a != rp; a += 8, qp += 8)
        ee_write<uint64_t>(qp, ee_read<uint64_t>(a));
    for (uint32_t a = S + 0x2c00; a != pp; a += 8, qp += 8) {
        auto entry = ee_read<uint64_t>(a);
        if constexpr (G::kMarkEmptyTranslation) {
            // The next pose waits on a nonzero doubleword at the end of a DMA.
            if (!entry)
                entry = 1;
        }
        ee_write<uint64_t>(qp, entry);
    }
    ee_write<uint64_t>(qp, 1);

    store(captures + (flags & 0xffu) * 0x800, 0, qwc + 1);
}
} // namespace RAC_PS2_NS::moby
