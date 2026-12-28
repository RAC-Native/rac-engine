// tests/memcard: the pad behind the games' libpad (rac/ps2/padlib.h): what the game reads of the host's pad, of a pad script (the test
// runs' presses, RAC9_PAD_SCRIPT) and online, and the motors it sets.
#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/padlib.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
}  // namespace RAC_PS2_NS
using namespace RAC_PS2_NS;

namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))
constexpr uint32_t kData = 0x100000;
uint32_t at(uint32_t i) { return ee_read<uint8_t>(kData + i); }

void as_the_game() {
    CHECK(mtap_init() == 1 && mtap_get_connection(0) == 0 && pad_init(0) == 1);
    CHECK(pad_get_state(0, 0) == 0 && pad_read(0, 0, kData) == 0 && pad_info_mode(0, 0, 1, 0) == 0);  // (closed)
    CHECK(pad_port_open(0, 0, 0x200000) == 1 && pad_port_open(1, 0, 0x200100) == 1);
    CHECK(pad_get_state(0, 0) == 6 && pad_get_state(1, 0) == 0 && pad_get_state(0, 1) == 0 && pad_read(1, 0, kData) == 0);
    CHECK(pad_info_mode(0, 0, 1, 0) == 7 && pad_info_mode(0, 0, 4, -1) == 2 && pad_info_mode(0, 0, 4, 1) == 7 && pad_info_press_mode(0, 0) == 1);
    CHECK(pad_info_act(0, 0, -1, 0) == 2 && pad_info_act(0, 0, 1, 3) == 2 && pad_info_act(0, 0, 2, 0) == 0 && pad_info_act(0, 0, 0, 4) == 0);

    // idle, then each button: its bit low in the two bytes, its pressure full
    pad_host_set({});
    CHECK(pad_read(0, 0, kData) == 32 && at(0) == 0 && at(1) == 0x79 && at(2) == 0xff && at(3) == 0xff && at(4) == 0x80 && at(7) == 0x80);
    const uint16_t pressures[12] = {kPadRight, kPadLeft, kPadUp, kPadDown, kPadTriangle, kPadCircle, kPadCross, kPadSquare, kPadL1, kPadR1, kPadL2, kPadR2};
    for (uint32_t bit = 0; bit < 16; ++bit) {
        PadState s;
        s.buttons = static_cast<uint16_t>(1u << bit);
        pad_host_set(s);
        pad_read(0, 0, kData);
        CHECK((at(2) << 8 | at(3)) == (0xffffu ^ s.buttons));
        for (uint32_t i = 0; i < 12; ++i) CHECK(at(8 + i) == (pressures[i] == s.buttons ? 0xffu : 0u));
    }
    pad_host_set({0, 1, 2, 3, 4});
    pad_read(0, 0, kData);
    CHECK(at(4) == 3 && at(5) == 4 && at(6) == 1 && at(7) == 2);  // (the right stick first)

    // online: the tick's pad and no other
    const PadState tick{kPadStart, 9, 9, 9, 9};
    pad_host_online(&tick);
    CHECK(pad_host_seen().buttons == kPadStart && pad_host_seen().lx == 9);
    pad_host_online(nullptr);
    CHECK(pad_host_seen().buttons == 0 && pad_host_seen().lx == 1);

    // the motors
    ee_write<uint8_t>(kData, 1), ee_write<uint8_t>(kData + 1, 200);
    const uint64_t sets = pad_host_motor_sets();
    CHECK(pad_set_act_direct(0, 0, kData) == 1 && pad_host_motors().small && pad_host_motors().big == 200 && pad_host_motor_sets() == sets + 1);
    ee_write<uint8_t>(kData, 0), ee_write<uint8_t>(kData + 1, 0);
    CHECK(pad_set_act_direct(1, 0, kData) == 1 && pad_host_motors().big == 200);  // (another port's: not ours)
    CHECK(pad_set_act_direct(0, 0, kData) == 1 && !pad_host_motors().small && pad_host_motors().big == 0);
}

void a_script() {
    pad_port_open(0, 0, 0);
    pad_host_set({kPadSquare, 0x80, 0x80, 0x80, 0x80});
    const auto frame = [](uint64_t f) { return pad_host_frame(f), pad_host_seen(); };
    CHECK(frame(1).buttons == kPadSquare);  // (nothing of the script yet: the host's)
    pad_host_set({});
    CHECK(frame(9).buttons == 0);
    CHECK(frame(10).buttons == (kPadStart | kPadL1) && frame(19).buttons == (kPadStart | kPadL1));
    PadState s = frame(25);  // (a frame skipped: the last one due)
    CHECK(s.buttons == 0 && s.lx == 0 && s.ly == 0xff && s.rx == 0xff && s.ry == 0);
    pad_host_set({kPadCross, 0x40, 0x80, 0x80, 0x80});  // the host's beside it
    s = frame(26);
    CHECK(s.buttons == kPadCross && s.lx == 0x40 && s.ly == 0xff);
    pad_host_set({});
    CHECK(frame(1000).buttons == 0 && pad_host_seen().lx == 0x80);
}
}  // namespace

int main() {
    init_memory();
    if (std::getenv("RAC9_PAD_SCRIPT") != nullptr) {  // (read once, at the first use: a run of its own)
        a_script();
        return g_failed != 0;
    }
    as_the_game();
    rac::platform::set_environment("RAC9_PAD_SCRIPT", "10:start+l1,20:nosuch,21:ll+ld+rr+ru,30:-,junk");
    const std::u8string self = rac::platform::executable_path().u8string();
    CHECK(rac::platform::run_quiet({std::string(self.begin(), self.end())}) == 0);
    std::printf("pad: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
