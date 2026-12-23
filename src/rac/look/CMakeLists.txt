# src/rac/look: the passes on the finished picture, shared by the games (docs/graphics.md, G1; opt-in). Header-only so far:
#   rac/look/params.h      the modes' shaders (AoShader) and tuning: reach, strength, bias (ao_tuning)
#   rac/look/glsl.h        the GLSL bodies of the ambient occlusion's modes, its blurs and the sun's rays (rac::look::glsl)
#   rac/look/look_glsl.py  the same strings for a game's Python shader generator: look_glsl.bodies(engine_src) -> {name: text}
#   LookGlsl.cmake         rac_engine_look_glsl(<var>): the same strings as files, for a game's glslc (-I <var>)
rac_engine_add_module(look)
