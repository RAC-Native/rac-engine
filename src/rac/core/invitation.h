#pragma once

#include <rac/core/views.h>

namespace rac {

// Optional participation in a shared activity. Freeze the invitees at the
// opening tick. Late arrivals never take an invitee's place. Advance once
// per simulation tick, independently of any local prompt or rendering.
struct Invitation {
    uint32_t waiting = 0;
    uint32_t joined = 0;
    uint32_t remaining = 0;

    static constexpr uint32_t bit(PlayerId id) {
        return index(id) < 32 ? 1u << index(id) : 0;
    }
    static Invitation open(PlayerId host, uint32_t eligible, uint32_t ticks) {
        if (!(eligible & bit(host))) return {};
        const auto others = eligible & ~bit(host);
        return {ticks ? others : 0, bit(host), others ? ticks : 0};
    }
    bool pending(PlayerId id) const { return (waiting & bit(id)) != 0; }
    bool participates(PlayerId id) const { return (joined & bit(id)) != 0; }
    bool answer(PlayerId id, bool accept) {
        if (!pending(id)) return false;
        waiting &= ~bit(id);
        if (accept) joined |= bit(id);
        if (!waiting) remaining = 0;
        return true;
    }
    void remove(PlayerId id) {
        waiting &= ~bit(id);
        joined &= ~bit(id);
        if (!waiting) remaining = 0;
    }
    void advance() {
        if (remaining && !--remaining) waiting = 0;
    }
};

} // namespace rac
