# src/rac/pad: the gamepad's vibration motors, a DualSense's output report (rumble, dualsense). The first extraction
# (stage A0, docs/DESIGN.md section 8): the same code in rac1 native/1.0 b5a4274f and rac3 66f6bf6 apart from names.
# Empty for now. It will be:
# rac_engine_add_module(pad SOURCES dualsense.cpp rumble.cpp DEPS rac::core)
