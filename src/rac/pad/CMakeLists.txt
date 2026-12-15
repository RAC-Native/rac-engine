# src/rac/pad: the gamepad's vibration motors, a DualSense's output report (rumble, dualsense), the players' pads lit in
# their colours (pad_lights: DualSense / DualShock 4, a device per pad; rac1 local multiplayer, G3b). The first extraction
# (stage A0, docs/DESIGN.md section 8): the same code in rac1 native/1.0 7d914d55 (main 4b03be95) and rac3 124035e apart
# from names. It needs nothing but the OS (Windows: SetupAPI, hid.dll and XInput are loaded at run time).
# choose.cpp (2026-12-15): which gamepad each player plays with (docs/pad-choose.md); no OS call, the game gives the pads.
# Env (RAC_ENV): DUALSENSE_OUT (testing: the reports appended to that file, a DualSense taken as connected).
rac_engine_add_module(pad SOURCES choose.cpp dualsense.cpp rumble.cpp pad_lights.cpp PRIVATE_DEPS rac::core)
