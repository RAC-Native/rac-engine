// rac/moby: the four games' mobys compiled (rac/moby/mobys.h is templates: a game with hooks of its own instantiates its layout,
// derived from one of these; these are for the tests and for a game that needs none).
#include <rac/moby/mobys.h>

namespace RAC_PS2_NS::moby {
template class Mobys<Rac1>;
template class Mobys<Rac2>;
template class Mobys<Rac3>;
template class Mobys<Deadlocked>;
}  // namespace RAC_PS2_NS::moby
