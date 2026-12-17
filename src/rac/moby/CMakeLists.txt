# src/rac/moby: the games' mobys in their lists, one copy (docs/shared-moby.md), on EE memory (rac::ps2):
#   rac/moby/layout.h  where each game keeps them, and what it changed
#   rac/moby/mobys.h   the grid, the groups, the lists, a moby's matrix and place
# Opt-in (RAC_ENGINE_OPT_IN_MODULES).
rac_engine_add_module(moby SOURCES moby.cpp DEPS rac::ps2 rac::math)
