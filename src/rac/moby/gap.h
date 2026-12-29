#pragma once
#include <rac/moby/view.h>
#include <rac/ps2/vu_native_fast.h>

namespace RAC_PS2_NS::moby {

// Signed separation of bounding spheres. The centre and radius occupy
// the first vector of each object, in 1024ths. Preserve the accumulator,
// Q and the vector flags when the caller exposes them.
template <class State, class Sync>
inline float moby_sphere_gap(Moby<ObjectFields> a, Moby<ObjectFields> b, State& s, Sync sync, uint64_t upper) {
    using namespace vun;
    auto& left = s.vf[1];
    auto& right = s.vf[2];
    auto& scale = s.vf[3];
    auto& delta = s.vf[4];
    left = ee_read<VUVector>(a.address() & ~15u);
    sync();
    auto load = [](const VUVector& v) { return cop4(ld4(v)); };
    st4m<7>(scale, fin_flags<7>(s, vadd(load(s.vf[0]), vq(1.f))));
    right = ee_read<VUVector>(b.address() & ~15u);
    st4m<7>(delta, fin_flags<7>(s, vsub(load(left), load(right))));
    st4m<7>(delta, fin_flags<7>(s, vmul(load(delta), load(delta))));
    st4m<1>(s.acc, fin_flags<1>(s, vadd(load(delta), vq(delta.f[1]))));
    const auto z2 = vmul(load(scale), vq(delta.f[2]));
    st4m<1>(delta, fin_flags<1>(s, vadd(load(s.acc), z2)));
    vsqrt(s, delta.u[0]);
    st4m<8>(left, fin_flags<8>(s, vadd(load(left), load(right))));
    scale = {};
    scale.f[0] = 1.f / 1024.f;
    scale.u[2] = uint32_t(upper);
    scale.u[3] = uint32_t(upper >> 32);
    st4m<1>(left, fin_flags<1>(s, vmul(load(scale), vq(left.f[3]))));
    st4m<1>(scale, fin_flags<1>(s, vmul(load(scale), vq(s.q))));
    st4m<1>(left, fin_flags<1>(s, vsub(load(scale), load(left))));
    return left.f[0];
}

inline float moby_sphere_gap(Moby<ObjectFields> a, Moby<ObjectFields> b) {
    struct {
        VUVector vf[5], acc;
        uint32_t macflag, statusflag;
        float q;
    } scratch{};
    scratch.vf[0].f[3] = 1.f;
    return moby_sphere_gap(a, b, scratch, [] {}, 0);
}

}  // namespace RAC_PS2_NS::moby
