#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

struct ObjectPool {
    uint32_t first_dynamic, frame;
};

struct NodePool {
    uint32_t first, count;
    bool owns(uint32_t node) const { return int32_t(node) >= int32_t(first) && int32_t(node) < int32_t(first + count * 64); }
};

// A retired slot holds its reuse frame in a word which has another
// purpose while the object is live. Keep the original write width.
template <class G> inline auto reuse_frame(Moby<G> m) {
    static_assert(G::kReuseFrame + sizeof(typename G::ReuseWord) <= ObjectFields::kSize);
    return Ref<typename G::ReuseWord>(m.address() + G::kReuseFrame);
}

// 24eb68 / 306250 / 436220. The static part of the list stays reserved.
// Some dynamic objects also own a pool allocation and attached nodes.
template <class G, class Calls> inline void moby_retire(Moby<G> m, ObjectPool pool, Calls& calls) {
    const bool dynamic = m.address() >= ee_read<uint32_t>(pool.first_dynamic);
    ObjectFields::state.at(m.address()) = dynamic ? 0xfe : 0xfd;
    if constexpr (G::kReclaimOnRetire) {
        if (dynamic) {
            const Ref<uint32_t> allocation(m.address() + G::kAllocation);
            if (allocation != 0 && calls.node_pool().owns(allocation)) {
                calls.release(allocation);
                allocation = 0;
            }
            const Ref<uint32_t> head(m.address() + G::kNodes);
            while (const uint32_t node = head)
                calls.unlink(m, node);
        }
    }
    const auto frame = ee_read<uint32_t>(pool.frame) + 2u;
    reuse_frame(m) = static_cast<typename G::ReuseWord>(int32_t(frame));
    calls.move_grid(m, 0x80807f7fu, frame);
}

} // namespace RAC_PS2_NS::moby
