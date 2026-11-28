# src/rac/core: the one module every other may use (docs/DESIGN.md sections 3 and 6). Empty for now.
# Stage A0 adds it header-only:
#   rac/core/env.h      #define RAC_ENV(suffix) RAC_GAME_ENV_PREFIX suffix  - a literal concatenation, so
#                       std::getenv(RAC_ENV("JOBS")) is getenv("RAC3_JOBS") in rac3, getenv("RAC1_JOBS") in rac1, with the same
#                       machine code as before; used only in the engine's .cpp files (they see rac_game_config.h)
#   rac/core/game.h     the description's values for engine code (id, trace id, app name), from rac_game_config.h
# rac_engine_add_module(core DEPS rac_game_config)
