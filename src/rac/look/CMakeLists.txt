# src/rac/look: the look of the modern renderer, shared by the games (docs/graphics.md; opt-in).
#   rac/look/look.{h,cpp}  a level's light files (rac1's format): lights, materials, sun, particles; mods' layers merged by key
#   rac/look/light_glsl.h, material_glsl.h  the GLSL of the lights on a pixel and of the surface materials, for the lit draws
#   rac/look/water_glsl.h  the same for water that reacts (the waves: module water, docs/water.md)
#   rac/look/material_table.{h,cpp}  the slots' table those shaders read, from a level's surfaces
#   rac/look/params.h      the modes' shaders (AoShader) and tuning: reach, strength, bias (ao_tuning)
#   rac/look/glsl.h        the GLSL bodies of the ambient occlusion's modes, its blurs and the sun's rays (rac::look::glsl)
#   rac/look/look_glsl.py  the same strings for a game's Python shader generator: look_glsl.bodies(engine_src) -> {name: text}
#   LookGlsl.cmake         rac_engine_look_glsl(<var>): the same strings as files, for a game's glslc (-I <var>)
rac_engine_add_module(look SOURCES look.cpp material_table.cpp)
