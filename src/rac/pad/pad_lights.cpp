// rac/pad/pad_lights.cpp — the players' pads lit in their colours (see pad_lights.h). Host code, not a port.
#include <rac/pad/pad_lights.h>

#include <rac/pad/dualsense.h>

#include <cstdio>
#include <map>
#include <utility>

namespace rac::pad_lights {

namespace {
struct Lit {
    dualsense::Device* dev = nullptr;
    int player = 0;
    bool tried = false;  // (opened once: a pad without access is not tried every frame)
};
std::map<std::pair<std::string, int>, Lit> g_lit;
}  // namespace

// orig: (host) (pad_lights.h)
void colour(int n, uint8_t& r, uint8_t& g, uint8_t& b) {
    static constexpr uint8_t kColours[4][3] = {{0, 64, 255}, {255, 0, 0}, {0, 255, 0}, {255, 64, 160}};
    const int i = n >= 1 && n <= 4 ? n - 1 : 0;
    r = kColours[i][0];
    g = kColours[i][1];
    b = kColours[i][2];
}

// orig: (host) (pad_lights.h)
void set(const std::string& guid, int nth, int player) {
    if (guid.empty() || (!dualsense::is_dualsense(guid) && !dualsense::is_dualshock4(guid))) return;
    const auto key = std::make_pair(guid, nth);
    Lit& l = g_lit[key];
    if (player <= 0) {
        if (l.dev != nullptr) {
            dualsense::State s;
            s.motors = false;
            s.lightbar = true;
            dualsense::device_neutral(l.dev, s.red, s.green, s.blue);
            s.player_leds_on = true;  // (the LEDs off)
            dualsense::device_write(l.dev, s, true);
            dualsense::device_close(l.dev);
        }
        g_lit.erase(key);
        return;
    }
    if (l.dev == nullptr) {
        if (l.tried) return;
        l.tried = true;
        l.dev = dualsense::device_open(guid, nth);
        if (l.dev == nullptr) return;
    }
    if (l.player == player) return;
    dualsense::State s;
    s.motors = false;
    s.lightbar = true;
    colour(player, s.red, s.green, s.blue);
    s.player_leds_on = true;
    s.player_leds = dualsense::player_pattern(player);
    if (dualsense::device_write(l.dev, s)) l.player = player;
}

// orig: (host) (pad_lights.h)
void shutdown() {
    while (!g_lit.empty()) {
        const auto key = g_lit.begin()->first;
        set(key.first, key.second, 0);
    }
}

}  // namespace rac::pad_lights
