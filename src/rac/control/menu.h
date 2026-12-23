#pragma once
// rac/control/menu.h — the Controls section's style rows (docs/options-menu.md 3), the same in every game: their order,
// their values and their words in English, French, German, Spanish and Italian. Each game draws them with its own menu
// code and shows only the ones it has (`shown`); stepping a row changes the Settings here (`step`).
// The words are UTF-8 with their accents: a game whose font has its own codes for them converts as it draws.

#include <string>

#include "rac/control/style.h"

namespace rac::control {

enum class Row : uint8_t {
    kStyle,             // Third Person / Modern / Lock-Strafe / First Person (the game's own ones it has)
    kAimView,           // Shoulder / Centred
    kAimDistance,       // 2.5 .. 6 in steps of 0.5
    kAimSide,           // 0 .. 1.2 in steps of 0.15
    kAimSpeedH,         // 25 .. 200 % in steps of 25
    kAimSpeedV,
    kTriggerFire,       // Off / On
    kFixedCameraAim,    // Off / On
    kMovement,          // Original / Strafing / Responsive (rac1 only)
    kVibration,         // Off / Low / High
    kAdaptiveTriggers,  // Off / On (a DualSense in use)
    kAimHeight,         // -0.5 .. 1.5 in steps of 0.1 over the game's own height (added last: the other rows keep their values)
    kGadgetModern,      // Off / On (a game with Modern gadgets: GameRows::gadgets)
    kCount
};

enum class Lang : uint8_t { kEn, kFr, kDe, kEs, kIt };

// What a game has: the styles of its own (bit 1 << Style), whether it offers the movement row, its own speed rows (RAC3's
// Rotation Speed per mode: then the aim speed rows are not shown), and whether a DualSense is in use.
struct GameRows {
    unsigned styles = 1u << static_cast<int>(Style::kThirdPerson) | 1u << static_cast<int>(Style::kModern);
    bool movement = false;
    bool own_speeds = false;
    bool dualsense = false;
    bool gadgets = false;  // gadgets of its own the Modern aim can drive (RAC2's Tractor Beam): the Modern Gadgets row
};

bool shown(Row r, const Settings& s, const GameRows& g);
// the row's next (+1) or previous (-1) value, wrapping; a style the game lacks is skipped
Settings step(Row r, Settings s, int dir, const GameRows& g);
std::string row_name(Row r, Lang l);
std::string row_value(Row r, const Settings& s, Lang l);
std::string row_help(Row r, Lang l);

}  // namespace rac::control
