# src/rac/pad: the gamepad's vibration motors, a DualSense's output report (rumble, dualsense), the players' pads lit in
# their colours (pad_lights: DualSense / DualShock 4, a device per pad; rac1 local multiplayer, G3b). The first extraction
# (stage A0, docs/DESIGN.md section 8): the same code in rac1 native/1.0 7d914d55 (main 4b03be95) and rac3 124035e apart
# from names. It needs nothing but the OS (Windows: SetupAPI, hid.dll and XInput are loaded at run time).
# Env (RAC_ENV): DUALSENSE_OUT (testing: the reports appended to that file, a DualSense taken as connected).
rac_engine_add_module(pad SOURCES dualsense.cpp rumble.cpp pad_lights.cpp PRIVATE_DEPS rac::core)
