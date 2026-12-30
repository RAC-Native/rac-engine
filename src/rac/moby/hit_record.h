#pragma once
#include <rac/moby/view.h>

#include <bit>
#include <cstring>

namespace RAC_PS2_NS::moby {

struct HitRecord {
    uint32_t address;
    Ref<uint32_t> operator[](unsigned word) const { return Ref<uint32_t>(address + 4 * word); }
};

// The caller owns word 6. Write the other fields before sampling the
// direction, which can point into the record itself.
template <class Words>
inline void hit_rec_fields(Words dst, uint32_t owner, uint32_t flags, float strength, bool directed) {
    dst[4] = owner;
    dst[5] = flags;
    dst[7] = std::bit_cast<uint32_t>(strength);
    dst[8] = directed;
}

// 259858 / 311e60 / 443610
inline void hit_rec_init(HitRecord dst, uint32_t owner, uint32_t flags, float strength) {
    hit_rec_fields(dst, owner, flags, strength, false);
    ee_write(dst.address & ~15u, EeQuad{});
}

// 259888 / 311e90 / 443628. The caller can also use the loaded quadword.
inline EeQuad hit_rec_direction(HitRecord dst, uint32_t owner, uint32_t flags, float strength, uint32_t src) {
    hit_rec_fields(dst, owner, flags, strength, true);
    const auto direction = ee_read<EeQuad>(src & ~15u);
    ee_write(dst.address & ~15u, direction);
    return direction;
}

// Some native callers keep both the record and vector on the host stack.
inline void hit_rec_direction(uint32_t* dst, uint32_t owner, uint32_t flags, float strength, const void* src) {
    hit_rec_fields(dst, owner, flags, strength, true);
    std::memmove(dst, src, sizeof(EeQuad));
}

}  // namespace RAC_PS2_NS::moby
