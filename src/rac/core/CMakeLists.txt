# src/rac/core: the one module every other may use (docs/DESIGN.md sections 3 and 6). Header-only (stage A0):
#   rac/core/env.h      #define RAC_ENV(suffix) RAC_GAME_ENV_PREFIX suffix  - a literal concatenation, so
#                       std::getenv(RAC_ENV("JOBS")) is getenv("RAC3_JOBS") in rac3, getenv("RAC1_JOBS") in rac1, with the same
#                       machine code as before; used only in the engine's .cpp files (they see rac_game_config.h)
# rac::core has no dependency of its own: env.h's rac_game_config.h resolves only inside an engine module that links
# rac_game_config PRIVATE (rac_engine_add_module does), so the description never reaches a game's units. Later:
#   rac/core/views.h    PlayerId, ViewId, PadSlot (distinct types), PerView<T, N>: the indices of every per-player / per-view contract (no
#                       count: a game's units may include it)
#   rac/core/players.h  PlayersT (the sim's players this frame: count, present, down, team, hero poses, cameras), LocalPlayers,
#                       nearest_present / nearest_local: what engine code meaning "the player" takes as a parameter (no count: a game's units may include it)
#   rac/core/game.h     the description's values for the engine's .cpp files (kId, kMaxViews, kMaxPlayers), from rac_game_config.h
rac_engine_add_module(core)
