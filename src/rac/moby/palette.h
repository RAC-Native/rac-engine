#pragma once
#include <rac/moby/view.h>
#include <rac/ps2/vu_native_fast.h>

namespace RAC_PS2_NS::moby {

struct PaletteSample {
    uint64_t colour;
    uint32_t first, second, weight;
};

// The two palette indices address records of four vectors each. The
// weight byte selects a fraction in 256ths, leaving w untouched.
// For callers that expose the vector unit, keep its flags and accumulator
// and wait for pending work only at the first arithmetic operation.
template <class State, class Sync>
inline PaletteSample palette_blend(const Ref<uint64_t>& field, uint32_t table, uint32_t lane, State& s, Sync sync, uint64_t upper = 0) {
    using namespace vun;
    const uint64_t colour = field;
    const uint32_t first = table + (colour & 0xff) * 64;
    const uint32_t second = ((colour >> 8) & 0xff) * 64;
    const uint32_t weight = ((colour >> 16) & 0xff) * 16;
    if (!weight) {
        s.vf[1] = ee_read<VUVector>(first + lane);
        return {colour, first, second, 0};
    }
    s.vf[3] = {};
    s.vf[3].u[0] = weight;
    s.vf[3].u[2] = static_cast<uint32_t>(upper);
    s.vf[3].u[3] = static_cast<uint32_t>(upper >> 32);
    s.vf[1] = ee_read<VUVector>(first + lane);
    s.vf[2] = ee_read<VUVector>(table + second + lane);
    sync();
    auto& fraction = s.vf[3];
    fraction.f[0] = static_cast<float>(fraction.s[0]) * (1.0f / 4096.0f);
    const auto t = vq(fraction.f[0]);
    st4m<8>(fraction, fin_flags<8>(s, vsub(cop4(ld4(s.vf[0])), t)));
    st4m<7>(s.acc, fin_flags<7>(s, vmul(cop4(ld4(s.vf[1])), vq(fraction.f[3]))));
    const auto end = vmul(cop4(ld4(s.vf[2])), t);
    st4m<7>(s.vf[1], fin_flags<7>(s, vadd(cop4(ld4(s.acc)), end)));
    return {colour, first, table + second, weight};
}

// Native callers need only the resulting vector.
inline VUVector palette_blend(const Ref<uint64_t>& field, uint32_t table, uint32_t lane) {
    struct {
        VUVector vf[4], acc;
        uint32_t macflag, statusflag;
    } scratch{};
    scratch.vf[0].f[3] = 1.0f;
    palette_blend(field, table, lane, scratch, [] {});
    return scratch.vf[1];
}

}  // namespace RAC_PS2_NS::moby
