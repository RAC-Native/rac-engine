# src/rac/gs: the PS2 GS replica rac2 and Deadlocked share (docs/gs.md): rac/gs/gs_replica.{h,cpp} (the replica) and
# rac/gs/gs_raster.{h,cpp} (the software GS that draws its primitives: the reference), namespace rac::gs.
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): only a game that names it gets it. From rac2-native-game's runtime/gs (polish 9883cd7).
# Env (RAC_ENV): GS_CHECK, NO_TEX_CONTENT, TEX_STATS (testing: gs_replica.h); NEAREST, NO_MIP (gs_raster.h).
rac_engine_add_module(gs SOURCES gs_replica.cpp gs_raster.cpp)
