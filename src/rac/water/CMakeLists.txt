# src/rac/water: water that reacts to what moves in it (docs/water.md), namespace rac::water:
#   rac/water/waves.{h,cpp}  the waves: a square of heights around the view, moved a tick at a time; drops; moving bodies; the
#                            water's own height under a body, from its triangles
# The shaders' half is rac/look/water_glsl.h. Plain C++: no game header, no graphics API. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
rac_engine_add_module(water SOURCES waves.cpp)
