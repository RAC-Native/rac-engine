// tests/pad: what a DualSense and a DualShock 4 are sent and what they send (rac/pad/dualsense.h), byte by byte as Linux's hid-playstation
// and SDL lay it out, and what the vibration and the players' lights make of it (rumble.h, pad_lights.h) through the reports' file
// (RAC9_DUALSENSE_OUT: no pad needed). reports_test <scratch dir>
#include <rac/pad/dualsense.h>
#include <rac/pad/pad_lights.h>
#include <rac/pad/rumble.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace ds = rac::dualsense;
namespace rumble = rac::rumble;
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))

const std::string kUsb = "030000004c050000e60c000011010000", kBlue = "050000004c050000e60c000000010000", kDs4 = "030000004c050000cc09000011010000",
                  kXbox = "030000005e0400008e02000010010000";

void sent() {
    CHECK(ds::crc32(0, reinterpret_cast<const std::uint8_t*>("123456789"), 9) == 0xcbf43926u);
    CHECK(ds::is_dualsense(kUsb) && ds::is_dualsense(kBlue) && !ds::is_dualsense(kDs4) && !ds::is_dualsense(kXbox) && !ds::is_dualsense("") && !ds::is_dualsense("0300"));
    CHECK(ds::is_dualshock4(kDs4) && !ds::is_dualshock4(kUsb) && !ds::is_dualshock4(kXbox) && !ds::is_dualshock4(""));

    ds::State s;
    s.left = 200, s.right = 100;
    std::uint8_t r[ds::kBtSize];
    ds::report_usb(s, r);
    Bytes want(ds::kUsbSize, 0);
    want[0] = 0x02, want[1] = 0x02, want[3] = 100, want[4] = 200, want[39] = 0x04;
    CHECK(Bytes(r, r + ds::kUsbSize) == want);  // (the motors and nothing else touched)
    s.vibration_v2 = false;
    ds::report_usb(s, r);
    CHECK(r[1] == 0x03 && r[39] == 0);
    s.triggers = s.lightbar = s.player_leds_on = true;
    s.r2 = ds::trigger(2, 40, 90, 255), s.l2 = ds::trigger(3, 30, 200, 9);
    s.red = 1, s.green = 2, s.blue = 3, s.player_leds = ds::player_pattern(3);
    ds::report_usb(s, r);
    CHECK(r[1] == 0x0f && r[2] == 0x14 && r[44] == 0x15 && r[45] == 1 && r[46] == 2 && r[47] == 3);
    CHECK(r[11] == 0x02 && r[12] == 40 && r[13] == 90 && r[14] == 255 && r[22] == 0x06 && r[23] == 30 && r[24] == 200 && r[25] == 9);
    CHECK(ds::trigger(0, 9, 9, 9).mode == 0x05 && ds::trigger(1, 7, 8, 9).mode == 0x01 && ds::trigger(1, 7, 8, 9).p[2] == 0 && ds::trigger(77, 1, 1, 1).mode == 0x05);
    std::uint8_t b[ds::kBtSize];
    ds::report_bt(s, 0x1b, b);
    CHECK(b[0] == 0x31 && b[1] == 0xb0 && b[2] == 0x10 && std::memcmp(b + 3, r + 1, 47) == 0);
    Bytes all = {0xa2};
    all.insert(all.end(), b, b + 74);
    const std::uint32_t c = ds::crc32(0, all.data(), all.size());
    CHECK((b[74] | b[75] << 8 | b[76] << 16 | static_cast<std::uint32_t>(b[77]) << 24) == c);
    ds::report_ds4_usb(s, r);
    CHECK(r[0] == 0x05 && r[1] == 0x03 && r[4] == 100 && r[5] == 200 && r[6] == 1 && r[7] == 2 && r[8] == 3);
    ds::report_ds4_bt(s, b);
    CHECK(b[0] == 0x11 && b[1] == 0xc0 && std::memcmp(b + 3, r + 1, 31) == 0);
}

Bytes full_report(std::uint8_t hat_and_face, std::uint8_t b1, std::uint8_t b2) {
    Bytes p(ds::kBtSize, 0);
    p[0] = 0x31, p[2] = 0, p[3] = 255, p[4] = 128, p[5] = 127, p[6] = 255, p[9] = hat_and_face, p[10] = b1, p[11] = b2;
    Bytes all = {0xa1};
    all.insert(all.end(), p.begin(), p.end() - 4);
    const std::uint32_t c = ds::crc32(0, all.data(), all.size());
    for (int i = 0; i < 4; ++i) p[static_cast<std::size_t>(74 + i)] = static_cast<std::uint8_t>(c >> (8 * i));
    return p;
}
std::string held(const ds::Input& in) {  // the buttons by GLFW's order
    std::string s;
    for (int i = 0; i < 15; ++i)
        if (in.buttons[i]) s += "abxylrsogLR^>v<"[i];
    return s;
}
void received() {
    ds::Input in;
    const auto buttons = [&](std::uint8_t a, std::uint8_t b, std::uint8_t c) {
        const Bytes p = full_report(a, b, c);
        CHECK(ds::decode_bt(p.data(), p.size(), in) == 0x31);
        return held(in);
    };
    CHECK(buttons(8, 0, 0).empty());
    CHECK(in.axes[0] == -1.0f && in.axes[1] == 1.0f && std::fabs(in.axes[2]) < 0.01f && std::fabs(in.axes[3]) < 0.01f && in.axes[4] == 1.0f && in.axes[5] == -1.0f);
    CHECK(buttons(0x28, 0, 0) == "a" && buttons(0x48, 0, 0) == "b" && buttons(0x18, 0, 0) == "x" && buttons(0x88, 0, 0) == "y");
    CHECK(buttons(8, 0x03, 0) == "lr" && buttons(8, 0x10, 0) == "s" && buttons(8, 0x20, 0) == "o" && buttons(8, 0xc0, 1) == "gLR" && buttons(8, 0x0c, 0).empty());
    const char* const hats[] = {"^", "^>", ">", ">v", "v", "v<", "<", "^<"};
    for (std::uint8_t h = 0; h < 8; ++h) CHECK(buttons(h, 0, 0) == hats[h]);

    // damaged, cut or another's: nothing changes
    Bytes p = full_report(0x28, 0, 0);
    const ds::Input was = in;
    p[20] ^= 1;
    CHECK(ds::decode_bt(p.data(), p.size(), in) == 0 && ds::decode_bt(p.data(), 40, in) == 0 && ds::decode_bt(p.data(), 0, in) == 0 && held(in) == held(was));
    const std::uint8_t simple[10] = {0x01, 255, 128, 128, 0, 0x28, 0x01, 0, 0, 255};
    CHECK(ds::decode_bt(simple, 9, in) == 0 && ds::decode_bt(simple, 10, in) == 1 && held(in) == "al" && in.axes[0] == 1.0f && in.axes[3] == -1.0f && in.axes[5] == 1.0f);

    // which state is played with: the simple mode's is GLFW's, the full one's is ours, and a pad gone silent holds nothing
    ds::BtInput bt;
    CHECK(bt.feed(simple, 10, 100) == 1 && !bt.state(100, in) && !bt.full());
    p = full_report(0x28, 0, 0);
    CHECK(bt.feed(p.data(), p.size(), 1000) == 0x31 && bt.state(1000 + ds::BtInput::kSilentMs, in) && held(in) == "a");
    CHECK(bt.state(1001 + ds::BtInput::kSilentMs, in) && held(in).empty() && in.axes[4] == -1.0f);
    p[30] ^= 1;
    CHECK(bt.feed(p.data(), p.size(), 9000) == 0 && bt.last() == 1000);
}

// the reports written since the last call, one after another
std::vector<Bytes> written(const fs::path& file, std::size_t size = ds::kUsbSize) {
    static std::map<std::string, std::size_t> from;
    std::ifstream f(file, std::ios::binary);
    const Bytes all{std::istreambuf_iterator<char>(f), {}};
    std::size_t& at = from[file.string()];
    CHECK((all.size() - at) % size == 0);
    std::vector<Bytes> r;
    for (; at + size <= all.size(); at += size) r.emplace_back(all.begin() + static_cast<std::ptrdiff_t>(at), all.begin() + static_cast<std::ptrdiff_t>(at + size));
    return r;
}

void driven(const fs::path& dir) {
    const fs::path out = dir / "out", second = dir / "out.1";
#if defined(_WIN32)
    _putenv_s("RAC9_DUALSENSE_OUT", out.string().c_str());
#else
    setenv("RAC9_DUALSENSE_OUT", out.c_str(), 1);
#endif
    rumble::Output o;
    rumble::set(kUsb, o);
    CHECK(!fs::exists(out));  // (nothing to show: the pad left alone)
    o.left = 1.0f, o.right = 0.5f;
    rumble::set(kUsb, o), rumble::set(kUsb, o);
    std::vector<Bytes> w = written(out);
    CHECK(w.size() == 1 && w[0][4] == 255 && w[0][3] == 128 && w[0][2] == 0);  // (once: the same strengths are not sent again)
    o = {};
    o.dualsense = true, o.health = 1.0f, o.r2 = {1, 50, 60, 0};
    rumble::set(kUsb, o);
    o.health = 0.0f;
    rumble::set(kUsb, o);
    w = written(out);
    CHECK(w.size() == 2 && w[0][3] == 0 && w[0][4] == 0 && w[0][11] == 0x01 && w[0][12] == 50 && w[0][13] == 60 && w[0][22] == 0x05);
    CHECK(w[0][45] == 0 && w[0][46] == 191 && w[1][45] == 191 && w[1][46] == 0);  // (green, then red)
    o = {};
    rumble::set(kUsb, o), rumble::set(kUsb, o);  // the setting off: the triggers let go and the light given back, once
    w = written(out);
    CHECK(!w.empty() && (w[0][1] & 0x0c) == 0x0c && w[0][11] == 0x05 && w[0][22] == 0x05 && (w[0][2] & 0x04) != 0 && w[0][47] == 128);
    CHECK(w.size() == 2 && (w[1][1] & 0x0c) == 0 && (w[1][2] & 0x04) == 0);
    o.left = NAN, o.right = 7.0f, o.player = 2;
    rumble::set(kUsb, o);
    w = written(out);
    CHECK(w.size() == 1 && w[0][4] == 0 && w[0][3] == 255 && w[0][45] == 255 && w[0][47] == 0 && w[0][44] == ds::player_pattern(2));
    rumble::set("", {});  // no pad: stilled
    w = written(out);
    CHECK(!w.empty() && w.back()[3] == 0 && w.back()[4] == 0);

    // two players with the same pad: each its own; one leaves
    rumble::Output a, b;
    a.left = 1.0f, a.player = 1, b.right = 1.0f, b.player = 2;
    rumble::set_pads({{kUsb, 0, a}, {kUsb, 1, b}});
    w = written(out);
    CHECK(w.size() == 1 && w[0][4] == 255 && w[0][3] == 0 && w[0][47] == 255);
    w = written(second);
    CHECK(w.size() == 1 && w[0][4] == 0 && w[0][3] == 255 && w[0][45] == 255);
    rumble::set_pads({{kUsb, 0, a}});
    CHECK(written(out).empty());
    w = written(second);
    CHECK(w.size() == 1 && w[0][3] == 0 && w[0][44] == 0);
    rumble::shutdown();
    CHECK(written(out).size() == 1);

    // the players' lights alone: the vibration left to whoever has it
    rac::pad_lights::set(kUsb, 0, 3), rac::pad_lights::set(kUsb, 0, 3), rac::pad_lights::set(kUsb, 0, 4), rac::pad_lights::set("", 0, 1);
    w = written(out);
    CHECK(w.size() == 2 && w[0][1] == 0 && w[0][39] == 0 && w[0][46] == 255 && w[0][44] == ds::player_pattern(3) && w[1][45] == 255 && w[1][46] == 64 && w[1][47] == 160);
    rac::pad_lights::shutdown();
    w = written(out);
    CHECK(w.size() == 1 && w[0][44] == 0 && w[0][47] == 128);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::printf("reports_test <scratch dir>\n"), 2;
    fs::remove_all(argv[1]);
    fs::create_directories(argv[1]);
    sent();
    received();
    driven(argv[1]);
    std::printf("pad reports: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
