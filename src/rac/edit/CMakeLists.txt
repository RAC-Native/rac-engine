# src/rac/edit: the game's side of the editor's link (docs/editor.md, "The in-game edit mode", step E1), namespace rac::edit:
#   rac/edit/edit_link.{h,cpp}   a listening socket on 127.0.0.1 (the editor's), its messages as lines (the game reads and
#                                answers them: the protocol's JSON is the game's), and the edit mode's clock: paused,
#                                stepped, played (until a frame)
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): built only for a game that names it in RAC_GAME_MODULES. POSIX sockets: Linux and
# macOS; on Windows open() says it is not there yet. No knob.
rac_engine_add_module(edit SOURCES edit_link.cpp PRIVATE_DEPS rac::core)
