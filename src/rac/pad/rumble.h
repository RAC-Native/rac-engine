#pragma once
// rac/pad/rumble.h — the gamepad's vibration motors, and a DualSense's adaptive triggers and light bar. Host code, not a
// port: each game gives it the strengths it wants (rac1: its own pulses, src/game/enhance/vibration.h; rac3: the game's
// DualShock 2 motors, src/host/host_pad.cpp, with no trigger effect nor light bar: Output's dualsense stays false).
// From src/host/rumble.h of rac1-native-game native/1.0 7d914d55 and main 4b03be95 (last changed 1ef49f0b, 2026-10-30)
// and of rac3-native-game 124035e: the same code apart from names. Moved here in stage A0 (docs/DESIGN.md section 8).
//
// GLFW reads gamepads but has no force feedback, so the pad is driven directly, with what each system has, no new
// library:
// - a DualSense (Linux and Windows): its own output report (rac/pad/dualsense.h), which sets the two actuators (as
//   left and right: a positional event is felt from its side), the adaptive triggers and the light bar. Without access
//   to the device (Linux: no udev rule for its hidraw node) the paths below are used, rumble only;
// - Linux: the kernel's force feedback on the pad's event device (/dev/input/event*, FF_RUMBLE: xpad for Xbox pads,
//   hid-playstation for the DualShock 4 and DualSense, hid-nintendo, ...), the device found by GLFW's GUID for the pad
//   (bus, vendor, product, version: the same numbers) among those with FF_RUMBLE; the desktop's rules give the seat's
//   user read and write access to a pad's event device (as Steam and SDL use it). One effect is uploaded, its strengths
//   updated in place and played again. The motors are stopped by uploading 0, playing it, then stopping it: the
//   kernel's ff-memless (behind most pad drivers) sends nothing to the pad for a stop that comes right after an upload,
//   and the pad then kept its last strength until the next event;
// - Windows: XInput's XInputSetState (xinput1_4.dll, else xinput9_1_0.dll, loaded when first needed) on every connected
//   XInput pad (and a DualShock 4 or a DualSense that Steam Input or DS4Windows presents as one);
// - elsewhere (macOS): nothing.
// The force feedback motors are set when their strength changes (in steps of 1/64) and again every half second while
// they run, each setting lasting one second at most: a game that stops calling leaves the pad still within a second.

#include <cstdint>
#include <string>
#include <vector>

namespace rac::rumble {

struct Trigger {
    uint8_t kind = 0;             // 0 off, 1 resistance (a position, b force), 2 section (a start, b end, c force),
    uint8_t a = 0, b = 0, c = 0;  // 3 vibration (a frequency in Hz, b amplitude, c position); 0..255 each
};

struct Output {
    float low = 0.0f, high = 0.0f;    // the classic pads' motors (the big slow one, the small fast one), 0..1
    float left = 0.0f, right = 0.0f;  // a DualSense's actuators, 0..1 (positional events panned between them)
    bool dualsense = false;           // the triggers and the light bar driven (Adaptive Triggers on)
    Trigger r2, l2;                   // their effects
    float health = -1.0f;             // the light bar: 0..1 the health's colour, below 0 the pad's own colour
    int player = 0;                   // 1..4: a DualSense shows that player's colour and number instead (pad_lights.h;
                                      // local multiplayer), whatever the Adaptive Triggers setting
};

// orig: (host) the pad with GLFW GUID `guid` ("" none: every motor stopped, the triggers and the light bar given back)
// driven with `out`. Once a host frame, the main thread (headless too with <prefix>DUALSENSE_OUT: dualsense.h).
void set(const std::string& guid, const Output& out);

// Several pads at once, each with its own Output (a split screen's players): the `nth` (0 the first) present pad with
// GLFW's GUID `guid`, told apart from its twins by order alone, as pad_lights does (dualsense.h device_open). A DualSense
// and a DualShock 4 by their output reports (the light too: pad_lights.h is not used for them meanwhile), the others by the
// force feedback of their own event device. Windows: XInput has no tie to GLFW's joysticks, so an XInput pad's motors are
// still every XInput pad's.
#define RAC_RUMBLE_PADS 1
struct PadOutput {
    std::string guid;
    int nth = 0;
    Output out;
};
// orig: (host) the pads of `pads` driven; one driven before and not in it given back (empty: all of them). Once a host
// frame, the main thread, in place of set (called with "" first: one pad is never driven by both)
void set_pads(const std::vector<PadOutput>& pads);

// orig: (host) every motor stopped, the triggers and the light bar given back, the devices closed (the game's end)
void shutdown();

}  // namespace rac::rumble
