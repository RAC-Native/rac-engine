# src/rac/content: the content file system (docs/modding.md, section 4, "L0"), namespace rac::content:
#   rac/content/content_fs.{h,cpp}   the mounts (the base, each mod) in load order, the policies per subtree (replace, same
#                                    size, deny), conflicts logged once; mods_wanted() (env by RAC_ENV: MODS)
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): a game that leaves RAC_GAME_MODULES unset does not get it; it is built only for a game
# that names it. No knob: no game uses it yet.
rac_engine_add_module(content SOURCES content_fs.cpp PRIVATE_DEPS rac::core)
