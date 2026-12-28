#pragma once
#include <rac/moby/lifetime.h>

namespace RAC_PS2_NS::moby {

struct SpawnPool {
    ObjectPool slots;
    uint32_t end, available, variables;
};

template <class G> inline bool reusable(Moby<G> m, uint32_t now) { return now >= static_cast<typename G::ReuseWord>(reuse_frame(m)); }

// 24e7a8 / 305e58 / 435de0. Past the first available end marker all
// remaining slots count, even if they contain old records.
struct SlotCount {
    uint32_t next, end, frame, last_counted;
    bool past_end;
};
template <class G> inline SlotCount moby_free_slots_count(SpawnPool pool) {
    SlotCount s{ee_read<uint32_t>(pool.slots.first_dynamic), ee_read<uint32_t>(pool.end), 0, 0, false};
    const Ref<uint32_t> count(pool.available);
    count = 0;
    if (s.next >= s.end)
        return s;
    s.frame = ee_read<uint32_t>(pool.slots.frame);
    for (; s.next < s.end; s.next += ObjectFields::kSize) {
        const auto state = ObjectFields::state.at(s.next);
        if (!s.past_end && (state < 0xfe || !reusable(Moby<G>(s.next), s.frame)))
            continue;
        count = count + 1;
        s.last_counted = s.next;
        if (state == 0xff)
            s.past_end = true;
    }
    return s;
}

// 24e838 / 305ee8 / 435e70. Fixed blocks are indexed after init. A
// variable block must be reserved before advancing the end marker.
template <class G, class Calls> inline uint32_t moby_spawn(uint32_t kind, uint32_t bytes, SpawnPool pool, Calls& calls) {
    static_assert(G::kVariables + 4 <= ObjectFields::kSize);
    const auto end = ee_read<uint32_t>(pool.end);
    for (auto p = ee_read<uint32_t>(pool.slots.first_dynamic); p < end; p += ObjectFields::kSize) {
        const Moby<G> m(p);
        const auto state = ObjectFields::state.at(p);
        if (state < 0xfe || !reusable(m, ee_read<uint32_t>(pool.slots.frame)))
            continue;
        uint32_t vars = 0;
        if constexpr (!G::kFixedBytes) {
            if (bytes) {
                vars = calls.reserve(m, bytes);
                if (!vars)
                    break;
            }
        }
        if (state == 0xff)
            ObjectFields::state.at(p + ObjectFields::kSize) = 0xff;
        calls.init(m, kind);
        if constexpr (G::kFixedBytes != 0) {
            const auto idx = uint32_t(int32_t(p - ee_read<uint32_t>(pool.slots.first_dynamic)) >> 8);
            vars = ee_read<uint32_t>(pool.variables) + idx * G::kFixedBytes;
            bytes = G::kFixedBytes;
        }
        ee_write(p + G::kVariables, vars);
        if (bytes)
            calls.clear(vars, bytes);
        const Ref<uint32_t> count(pool.available);
        if (count)
            count = count - 1;
        return p;
    }
    calls.exhausted();
    return 0;
}

} // namespace RAC_PS2_NS::moby
