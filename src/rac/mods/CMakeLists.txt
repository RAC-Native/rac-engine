# src/rac/mods: the player's mods as every game has them (docs/modding.md, section 4 "L1"; docs/mods-menu.md), namespace rac::mods:
#   rac/mods/library.{h,cpp}   the mods folder: each mod's manifest (mod.json), the player's choices (mods.txt), the load order
#   rac/mods/choices.h         mods.txt's text alone, for a game with a library of its own
#   rac/mods/builds.{h,cpp}    the builds of the mods on, for a game that reads its disc by sector: rac::content's overlays
#   rac/mods/installed.{h,cpp} library and builds from the game's folder, as every game has them, and the setup's cook
#   rac/mods/menu.{h,cpp}      the Mods page without its picture: the rows' words, the help, the window, the confirmation of code
# json.cpp is rac::net's reader (rac/net/json.h), built here too: a game without online play has no rac::net. In a game with both
# the linker takes the first library's.
# Opt-in (RAC_ENGINE_OPT_IN_MODULES). No knob.
rac_engine_add_module(mods SOURCES library.cpp builds.cpp installed.cpp menu.cpp ../net/json.cpp DEPS rac::content PRIVATE_DEPS rac::core rac::platform)
