# src/rac/sound: the games' sound (docs/native-engine.md, N7): the player (989snd's banks, sequences and voices, the mix, the reverb)
# and the music and speech from their files (streams.h).
# One copy for the games, from OpenGOAL's 989snd (989snd/README.md, ISC) and what rac1 and rac3 each made of theirs. Opt-in: a game
# that takes it makes no opengoal_989snd of its own (the name its old one had, which rac::ps2's group iop asks for).
file(GLOB _rac_sound ${CMAKE_CURRENT_SOURCE_DIR}/989snd/game/sound/989snd/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/989snd/game/sound/common/*.cpp)
find_package(Threads REQUIRED)
rac_engine_add_module(sound SOURCES ${_rac_sound} streams.cpp)
target_include_directories(rac_sound PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/989snd)
target_link_libraries(rac_sound PUBLIC Threads::Threads)
target_compile_options(rac_sound PRIVATE -w)
target_compile_definitions(rac_sound PUBLIC RAC_SOUND_PLAYER=1)  # (snd::Player::Advance is there)
add_library(opengoal_989snd ALIAS rac_sound)
