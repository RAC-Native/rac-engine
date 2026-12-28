# src/rac/glyphs: the games' lettering and pad buttons at the output's resolution (docs/glyphs.md), namespace rac::glyphs:
#   rac/glyphs/glyphs.h   a letter for the game's cell from a TrueType outline, a drawing of an SVG strip at any density
#   art/                  our own drawings: Veldin (veldin.py writes the TTF), the PlayStation buttons (SVG, packed in the strips)
#   Embed.cmake           rac_engine_embed: a font's or a strip's bytes in the program, for the games' own drawings too
# Plain C++: no game header, no graphics API. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
include(${CMAKE_CURRENT_LIST_DIR}/Embed.cmake)
rac_engine_embed(${CMAKE_CURRENT_BINARY_DIR}/rac_glyphs_buttons.h kButtons strip
    ${CMAKE_CURRENT_LIST_DIR}/art/playstation-1.abgr ${CMAKE_CURRENT_LIST_DIR}/art/playstation-2.abgr)
rac_engine_embed(${CMAKE_CURRENT_BINARY_DIR}/rac_glyphs_veldin.h kVeldin bytes ${CMAKE_CURRENT_LIST_DIR}/art/Veldin-Regular.ttf)
rac_engine_add_module(glyphs SOURCES glyphs.cpp buttons.cpp veldin.cpp)
target_include_directories(rac_glyphs PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(rac_glyphs SYSTEM PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/stb)
