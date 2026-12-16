#pragma once
// rac/control/remap.h — the triggers of the Modern style on the PS2 pad's button word the games read (L2 1, R2 2, L1 4,
// R1 8, Triangle 0x10, Circle 0x20, Cross 0x40, Square 0x80): L2 becomes the aim, R2 the game's fire button. rac1's
// advanced_pad_remap, game-neutral: what the aim takes from the game and which bit fires are the game's (rac1: Circle,
// L2 and R2 hidden; RAC3: R1 fires, L2 hidden so its own look does not start first person).

#include <cstdint>

#include "rac/control/style.h"

namespace rac::control {

namespace ps2 {
constexpr uint32_t kL2 = 0x1, kR2 = 0x2, kL1 = 0x4, kR1 = 0x8, kTriangle = 0x10, kCircle = 0x20, kCross = 0x40, kSquare = 0x80;
}

struct RemapRule {
    uint32_t aim = ps2::kL2;       // the aim button
    uint32_t fire = ps2::kCircle;  // the game's fire button R2 is given as
    uint32_t hide = ps2::kL2 | ps2::kR2;  // the buttons the game does not see while the style applies
};

struct Remapped {
    uint32_t held = 0;   // what the game reads
    bool aim = false;    // the aim button held
};

// `active`: the style applies now (gameplay, not on a vehicle or a board, not in a menu: the game's call). Outside it, or
// with a style other than Modern, the word is the game's as it was.
inline Remapped remap(uint32_t held, bool active, const Settings& s, const RemapRule& r = {}) {
    Remapped out{held, false};
    if (!active || s.style != Style::kModern) return out;
    out.aim = (held & r.aim) != 0;
    uint32_t h = held & ~r.hide;
    if (s.trigger_fire && (held & ps2::kR2) != 0) h |= r.fire;
    out.held = h;
    return out;
}

}  // namespace rac::control
