# src/rac/look: the look of the modern renderer, shared by the games (docs/graphics.md; opt-in).
#   rac/look/look.{h,cpp}  a level's light files (rac1's format): lights, materials, sun, particles; mods' layers merged by key
#   rac/look/light_glsl.h, material_glsl.h  the GLSL of the lights on a pixel and of the surface materials, for the lit draws
#   rac/look/water_glsl.h  the same for water that reacts (the waves: module water, docs/water.md)
#   rac/look/material_table.{h,cpp}  the slots' table those shaders read, from a level's surfaces
#   rac/look/params.h      the modes' shaders (AoShader) and tuning: reach, strength, bias (ao_tuning)
#   rac/look/glsl.h        the GLSL bodies of the ambient occlusion's modes, its blurs and the sun's rays (rac::look::glsl)
#   rac/look/rays.h        the sun's rays' CPU side: the three steps, the sun's place, what each pass is given
#   rac/look/sun.h         the sun from the game's light sets, and its turning between zones
#   rac/look/cascades.h    the sun's shadow maps fitted to a view, their boxes kept between frames
#   rac/look/shadow_glsl.h the GLSL bodies of the sun's shadows
#   rac/look/look_glsl.py  the same strings for a game's Python shader generator: look_glsl.bodies(engine_src) -> {name: text}
#   LookGlsl.cmake         rac_engine_look_glsl(<var>): the same strings as files, for a game's glslc (-I <var>)
rac_engine_add_module(look SOURCES look.cpp material_table.cpp)
