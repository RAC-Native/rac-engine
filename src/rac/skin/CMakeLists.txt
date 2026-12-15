# src/rac/skin: skins for every game's characters (docs/skins.md), namespace rac::skin:
#   rac/skin/skin.{h,cpp}   skin.json, recipes applied to the original texture (diff, mask + recolour, overlay), who wears what
#                           (assign), the catalog of the mods' skins/ and the textures it makes
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): only a game that names it gets it. No knob: no game uses it yet.
rac_engine_add_module(skin SOURCES skin.cpp PRIVATE_DEPS rac::core)
