# src/rac/progress: the player's progress for the launcher (docs/progress.md): progress.json, the planet played, the planets
# reached and the time played. Host code, no EE memory and no game address: each game gives it its levels' planets and says
# each frame which level runs.
# Opt-in (RAC_ENGINE_OPT_IN_MODULES), no knob.
rac_engine_add_module(progress SOURCES progress.cpp PRIVATE_DEPS rac::platform)
