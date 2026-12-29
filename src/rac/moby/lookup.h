#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

struct HitRing {
    uint32_t entries, cursor;
    uint32_t entry(uint32_t slot) const { return entries + 64 * slot; }
    template <class G> static Ref<uint8_t> index(Moby<G> m) {
        return Field<uint8_t>{G::kGame == 1 ? 0xa4u : 0xa8u}.at(m.address());
    }
    template <class G> static constexpr uint32_t target = G::kGame == 1 ? 0x34 : 0x38;
};

struct HitLookup {
    uint32_t match, candidate, owner;
};

// 25a420 / 312b68 / 444358. Keep the link when the ring has reused
// the slot. The caller chooses whether a failed flag test consumes it.
template <class G>
inline HitLookup moby_take_hit(Moby<G> m, HitRing ring, uint32_t mask, bool keep) {
    const uint32_t slot = ring.index(m);
    if (slot == 0xff) return {0, slot, 0};
    const uint32_t addr = ring.entry(slot);
    const uint32_t owner = ee_read<uint32_t>(addr + HitRing::target<G>);
    if (owner == m.address()) {
        if (ee_read<uint32_t>(addr + 0x24) & mask) return {addr, addr, owner};
        if (!keep) ring.index(m) = 0xff;
    }
    return {0, addr, owner};
}

}  // namespace RAC_PS2_NS::moby
