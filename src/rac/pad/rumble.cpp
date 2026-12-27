// rac/pad/rumble.cpp — the gamepad's vibration motors (see rumble.h). Host code, not a port.
// From src/host/rumble.cpp of rac1-native-game native/1.0 7d914d55 and main 4b03be95 (last changed 1ef49f0b, 2026-10-30)
// and of rac3-native-game 124035e: the same code apart from names. Moved here in stage A0 (docs/DESIGN.md section 8).
#include <rac/pad/rumble.h>

#include <rac/pad/dualsense.h>
#include <rac/pad/pad_lights.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <utility>

#if defined(__linux__)
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__WIIU__)
#include <vpad/input.h>
#elif defined(__PROSPERO__)
extern "C" __attribute__((weak)) int rac_ps5_rumble(int, int) { return 0; }  // (tools/ps5/title/ps5_glfw.c's, where it is linked)
extern "C" __attribute__((weak)) void rac_ps5_triggers(const unsigned char*, const unsigned char*) {}  // (ps5_triggers.c's)
extern "C" __attribute__((weak)) void rac_ps5_light(int, int, int, int) {}
#endif

namespace rac::rumble {

namespace {
using Clock = std::chrono::steady_clock;

struct State {
    std::string guid;           // the pad driven ("" none)
    int low = 0, high = 0;      // the strengths last set, in 64ths
    Clock::time_point last{};   // when they were last set
    bool tried = false;         // the device looked for (once per pad)
    bool hid = false;           // a DualSense driven by its output report (dualsense.h), else the motors below
    bool triggers_held = false; // its triggers' effects set (given back when the setting goes off or the pad changes)
    bool light_held = false;    // its light bar set
    dualsense::Device* dev = nullptr;  // (set_pads: a device of its own; null: dualsense.h's open / write / close)
    bool ds4 = false;           // (set_pads: a DualShock 4, its motors the big and the small one)
#if defined(__linux__)
    int fd = -1;
    int effect = -1;
#endif
};
State g_state;                                     // (set's)
std::map<std::pair<std::string, int>, State> g_pads;  // (set_pads')

constexpr int kSteps = 64;
constexpr auto kRefresh = std::chrono::milliseconds(500);
constexpr uint16_t kLengthMs = 1000;

#if defined(__linux__)
// orig: (host) bit `n` of a bit array
bool test_bit(const unsigned long* bits, int n) {
    constexpr int kBits = 8 * sizeof(unsigned long);
    return (bits[n / kBits] >> (n % kBits)) & 1ul;
}

// orig: (host) GLFW's GUID for an evdev device (linux_joystick.c: the bus, vendor, product and version, little-endian,
// each followed by two zero bytes)
std::string evdev_guid(const input_id& id) {
    char g[33];
    std::snprintf(g, sizeof g, "%02x%02x0000%02x%02x0000%02x%02x0000%02x%02x0000", id.bustype & 0xff, id.bustype >> 8, id.vendor & 0xff,
                  id.vendor >> 8, id.product & 0xff, id.product >> 8, id.version & 0xff, id.version >> 8);
    return g;
}

// orig: (host) the event device's effect removed, the device closed
void close_device(State& s) {
    if (s.fd >= 0) {
        if (s.effect >= 0) ioctl(s.fd, EVIOCRMFF, s.effect);
        close(s.fd);
    }
    s.fd = -1;
    s.effect = -1;
}

// orig: (host) the event device with FF_RUMBLE whose GUID is `guid`, the `nth` of them
void open_device(State& s, const std::string& guid, int nth) {
    int seen = 0;
    for (int i = 0; i < 64; ++i) {
        char path[32];
        std::snprintf(path, sizeof path, "/dev/input/event%d", i);
        const int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        input_id id{};
        unsigned long ff[(FF_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long))] = {};
        if (ioctl(fd, EVIOCGID, &id) == 0 && evdev_guid(id) == guid && ioctl(fd, EVIOCGBIT(EV_FF, sizeof ff), ff) >= 0 &&
            test_bit(ff, FF_RUMBLE) && seen++ == nth) {
            s.fd = fd;
            char name[128] = {};
            ioctl(fd, EVIOCGNAME(sizeof name), name);
            std::printf("[rumble] %s (%s): force feedback\n", path, name);
            std::fflush(stdout);
            return;
        }
        close(fd);
    }
    std::printf("[rumble] no force feedback device for the pad %s (or no write access to it)\n", guid.c_str());
    std::fflush(stdout);
}

// orig: (host) the motors set (in 64ths): the effect uploaded and played, and stopped at 0
bool write_motors(State& s, int low, int high) {
    if (s.fd < 0) return false;
    ff_effect e{};
    e.type = FF_RUMBLE;
    e.id = static_cast<int16_t>(s.effect);
    e.u.rumble.strong_magnitude = static_cast<uint16_t>(low * 0xffff / kSteps);
    e.u.rumble.weak_magnitude = static_cast<uint16_t>(high * 0xffff / kSteps);
    e.replay.length = kLengthMs;
    if (ioctl(s.fd, EVIOCSFF, &e) < 0) {
        if (errno == ENODEV) close_device(s);
        return false;
    }
    s.effect = e.id;
    // played even at 0, then stopped: ff-memless (most pad drivers) restarts a playing effect after an upload at its
    // next tick, and a stop written before that tick is taken as the stop of an effect not playing, which sends
    // nothing to the pad (it kept its last strength). Played, the 0 is sent at once; the stop then ends the effect.
    input_event ev{};
    ev.type = EV_FF;
    ev.code = static_cast<uint16_t>(s.effect);
    ev.value = 1;
    bool ok = write(s.fd, &ev, sizeof ev) == static_cast<ssize_t>(sizeof ev);
    if (low == 0 && high == 0) {
        ev.value = 0;
        ok = write(s.fd, &ev, sizeof ev) == static_cast<ssize_t>(sizeof ev) && ok;
    }
    return ok;
}
#elif defined(_WIN32)
struct XInputVibration {
    WORD left, right;
};
using SetStateFn = DWORD(WINAPI*)(DWORD, XInputVibration*);
// orig: (host) XInputSetState, loaded when first needed
SetStateFn xinput_set() {
    static SetStateFn fn = [] {
        HMODULE m = LoadLibraryA("xinput1_4.dll");
        if (m == nullptr) m = LoadLibraryA("xinput9_1_0.dll");
        return m != nullptr ? reinterpret_cast<SetStateFn>(GetProcAddress(m, "XInputSetState")) : nullptr;
    }();
    return fn;
}
// orig: (host) (XInput: no device of its own)
void close_device(State&) {}
// orig: (host) (XInput: no device of its own)
void open_device(State&, const std::string&, int) {}
// orig: (host) the motors set (in 64ths) on every XInput pad
bool write_motors(State&, int low, int high) {
    SetStateFn fn = xinput_set();
    if (fn == nullptr) return false;
    XInputVibration v{static_cast<WORD>(low * 0xffff / kSteps), static_cast<WORD>(high * 0xffff / kSteps)};
    bool any = false;
    for (DWORD i = 0; i < 4; ++i) any |= fn(i, &v) == ERROR_SUCCESS;  // (ERROR_DEVICE_NOT_CONNECTED for the empty slots)
    return any;
}
#elif defined(__WIIU__)
// orig: (host) the GamePad's one motor (VPAD), stopped. From rac1-native-game port/wiiu 58ad18c
void close_device(State&) { VPADStopMotor(VPAD_CHAN_0); }
// orig: (host) (nothing to open: the GamePad)
void open_device(State&, const std::string&, int) {}
// orig: (host) the GamePad's motor at the stronger of the two strengths: a 120-bit pattern (~1 s at 120 Hz) whose share of
// set bits is that strength in 64ths
bool write_motors(State&, int low, int high) {
    const int m = low > high ? low : high;
    if (m <= 0) {
        VPADStopMotor(VPAD_CHAN_0);
        return true;
    }
    uint8_t pattern[15] = {};
    constexpr int kBits = 120;
    for (int i = 0; i < kBits; ++i)
        if (((i * m) % kSteps) + m >= kSteps) pattern[i >> 3] |= static_cast<uint8_t>(0x80u >> (i & 7));
    return VPADControlMotor(VPAD_CHAN_0, pattern, kBits) == 0;
}
#elif defined(__PROSPERO__)
// orig: (host) the PS5's own pad: its motors stopped
void close_device(State&) { rac_ps5_rumble(0, 0); }
// orig: (host) (nothing to open: the display's part has it)
void open_device(State&, const std::string&, int) {}
// orig: (host) the pad's two motors
bool write_motors(State&, int low, int high) { return rac_ps5_rumble(low * 255 / kSteps, high * 255 / kSteps) != 0; }
#else
// orig: (host) (none elsewhere)
void close_device(State&) {}
// orig: (host) (none elsewhere)
void open_device(State&, const std::string&, int) {}
// orig: (host) (none elsewhere)
bool write_motors(State&, int, int) { return false; }
#endif

// orig: (host) a strength in 64ths
int steps(float v) { return static_cast<int>(std::lround(std::fmin(std::fmax(v, 0.0f), 1.0f) * kSteps)); }
// orig: (host) a strength in 255ths
uint8_t byte(float v) { return static_cast<uint8_t>(std::lround(std::fmin(std::fmax(v, 0.0f), 1.0f) * 255.0f)); }

// orig: (host) the DualSense's report for `out` written: the triggers' effects and the light bar while the setting is
// on, given back to neutral (effects off, the pad's own colour) once when it goes off
void hid_write(State& s, const Output& out, bool now = false) {
    dualsense::State d;
    d.left = byte(s.ds4 ? out.low : out.left);
    d.right = byte(s.ds4 ? out.high : out.right);
    if (out.dualsense || s.triggers_held) {
        d.triggers = true;
        if (out.dualsense) {
            d.r2 = dualsense::trigger(out.r2.kind, out.r2.a, out.r2.b, out.r2.c);
            d.l2 = dualsense::trigger(out.l2.kind, out.l2.a, out.l2.b, out.l2.c);
        }
    }
    const bool light = (out.dualsense && out.health >= 0.0f) || out.player > 0;
    if (out.player > 0) {  // the player's colour and number (local multiplayer: pad_lights.h)
        d.lightbar = true;
        pad_lights::colour(out.player, d.red, d.green, d.blue);
        d.player_leds_on = true;
        d.player_leds = dualsense::player_pattern(out.player);
    } else if (light) {  // the health's colour: green when full, through yellow to red, a little dimmed
        const float h = std::fmin(std::fmax(out.health, 0.0f), 1.0f);
        d.lightbar = true;
        d.red = byte(0.75f * std::fmin(1.0f, 2.0f * (1.0f - h)));
        d.green = byte(0.75f * std::fmin(1.0f, 2.0f * h));
        d.blue = 0;
    } else if (s.light_held) {
        d.lightbar = true;
        if (s.dev != nullptr) dualsense::device_neutral(s.dev, d.red, d.green, d.blue);
        else dualsense::lightbar_neutral(d.red, d.green, d.blue);
        d.player_leds_on = true;  // (a player's number put out)
    }
    if (!(s.dev != nullptr ? dualsense::device_write(s.dev, d, now) : dualsense::write(d, now))) return;
    s.triggers_held = out.dualsense;
    s.light_held = light;
}

#if defined(__PROSPERO__)
// orig: (host) the console's pad: the triggers' effects and the light bar while the setting is on, given back once when it goes off
void console_write(State& s, const Output& out) {
    if (out.dualsense || s.triggers_held) {
        const unsigned char l2[4] = {out.l2.kind, out.l2.a, out.l2.b, out.l2.c}, r2[4] = {out.r2.kind, out.r2.a, out.r2.b, out.r2.c}, none[4] = {};
        rac_ps5_triggers(out.dualsense ? l2 : none, out.dualsense ? r2 : none);
    }
    const bool light = out.dualsense && out.health >= 0.0f;
    const float h = std::fmin(std::fmax(out.health, 0.0f), 1.0f);
    if (light) rac_ps5_light(1, byte(0.75f * std::fmin(1.0f, 2.0f * (1.0f - h))), byte(0.75f * std::fmin(1.0f, 2.0f * h)), 0);
    else if (s.light_held) rac_ps5_light(0, 0, 0, 0);
    s.triggers_held = out.dualsense;
    s.light_held = light;
}
#endif

// orig: (host) the pad driven let go: motors still, triggers and light bar given back, the device closed
void release(State& s) {
#if defined(__PROSPERO__)
    console_write(s, Output{});
#endif
    if (s.hid) {
        hid_write(s, Output{}, true);
        if (s.dev != nullptr) dualsense::device_close(s.dev);
        else dualsense::close();
    } else {
        if (s.low != 0 || s.high != 0) write_motors(s, 0, 0);
        close_device(s);
    }
}

// orig: (host) the pad of `s` driven with `out`: its device looked for when it first vibrates (or shows something)
void drive(State& s, const Output& out, int nth, bool own) {
#if defined(__PROSPERO__)
    console_write(s, out);
#endif
    const int l = steps(out.low), h = steps(out.high);
    const bool running = l != 0 || h != 0 || out.left > 0.0f || out.right > 0.0f;
    if (!s.tried && (running || out.dualsense || out.player > 0)) {
        s.tried = true;
        if (own) {
            s.ds4 = dualsense::is_dualshock4(s.guid);
            if (s.ds4 || dualsense::is_dualsense(s.guid)) s.dev = dualsense::device_open(s.guid, nth);
            s.hid = s.dev != nullptr;
        } else {
            s.hid = dualsense::is_dualsense(s.guid) && dualsense::open(s.guid);
        }
        if (!s.hid) open_device(s, s.guid, nth);
    }
    if (s.hid) {
        hid_write(s, out);
        return;
    }
    const Clock::time_point now = Clock::now();
    if (l == s.low && h == s.high && (!(l != 0 || h != 0) || now - s.last < kRefresh)) return;
    if (!s.tried) return;  // (never vibrated: nothing to stop)
    write_motors(s, l, h);
    s.low = l;
    s.high = h;
    s.last = now;
}
}  // namespace

// orig: (host) (rumble.h)
void set(const std::string& guid_in, const Output& out_in) {
    State& s = g_state;
#if defined(__WIIU__)
    // (the GamePad, whatever the guid: its one motor at the stronger of the two, a faint one left off)
    const std::string guid = guid_in.empty() ? std::string("vpad0") : guid_in;
    Output out = out_in;
    const float peak = std::fmax(std::fmax(out.low, out.high), std::fmax(out.left, out.right));
    out.low = out.high = peak > 0.05f ? peak : 0.0f;
    out.left = out.right = 0.0f;
    out.dualsense = false;
#else
    const std::string& guid = guid_in;
    const Output& out = out_in;
#endif
    if (guid != s.guid) {  // another pad (or none): the old one stilled, the new one looked for when it first vibrates
        release(s);
        s = State{};
        s.guid = guid;
    }
    if (guid.empty()) return;
    drive(s, out, 0, false);
}

// orig: (host) (rumble.h)
void set_pads(const std::vector<PadOutput>& pads) {
    for (auto it = g_pads.begin(); it != g_pads.end();) {
        bool kept = false;
        for (const PadOutput& p : pads) kept |= p.guid == it->first.first && p.nth == it->first.second;
        if (!kept) release(it->second);
        it = kept ? std::next(it) : g_pads.erase(it);
    }
    for (const PadOutput& p : pads) {
        if (p.guid.empty()) continue;
        State& s = g_pads[{p.guid, p.nth}];
        s.guid = p.guid;
        drive(s, p.out, p.nth, true);
    }
}

// orig: (host) (rumble.h)
void shutdown() {
    set_pads({});
    release(g_state);
    g_state = State{};
}

}  // namespace rac::rumble
