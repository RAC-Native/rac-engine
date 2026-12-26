#pragma once

#include <cstdint>

namespace rac::control {
// The SDL host tracks the virtual cross separately from a physical D-pad.
// Require a direction in the game's own pad sample too (rebinding, menus).
bool android_touch_dpad(std::uint16_t buttons);
}
