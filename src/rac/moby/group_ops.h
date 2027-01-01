#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

struct GroupTable {
    uint32_t groups, pool;
    uint32_t list(uint32_t group) const { return ee_read<uint32_t>(groups + group * 4); }
};

// The last member and list cursor are also results for translated callers.
struct GroupEnd {
    uint32_t next, member;
    int16_t marker;
    int8_t state;
};

// L1 26e090 / 311598 / 442aa8. Broadcast the timer even to inactive
// members. L1 26e0e0 / 3115e8 instead change only active states.
enum class Broadcast { Timer, State };
template <Broadcast field, class G>
GroupEnd moby_group_set(GroupTable table, uint32_t group, uint8_t value) {
    auto p = table.list(group);
    if (!p) return {};
    for (;;) {
        const auto id = ee_read<uint16_t>(p);
        Moby<G> m(ee_read<uint32_t>(table.pool) + (id & 0x7fffu) * ObjectFields::kSize);
        int8_t state = 0;
        if constexpr (field == Broadcast::Timer) {
            m.timer() = value;
        } else {
            auto slot = ObjectFields::state.at(m.address());
            state = static_cast<int8_t>(slot);
            if (state >= 0) slot = value;
        }
        // The store precedes the end test, including on the last member.
        const auto marker = ee_read<int16_t>(p);
        p += 2;
        if (marker < 0) return {p, m.address(), marker, state};
    }
}

// L1 26e008 / 311508. A negative exclusion matches no active state.
// The caller handles any sentinel for a missing group before indexing.
struct GroupCount {
    int32_t count;
    uint32_t next, base;
    uint16_t marker;
    int8_t state;
};
inline GroupCount moby_group_count(GroupTable table, uint32_t group, int32_t exclude) {
    auto p = table.list(group);
    if (!p) return {};
    const auto base = ee_read<uint32_t>(table.pool);
    int32_t count = 0;
    for (;;) {
        const auto id = ee_read<uint16_t>(p);
        const uint32_t m = base + (id & 0x7fffu) * ObjectFields::kSize;
        const auto state = static_cast<int8_t>(ObjectFields::state.at(m));
        if (state >= 0 && state != exclude) ++count;
        p += 2;
        if (id & 0x8000) return {count, p, base, id, state};
    }
}

}  // namespace RAC_PS2_NS::moby
