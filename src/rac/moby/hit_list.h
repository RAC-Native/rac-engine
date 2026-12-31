#pragma once
#include <rac/math/fpu.h>
#include <rac/moby/hit_record.h>

namespace RAC_PS2_NS::moby {

struct ListHit {
    uint32_t skip, flags, kind, strength;
    float damage, speed, z;
};

// Arithmetic of callers still running with the EE multiplier.
struct HitMath {
    static float difference(float a, float b) { return math::fpu::sub(a, b); }
    static float scale(float a, float b) { return math::fpu::mul(a, b); }
};

// 25a9f8 / 312d78 / 4445e0. Keep the centre by value. List words and
// the attacker's class, on the other hand, are live across deliveries.
// Words may be a host buffer or a HitRecord in the caller's EE frame.
template <class G, class Entry, class Words, class Calls>
void moby_list_hit_v(Moby<G> source, float x, float y, Entry entry, int32_t count,
                     ListHit hit, Words rec, Calls& calls) {
    constexpr Field<uint16_t> kind{G::kHitSlot + 2};
    static_assert(kind.offset + 2 == G::kMoves);
    for (int32_t i = 0; i < count; ++i) {
        const auto target = entry(i);
        if (target == hit.skip) continue;
        const uint32_t cls = kind.at(source.address());
        rec[4] = source.address();
        rec[5] = hit.flags;
        rec[6] = (cls << 16) | ((hit.strength & 255) << 8) | (hit.kind & 255);
        rec[7] = std::bit_cast<uint32_t>(hit.damage);
        rec[8] = hit.flags;
        if constexpr (requires { calls.extra(); }) rec[10] = calls.extra();

        const auto pos = Moby<G>(target).position();
        const auto dx = calls.difference(ee_read<float>(pos), x);
        const auto dy = calls.difference(ee_read<float>(pos + 4), y);
        const auto angle = calls.angle(dx, dy, cls);
        const auto vx = calls.scale(calls.cosine(angle), hit.speed);
        rec[0] = std::bit_cast<uint32_t>(vx);
        const auto vy = calls.scale(calls.sine(angle, vx), hit.speed);
        const auto recipient = entry(i);
        rec[2] = std::bit_cast<uint32_t>(hit.z);
        rec[3] = 0x45afdf66;
        rec[1] = std::bit_cast<uint32_t>(vy);
        calls.deliver(recipient, vy);
    }
}

}  // namespace RAC_PS2_NS::moby
