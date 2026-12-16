# src/rac/anim: the games' characters' joints, one copy (docs/shared-anim.md):
#   rac/anim/pose.h  an animation job of the moby pass to its joints' matrices
# Opt-in (RAC_ENGINE_OPT_IN_MODULES).
rac_engine_add_module(anim SOURCES pose.cpp DEPS rac::ps2 rac::math)
