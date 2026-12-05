#pragma once
// rac/core/env.h — the game's environment variables, named by their suffix (docs/DESIGN.md section 6).
//
//   std::getenv(RAC_ENV("JOBS"))   is std::getenv("RAC3_JOBS") in rac3, std::getenv("RAC1_JOBS") in rac1
//
// RAC_ENV(s) is the game's prefix (RAC_GAME_ENV_PREFIX, its description's RAC<n>_) and the suffix as one string literal,
// joined by the preprocessor: the call is the same getenv of the same literal as the game's own code had, so the moved
// code's instructions and .rodata stay the same, and it works during static initialisation. The suffix is a string literal.
// Only the engine's own .cpp files include this: rac_game_config.h is on their include path alone (the target
// rac_game_config is linked PRIVATE by each engine module), so a game's units never see it.
#include <rac_game_config.h>

#define RAC_ENV(suffix) RAC_GAME_ENV_PREFIX suffix
