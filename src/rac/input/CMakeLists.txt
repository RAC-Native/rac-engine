# src/rac/input: the host's controls, namespace rac::host_input (docs/a5.md, "The host's controls"):
#   rac/input/host_input.{h,cpp}  keyboard, mouse and gamepads -> the PS2 pad's packet: the bindings and their file, the remapping
#                             page's data, local players' own bindings (rac1's and rac3's src/host/host_input, one)
#   rac/input/codes.h         the keys', buttons' and axes' numbers (GLFW's); check_glfw.h compares them in a game on GLFW
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): built only for a game that names it. No knob: what differs by game is struct Game.
# Env (RAC_ENV): CONTROLS_FILE.
rac_engine_add_module(input SOURCES host_input.cpp PRIVATE_DEPS rac::core rac::platform)
