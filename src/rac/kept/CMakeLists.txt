# src/rac/kept: the settings kept with each saved game (docs/kept-settings.md), namespace rac::kept. Host code: no EE memory and no
# game address, each game says what it keeps and applies it. Opt-in. No knob.
rac_engine_add_module(kept SOURCES kept.cpp PRIVATE_DEPS rac::platform)
