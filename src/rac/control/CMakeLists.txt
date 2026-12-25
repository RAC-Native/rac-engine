# src/rac/control: the movement and aiming styles every game offers (docs/control-styles.md): the player's settings and
# presets, saved per player profile and in the saves (style.h), the aim's state (aim.h), R&C 3 / Deadlocked's Lock-Strafe Mode (lock.h), the trigger mapping (remap.h),
# the quick select's short press (quick_tap.h),
# a shot turned onto the aim (shot.h), the DualSense trigger effects (feel.h), the options rows and their words (menu.h).
# Host code, no EE memory and no game address: each game feeds it its hero, camera and pad and applies what it returns.
rac_engine_add_module(control SOURCES style.cpp aim.cpp lock.cpp menu.cpp DEPS rac::pad)
