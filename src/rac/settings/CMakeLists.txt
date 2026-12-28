# src/rac/settings: the display and graphics settings every game keeps for its machine (docs/options-menu.md, "Display and
# Graphics"): the rows, their values and defaults, and the file they are in (graphics.h). Host code: no EE memory, no window, no
# renderer. A game says which rows it has and applies the values itself.
rac_engine_add_module(settings SOURCES graphics.cpp PRIVATE_DEPS rac::platform)
