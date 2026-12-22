# src/rac/fur: short fur over a skinned model (docs/fur.md), namespace rac::fur:
#   rac/fur/groom.{h,cpp}   a groom: where a model has fur, how long and which way it lies, from a few guides given by hand
#   rac/fur/shells.{h,cpp}  the shells' GLSL (vertex and fragment functions), the hairs' volume, how many shells a view needs
# Plain C++: no game header, no graphics API. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
rac_engine_add_module(fur SOURCES groom.cpp shells.cpp)
