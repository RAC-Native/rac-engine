# src/rac/games: the other games on this computer (docs/other-games.md), namespace rac::games:
#   rac/games/installed.{h,cpp}   where each game is installed, its disc images, its memory card's places; read only
# json.cpp is rac::net's reader (rac/net/json.h), built here too: a game without online play has no rac::net. In a game with both
# the linker takes the first library's.
# Opt-in. No knob.
rac_engine_add_module(games SOURCES installed.cpp ../net/json.cpp PRIVATE_DEPS rac::platform rac::io)
