# src/rac/content: the content file system (docs/modding.md, section 4, "L0"), namespace rac::content:
#   rac/content/content_fs.{h,cpp}   the mounts (the base, each mod) in load order, the policies per subtree (replace, same
#                                    size, deny), conflicts logged as rac1 logs them; mods_wanted() (env by RAC_ENV: MODS)
#   rac/content/cook.{h,cpp}         the cooker interface: inputs stamps (rac1's, bit for bit), build checks, Cooker
#   rac/content/cook_tools.{h,cpp}   the engine's asset converters (tools/cook/rac_cook.py: textures, models) as Cookers
#   rac/content/sector_overlay.{h,cpp} a disc read by sector through the mods: their builds' sectors/<lba>.bin over the image
#   rac/content/asset_pack.{h,cpp} a folder a setup made in one file, every piece of it once, whatever files repeat it
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): a game that leaves RAC_GAME_MODULES unset does not get it; it is built only for a game
# that names it. No knob: no game uses it yet.
rac_engine_add_module(content SOURCES content_fs.cpp cook.cpp cook_tools.cpp sector_overlay.cpp asset_pack.cpp PRIVATE_DEPS rac::core rac::platform)
