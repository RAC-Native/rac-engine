#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// 25e3b8 / 315368 / 447ca0. Unlike the UID scan, the upper limit
// is inclusive. A translated caller may need the class argument too.
template <class G> bool moby_in_range_class_500(Moby<G> m, uint32_t first, uint32_t last, uint32_t& argument) {
    constexpr Field<int16_t> kind{G::kHitSlot + 2};
    static_assert(kind.offset + 2 == G::kMoves);
    if (!m.address() || m.address() < first || m.address() > last) return false;
    argument = static_cast<int32_t>(kind.at(m.address()));
    return argument - 500u <= 40;
}

// 25e368 / 315318 / 447c40. Class 502 passes even inside the crate range.
template <class G> bool moby_not_crate_or_1f6(Moby<G> m, uint32_t first, uint32_t last) {
    uint32_t kind;
    return m.address() && (!moby_in_range_class_500(m, first, last, kind) || kind == 0x1f6);
}

// 2851c0 / 34f128 / 4a0230. Restore searches only the static prefix.
// Keep the end cursor on a miss for the translated caller.
struct UidMatch {
    uint32_t object, cursor;
};
inline UidMatch moby_find_uid(uint32_t first, uint32_t end, int32_t uid) {
    constexpr Field<int16_t> id{0xb2};
    static_assert(id.offset + 2 <= ObjectFields::kSize);
    for (auto m = first; m != end; m += ObjectFields::kSize)
        if (id.at(m) == uid) return {m, m};
    return {0, end};
}

}  // namespace RAC_PS2_NS::moby
