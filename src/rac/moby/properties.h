#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// 211360 / 2b3c78 / 4ea1d8. A missing object fails the class test.
template <class G> inline int32_t moby_is_class_0x47(Moby<G> m) {
    // The class halfword follows the hit slot, as in moby_init.
    constexpr Field<int16_t> kind{G::kCells + 6};
    static_assert(kind.offset == G::kHitSlot + 2 && kind.offset + 2 == G::kMoves);
    return m.address() && kind.at(m.address()) == 0x47;
}

// 25d1b8 / 314d00 / 4475d0. The whole doubleword moves, including
// the palette indices. The caller supplies the current player's object.
template <class G> inline uint64_t moby_copy_hero_color(Moby<G> dst, Moby<G> hero) {
    const uint64_t word = hero.colour();
    dst.colour() = word;
    return word;
}

}  // namespace RAC_PS2_NS::moby
