# src/rac/collision: the four games' collision queries, one copy (docs/shared-collision.md), on EE memory (rac::ps2):
#   rac/collision/vu_math.h       VU0's arithmetic as the routines use it
#   rac/collision/layout.h        where each game keeps the data, and what it changed
#   rac/collision/collide.h, collide_impl.h  the segment, the sphere, the capsule, the mobys in a sphere, the hero's mesh
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): only a game that names it gets it.
rac_engine_add_module(collision SOURCES collision.cpp DEPS rac::ps2)
