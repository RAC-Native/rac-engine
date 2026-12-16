#pragma once
// rac/pad/pad_lights.h — the players' pads lit in their colours (local multiplayer: rac1 docs/multiplayer-menus.md 6, G3b).
// Host code, not a port. A DualSense shows its player's colour on the light bar and its number on the player LEDs (the
// PS5's patterns), a DualShock 4 the colour on its light bar; other pads nothing. Each pad gets a device of its own
// (dualsense.h device_open), written only when what it shows changes; the light only (its motors left to the rumble).
// The pad the rumble drives (rumble.h) is left to it: its Output carries the player then.

#include <cstdint>
#include <string>

namespace rac::pad_lights {

// orig: (host) player `n`'s colour (1 blue, 2 red, 3 green, 4 pink: the PlayStation's order), 0..255 each
void colour(int n, uint8_t& r, uint8_t& g, uint8_t& b);
// orig: (host) the pad with GLFW's GUID `guid`, the `nth` (0 the first) present with it, shows player `player` (1..4);
// 0: its own colour given back and the device let go
void set(const std::string& guid, int nth, int player);
// orig: (host) every pad given back
void shutdown();

}  // namespace rac::pad_lights
