#pragma once
// rac/ps2/ns.h — the one seam of the PS2 runtime's namespace (docs/DESIGN.md section 12.7). The headers of rac/ps2/ open the
// game's own namespace (RAC_PS2_NS: its description's RAC_GAME_NAMESPACE, rac1 / rac3 ..., given by the module's target), so
// a game's symbols keep their names and its objects stay the same (one binary per game). Planned: a real rac::ps2, every
// header's `namespace RAC_PS2_NS` becoming `namespace rac::ps2` and this file going, proved by each game's full gate, before
// any collection or cross-game build.
#if !defined(RAC_PS2_NS)
#error "RAC_PS2_NS is not set: the PS2 runtime's headers come through the target rac::ps2 (src/rac/ps2/CMakeLists.txt)"
#endif
