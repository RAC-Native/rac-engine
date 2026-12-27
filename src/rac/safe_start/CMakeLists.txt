# src/rac/safe_start: the question a game asks first when its last run did not end properly, and its safe mode's settings file
# (docs/crash-reports.md, "The next start"), namespace rac::safe_start:
#   question.h   the words, the choice, the picture: pixels, no window and no graphics API
#   start.h      whether a start asks at all
#   ask_glfw.h   the question in a window of its own, before the game's (a game on GLFW includes it in one unit)
#   kept_file.h  safe mode's preferences: the player's file changes only where the player changed something
# Env (RAC_ENV): SAFE_MODE. Opt-in.
rac_engine_add_module(safe_start SOURCES question.cpp kept_file.cpp start.cpp PRIVATE_DEPS rac::core rac::glyphs DEPS rac::crash rac::platform)
