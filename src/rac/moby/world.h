#pragma once
#include <rac/math/vec.h>
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// Native operations on a joint's output. A caller that also exposes the
// vector registers can instead pass its math bridge and EE addresses.
struct JointMath {
    math::Mat4 rotation;
    void basis(uint32_t src) {
        for (unsigned i = 0; i < 3; ++i)
            rotation.r[i] = ee_read<math::Vec4>(src + 16 * i);
        rotation.r[3] = {0, 0, 0, 1};
    }
    void multiply(math::Mat4* d) { math::mat4_mul(*d, rotation, *d); }
    math::Vec4* translation(math::Mat4* d) { return &d->r[3]; }
    void scale(math::Vec4* d, const math::Vec4* src, float k) { math::vec3_scale(*d, *src, k); }
    void rotate(math::Vec4* d, uint32_t src) {
        basis(src);
        math::mat3_transform(*d, *d, rotation);
    }
    void add(math::Vec4* d, uint32_t pos) { math::vec3_add(*d, *d, ee_read<math::Vec4>(pos)); }
};

inline constexpr float kJointScale = 1.f / 1024.f;

template <class G> inline float object_scale(Moby<G> m) { return ee_read<float>(m.address() + 0x2c); }

template <bool Chain = true, class G> inline float joint_scale(Moby<G> m) {
    const float scale = object_scale(m);
    if constexpr (Chain && requires { G::chain_scale(scale, kJointScale); })
        return G::chain_scale(scale, kJointScale);
    return math::fpu::mul(scale, kJointScale);
}

// The single matrix scales its translation *before* multiplication.
// The list snapshots the basis before evaluation and scales *after*.
// These orders have different rounding, even for one element.
template <class G, class Ops, class Evaluate, class Matrix>
inline void moby_chain_world_one(Moby<G> m, Ops& ops, Evaluate evaluate, Matrix dst) {
    const float k = joint_scale(m);
    evaluate();
    const auto t = ops.translation(dst);
    ops.scale(t, t, k);
    ops.basis(m.basis());
    ops.multiply(dst);
    ops.add(t, m.position());
}

template <class G, class Ops, class Evaluate, class Output>
inline void moby_chain_world(Moby<G> m, int32_t count, Ops& ops, Evaluate evaluate, Output output) {
    const float k = joint_scale(m);
    ops.basis(m.basis());
    evaluate();
    for (int32_t i = 0; i < count; ++i) {
        const auto d = output(i);
        ops.multiply(d);
        const auto t = ops.translation(d);
        ops.scale(t, t, k);
        ops.add(t, m.position());
    }
}

template <class G, class Ops, class Vector>
inline void joint_to_world(Moby<G> m, Ops& ops, Vector dst, Vector src, float k) {
    ops.scale(dst, src, k);
    ops.rotate(dst, m.basis());
    ops.add(dst, m.position());
}

template <class G, class Ops, class Evaluate, class Vector>
inline void moby_chain_point(Moby<G> m, Ops& ops, Evaluate evaluate, Vector dst) {
    const float k = joint_scale(m);
    joint_to_world(m, ops, dst, evaluate(), k);
}

template <class G, class Ops, class Evaluate, class Output>
inline void moby_joint_positions(Moby<G> m, int32_t count, Ops& ops, Evaluate evaluate, Output output) {
    const float k = joint_scale<false>(m);
    evaluate();
    for (int32_t i = 0; i < count; ++i) {
        const auto d = output(i);
        joint_to_world(m, ops, d, d, k);
    }
}

}  // namespace RAC_PS2_NS::moby
