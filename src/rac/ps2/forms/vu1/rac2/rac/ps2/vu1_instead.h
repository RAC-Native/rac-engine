// rac/ps2/vu1_instead.h, group vu1, rac2's form (rac2-native-game 0fa36e0's runtime/vu/vu1_instead.h)
// A VU1 of its own for this thread's work (the MRP's native world, docs/mrp-world.md: the world passes' chain run on a VU1 of
// its own, as rac1-native's world walk): while set, vu1_global() on this thread is `vu`. Null: the VU1 itself again.
#pragma once

#include <rac/ps2/vu1.h>

namespace RAC_PS2_NS::vu1 {

void set_vu1_instead(Vu1* vu);

}  // namespace RAC_PS2_NS::vu1
