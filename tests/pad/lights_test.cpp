// tests/pad: each player's pad gets its own light back when its player leaves (rac/pad/pad_lights.h), with pads made up: dualsense.h's
// calls are the ones here.
#include <rac/pad/dualsense.h>
#include <rac/pad/pad_lights.h>

#include <cstdio>
#include <vector>

namespace rac::dualsense {
struct Device {
    int nth;
};
struct Sent {
    int nth;
    State state;
};
std::vector<Sent> g_sent;
int g_open = 0;
bool is_dualsense(const std::string& guid) { return guid == "dualsense"; }
bool is_dualshock4(const std::string& guid) { return guid == "dualshock 4"; }
uint8_t player_pattern(int n) { return static_cast<uint8_t>(n); }
Device* device_open(const std::string&, int nth) { return ++g_open, new Device{nth}; }
bool device_write(Device* d, const State& s, bool) { return g_sent.push_back({d->nth, s}), true; }
void device_close(Device* d) { --g_open, delete d; }
// (what the system had lit: the first pad blue, the second red)
void device_neutral(const Device* d, uint8_t& r, uint8_t& g, uint8_t& b) { r = d->nth == 1 ? 64 : 0, g = 0, b = d->nth == 1 ? 0 : 64; }
void lightbar_neutral(uint8_t& r, uint8_t& g, uint8_t& b) { r = g = 0, b = 128; }  // (the pad the vibration drives: neither of these)
}  // namespace rac::dualsense

int main() {
    using namespace rac;
    using dualsense::g_sent;
    int bad = 0;
    const auto check = [&bad](bool ok, const char* what) { std::printf("%s: %s\n", ok ? "ok" : "FAILED", what), bad += !ok; };
    pad_lights::set("an Xbox pad", 0, 1);
    check(dualsense::g_open == 0, "a pad with no light is left alone");
    for (int frame = 0; frame < 3; ++frame) pad_lights::set("dualshock 4", 0, 1), pad_lights::set("dualshock 4", 1, 2);
    check(g_sent.size() == 2 && dualsense::g_open == 2 && g_sent[0].state.blue == 255 && g_sent[1].state.red == 255 && !g_sent[1].state.motors, "each its player's colour, once");
    pad_lights::set("dualshock 4", 1, 0);
    check(g_sent.size() == 3 && g_sent[2].nth == 1 && g_sent[2].state.lightbar && g_sent[2].state.red == 64 && g_sent[2].state.blue == 0, "the second leaves: its own colour back");
    pad_lights::shutdown();
    check(g_sent.size() == 4 && g_sent[3].nth == 0 && g_sent[3].state.blue == 64 && dualsense::g_open == 0, "the game's end: the first's too, both let go");
    return bad != 0;
}
