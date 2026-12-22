#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace rac {

// One per actor and map instance. Samples are poses, never a copy of the
// survivor's movement state, camera, equipment or attached entities.
// The adapter supplies the on-foot test and probes the live world at use.
template<class Pose, std::size_t Capacity = 12>
struct RespawnTrail {
    static_assert(Capacity > 0);
    std::optional<Pose> checkpoint;
    std::array<Pose, Capacity> ground{}; // newest first, ties favour the latest
    std::size_t count = 0;
    uint32_t stable = 0;

    template<class DistanceSquared>
    void sample(bool safe, const Pose& pose, uint32_t settle, float spacing, DistanceSquared distance) {
        if (!safe) {
            stable = 0;
            return;
        }
        if (stable < settle && ++stable < settle) return;
        if (count && distance(ground[0], pose) < spacing * spacing) return;
        if (count < Capacity) ++count;
        for (auto i = count - 1; i; --i) ground[i] = ground[i - 1];
        ground[0] = pose;
    }

    // Test in distance order so that in the common case only one set of
    // collision queries is needed. No allocations or dependence on wall time.
    template<class DistanceSquared, class Valid>
    std::optional<Pose> nearest(const Pose& target, DistanceSquared distance, Valid valid) const {
        std::array<bool, Capacity> tried{};
        for (std::size_t i = 0; i < count; ++i) {
            auto best = count;
            for (std::size_t j = 0; j < count; ++j) {
                if (!tried[j] && (best == count || distance(target, ground[j]) < distance(target, ground[best]))) best = j;
            }
            if (valid(ground[best])) return ground[best];
            tried[best] = true;
        }
        return {};
    }
};

} // namespace rac
