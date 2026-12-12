// rac/net/coop.h: CoopSlots is rac1's hero_of_slot / slot_of_hero (net_play, F4a) for every lead and slot, the two
// inverse; CoopCountdown answers as rac1's players_down_left (S2).
#include <rac/net/coop.h>

#include "check.h"

using namespace rac::net;

namespace {
int ref_hero_of_slot(uint8_t lead, uint8_t slot) { return slot == lead ? 1 : slot == 0 ? lead + 1 : slot + 1; }
uint8_t ref_slot_of_hero(uint8_t lead, int hero) {
    return hero == 1 ? lead : hero == lead + 1 ? 0 : static_cast<uint8_t>(hero - 1);
}
}  // namespace

int main() {
    for (uint8_t lead = 0; lead < 8; ++lead) {
        CoopSlots s{lead};
        bool seen[9] = {};
        for (uint8_t slot = 0; slot < 8; ++slot) {
            const int p = s.player_of(slot);
            CHECK(p == ref_hero_of_slot(lead, slot));
            CHECK(p >= 1 && p <= 8 && !seen[p]);
            seen[p] = true;
            CHECK(s.slot_of(p) == slot);
            CHECK(s.slot_of(p) == ref_slot_of_hero(lead, p));
        }
        CHECK(s.player_of(lead) == 1);
    }
    CoopCountdown c;
    CHECK(!c.on() && c.left(1, 100) == -1);
    CHECK(c.mark(1, 100));  // (marked while off: no countdown answered)
    CHECK(c.left(1, 100) == -1);
    c.clear_all();
    c.set_frames(600);
    CHECK(c.mark(2, 1000));
    CHECK(!c.mark(2, 1200));  // (already down: kept)
    CHECK(c.down(2) && c.down_at(2) == 1000);
    CHECK(c.left(2, 1000) == 600 && c.left(2, 1599) == 1 && c.left(2, 1600) == 0 && c.due(2, 1700));
    CHECK(c.left(1, 1600) == -1 && !c.down(1));
    CHECK(c.mark(0, 1) == false && c.mark(9, 1) == false);
    c.clear(2);
    CHECK(!c.down(2) && c.left(2, 2000) == -1);
    CHECK(c.mark(0 + 1, 0) && c.down(1) && c.left(1, 0) == 600);  // (frame 0 is a frame like any other)
    return finish("coop");
}
