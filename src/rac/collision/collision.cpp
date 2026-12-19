// rac/collision: the four games' queries compiled (rac/collision/collide.h is templates: a game instantiates its own layout, derived
// from one of these; these are for the tests and for a game that needs no hook of its own).
#include <rac/collision/collide.h>

namespace RAC_PS2_NS::collision {
template class Collide<Rac1>;
template class Collide<Rac2>;
template class Collide<Rac3>;
template class Collide<Deadlocked>;
}  // namespace RAC_PS2_NS::collision
