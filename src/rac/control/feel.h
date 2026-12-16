#pragma once
// rac/control/feel.h — a DualSense's triggers for the Modern style (rac1 vibration.cpp's choices, game-neutral): L2 a
// light resistance while it aims, R2 an effect by the kind of weapon in hand. The device side is rac::rumble (pad module):
// put these in its Output (dualsense true) once a frame; neutral (kind 0) in menus, pauses and loads.

#include "rac/control/style.h"
#include "rac/pad/rumble.h"

namespace rac::control {

enum class WeaponFeel : uint8_t {
    kNone,       // the wrench, a gadget: no effect
    kSemi,       // one shot a press (a blaster): a click near the end of the travel
    kAuto,       // held fire (a machine gun, a flamethrower): a light vibration while held
    kHeavy,      // a launcher: a stiff section
};

struct TriggerFeel {
    rac::rumble::Trigger l2, r2;
    bool on = false;  // false: Output's dualsense left false (the pad's own triggers)
};

inline TriggerFeel trigger_feel(const Settings& s, bool gameplay, bool aiming, WeaponFeel w) {
    TriggerFeel f;
    if (!s.adaptive_triggers || s.style != Style::kModern || !gameplay) return f;
    f.on = true;
    f.l2 = rac::rumble::Trigger{1, 40, 60, 0};  // resistance from 40 / 255 of the travel, light
    if (!aiming) return f;
    switch (w) {
        case WeaponFeel::kSemi: f.r2 = rac::rumble::Trigger{2, 90, 160, 180}; break;
        case WeaponFeel::kAuto: f.r2 = rac::rumble::Trigger{3, 20, 120, 60}; break;
        case WeaponFeel::kHeavy: f.r2 = rac::rumble::Trigger{2, 60, 200, 255}; break;
        case WeaponFeel::kNone: break;
    }
    return f;
}

}  // namespace rac::control
