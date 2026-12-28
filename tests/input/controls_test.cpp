// tests/input: the player's controls as a whole (rac/input/host_input.h): every key and button through the file and back, files that are
// damaged, what each device does to the pad's packet, the Controls page's groups and names, the other players' own files.
//   controls_test <scratch dir>
#include <rac/input/host_input.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace hi = rac::host_input;
namespace fs = std::filesystem;
using P = hi::PadControl;
using K = hi::InputKind;
using hi::Device;

namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))

std::vector<hi::HostInput>& of(hi::Bindings& b, P c) { return b.map[static_cast<std::size_t>(c)]; }
hi::HostInput key(int c) { return {K::kKey, c, 1}; }
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
hi::HostState with_pad() {
    hi::HostState s;
    s.pad_present = true;
    return s;
}

// every input there is, as the file writes it, read back
std::vector<hi::HostInput> every_input() {
    std::vector<hi::HostInput> all;
    for (int k = hi::KEY_SPACE; k <= hi::KEY_LAST; ++k) all.push_back(key(k));
    for (int m = 0; m < 8; ++m) all.push_back({K::kMouseButton, m, 1});
    for (int b = 0; b < 15; ++b) all.push_back({K::kPadButton, b, 1});
    for (const int sign : {1, -1}) {
        for (int a = 0; a < 2; ++a) all.push_back({K::kMouseAxis, a, sign});
        for (int a = 0; a < 6; ++a) all.push_back({K::kPadAxis, a, sign});
        all.push_back({K::kMouseWheel, 0, sign});
    }
    return all;
}
void names() {
    std::set<std::string> seen;
    for (const hi::HostInput& in : every_input()) {
        const std::string s = hi::input_to_string(in);
        hi::HostInput back;
        CHECK(hi::input_from_string(s, back) && back == in);
        CHECK(seen.insert(s).second);
        for (const hi::PadStyle st : {hi::PadStyle::kPlayStation, hi::PadStyle::kXbox, hi::PadStyle::kNintendo, hi::PadStyle::kGeneric})
            CHECK(!hi::input_label(in, st).empty() && hi::input_label(in, st) != "?");
    }
    hi::HostInput kept = key(hi::KEY_A);
    for (const char* bad : {"", ":", "key", "key:", "key:+a", "key:f0", "key:f26", "key:7777777777777777777", "key:31", "key:-5", "key:A", "mouse:x", "mouse:+z", "mouse:+left",
                            "mouse:+wheelup", "pad:", "pad:+a", "pad:?", "pad:c", "joy:a", "none"})
        CHECK(!hi::input_from_string(bad, kept) && kept == key(hi::KEY_A));
    CHECK(hi::input_from_string("pad:lefttrigger", kept) && kept == (hi::HostInput{K::kPadAxis, hi::AXIS_LEFT_TRIGGER, 1}));
}

// a file as a player may leave it: what can be read is, the rest keeps its default and is said
void a_players_file() {
    const hi::Bindings def = hi::default_bindings();
    std::vector<std::string> said;
    hi::Bindings b = hi::bindings_from_text("\r\n  cross=key:p ,, key:p,pad:a # jump\r\ncircle =\r\nnonsense\r\nfly = key:a\r\nsquare = key:nokey, mouse:left\r\n"
                                            "mouse_sensitivity = 2.5\r\naim_sensitivity = -1\r\nmouse_mode = stick\r\nmouse_look = 0\r\ninvert_look_y = 1", &said);
    CHECK(of(b, P::kCross) == (std::vector{key(hi::KEY_P), hi::HostInput{K::kPadButton, hi::PAD_A, 1}}));
    CHECK(of(b, P::kCircle).empty() && of(b, P::kSquare).size() == 1 && b.map[static_cast<std::size_t>(P::kStart)] == def.map[static_cast<std::size_t>(P::kStart)]);
    CHECK(b.mouse_sensitivity == 2.5f && b.aim_sensitivity == def.aim_sensitivity && b.mouse_mode == hi::MouseMode::kStick && !b.mouse_look && b.invert_look_y);
    CHECK(said.size() == 4 && said[0].find("line 4") == 0);  // (nonsense, fly, nokey, -1)
    for (const char* v : {"mouse_sensitivity = 0", "mouse_sensitivity = nan", "mouse_sensitivity = inf", "mouse_sensitivity = 1e9", "mouse_sensitivity ="})
        CHECK(hi::bindings_from_text(v).mouse_sensitivity == def.mouse_sensitivity);
    CHECK(hi::bindings_from_text("").map == def.map);

    // any bindings survive the file; a file cut anywhere, or with bytes of it changed, is read without harm
    std::mt19937 rng(7);
    const std::vector<hi::HostInput> all = every_input();
    for (int round = 0; round < 50; ++round) {
        hi::Bindings r = def;
        for (int c = 0; c < static_cast<int>(P::kChat); ++c) {
            r.map[static_cast<std::size_t>(c)].clear();
            for (unsigned n = rng() % 4; n > 0; --n) {
                const hi::HostInput in = all[rng() % all.size()];
                auto& v = r.map[static_cast<std::size_t>(c)];
                if (std::find(v.begin(), v.end(), in) == v.end()) v.push_back(in);
            }
        }
        r.mouse_sensitivity = static_cast<float>(1 + rng() % 400) * 0.05f;
        r.menu_mouse = rng() % 2 != 0;
        std::string text = hi::bindings_to_text(r);
        const hi::Bindings back = hi::bindings_from_text(text);
        CHECK(back.map == r.map && near(back.mouse_sensitivity, r.mouse_sensitivity) && back.menu_mouse == r.menu_mouse);
        for (int k = 0; k < 20; ++k) text[rng() % text.size()] = static_cast<char>(rng());
        text.resize(rng() % text.size());
        const hi::Bindings hurt = hi::bindings_from_text(text);
        CHECK(hurt.mouse_sensitivity > 0.0f && hurt.mouse_sensitivity <= 100.0f);
        for (const auto& v : hurt.map)
            for (const hi::HostInput& in : v) CHECK(std::find(all.begin(), all.end(), in) != all.end());
    }
}

void the_packet() {
    hi::Bindings b = hi::default_bindings();
    std::uint8_t p[6];
    // each button of a gamepad, and no other bit with it
    for (int i = 0; i < hi::kButtonCount; ++i) {
        const P c = static_cast<P>(i);
        hi::HostState s = with_pad();
        const hi::HostInput in = hi::device_inputs(b, c, Device::kPad).at(0);
        (in.kind == K::kPadButton ? void(s.pad_buttons[static_cast<std::size_t>(in.code)] = true) : void(s.pad_axes[static_cast<std::size_t>(in.code)] = 1.0f));
        const hi::PadOutput o = hi::compute(b, s);
        CHECK(o.held == hi::control_info(c).bit && o.key_held == 0 && o.lx == 0.0f && o.ry == 0.0f);
        hi::to_packet(o, p);
        CHECK((p[0] << 8 | p[1]) == (0xffff ^ hi::control_info(c).bit) && p[2] == 0x7f && p[5] == 0x7f);
        s.pad_present = false;  // (unplugged while held)
        CHECK(hi::compute(b, s).held == 0);
    }
    // the sticks: the ends, the corner of a round stick, a pad and a key together
    hi::HostState s = with_pad();
    s.pad_axes = {-1.0f, 1.0f, 0.7071f, -0.7071f, -1.0f, -1.0f};
    hi::to_packet(hi::compute(b, s), p);
    CHECK(p[4] <= 1 && p[5] >= 254 && p[2] >= 254 && p[3] <= 1);
    b.invert_look_y = true;
    hi::to_packet(hi::compute(b, s), p);
    CHECK(p[3] >= 254 && p[2] >= 254);
    b.invert_look_y = false;
    s = with_pad();
    s.keys[hi::KEY_A] = s.keys[hi::KEY_D] = true;
    CHECK(hi::compute(b, s).lx == 0.0f && hi::compute(b, s).key_left == 1.0f && hi::compute(b, s).key_right == 1.0f);
    s.pad_axes[hi::AXIS_LEFT_X] = -0.5f;
    s.keys[hi::KEY_D] = false;
    CHECK(hi::compute(b, s).lx == -1.0f);
    // a trigger by degrees: a press past a little of its travel, at rest none
    s = with_pad();
    CHECK(hi::compute(b, s).held == 0);
    s.pad_axes[hi::AXIS_LEFT_TRIGGER] = 0.2f;
    CHECK(hi::compute(b, s).held == hi::control_info(P::kL2).bit);

    // the mouse: a stick, or the camera's own angles
    s = {};
    s.mouse_dx = 10.0f, s.mouse_dy = -5.0f;
    hi::PadOutput o = hi::compute(b, s, false);
    CHECK(o.rx > 0.4f && o.ry < 0.0f && o.look_x == 0.0f);
    b.mouse_sensitivity = 2.0f, b.aim_sensitivity = 0.5f;
    o = hi::compute(b, s, true);
    CHECK(o.rx == 0.0f && o.ry == 0.0f && near(o.look_x, 10 * 2 * hi::kDirectRadPerPixel) && near(o.look_y, -5 * 2 * hi::kDirectRadPerPixel));
    CHECK(near(o.aim_x, o.look_x / 2) && near(o.aim_y, o.look_y / 2));
    b.invert_look_y = true;
    CHECK(hi::compute(b, s, true).look_y > 0.0f);
    of(b, P::kRightStickRight).clear();  // (unbound)
    CHECK(hi::compute(b, s, true).look_x == 0.0f);

    // the hoverboard's keys
    b = hi::default_bindings();
    s = {};
    s.keys[hi::KEY_W] = s.keys[hi::KEY_D] = true;
    o = hi::compute(b, s);
    hi::board_steer_keys(o);
    CHECK(o.lx == 1.0f && o.ly == 0.0f);
    s.keys[hi::KEY_A] = true;
    o = hi::compute(b, s);
    const float ly = o.ly;
    hi::board_steer_keys(o);
    CHECK(o.lx == 0.0f && o.ly == ly);
    s = {};
    s.keys[hi::KEY_UP] = s.keys[hi::KEY_LEFT] = true;
    o = hi::compute(b, s);
    hi::board_steer_keys(o);
    CHECK(o.lx == -1.0f && (o.held & hi::control_info(P::kUp).bit) == 0);
}

void wheel() {
    const hi::Bindings b = hi::default_bindings();
    hi::WheelPulse w;
    hi::HostState s;
    const auto run = [&](int frames) {  // each frame: + a notch up, - down, . none
        std::string t;
        for (int i = 0; i < frames; ++i) w.frame(s), t += s.wheel_up ? '+' : s.wheel_down ? '-' : '.';
        return t;
    };
    w.scroll(2.0);
    CHECK(run(5) == "+.+..");
    w.scroll(0.4), w.scroll(0.4);
    CHECK(run(2) == "..");
    w.scroll(0.4);
    CHECK(run(3) == "+..");
    w.scroll(-100.0);  // (a touchpad's throw: a few, not a hundred)
    CHECK(run(12) == "-.-.-.-.....");
    w.scroll(-3.0), w.clear();
    CHECK(run(2) == "..");
    s.wheel_up = true;
    CHECK(hi::compute(b, s).prev_item && !hi::compute(b, s).next_item);
}

void several_pads() {
    hi::HostState s;
    const float none[6] = {0, 0, 0, 0, -1, -1}, a[6] = {0.5f, 0, 0, 0.1f, -1, 0}, c[6] = {0.1f, -0.9f, 0, 0, -0.5f, -1};
    bool idle[15] = {}, held[15] = {};
    held[3] = true;
    CHECK(!hi::pad_held(idle, none) && hi::pad_held(held, none) && hi::pad_held(idle, a) && hi::pad_held(idle, c));
    hi::merge_pad(s, idle, none);
    CHECK(s.pad_present && !hi::any_held(s));
    hi::merge_pad(s, idle, a), hi::merge_pad(s, held, c);
    CHECK(s.pad_axes == (std::array<float, 6>{0.1f, -0.9f, 0, 0.1f, -0.5f, 0}) && s.pad_buttons[3]);
    CHECK(hi::held_on(s, Device::kPad) && !hi::held_on(s, Device::kKeyboardMouse));
}

int row_named(const char* n) {
    for (int i = 0; i <= hi::kChatRow; ++i)
        if (std::strcmp(hi::remap_row(i).name, n) == 0) return i;
    return -1;
}

// the Controls page: whole groups, swaps, the names shown
void the_page() {
    const hi::HostState idle = with_pad();
    const int dpad = row_named("D-pad"), left = row_named("Left Stick"), right = row_named("Right Stick"), cross = row_named("Cross");
    hi::Bindings b = hi::default_bindings();
    CHECK(hi::row_label(b, left, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "WASD" && hi::row_label(b, dpad, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "Arrow Keys");
    CHECK(hi::row_label(b, right, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "Mouse, IJKL" && hi::row_label(b, right, Device::kPad, hi::PadStyle::kXbox) == "Right Stick");
    CHECK(hi::row_label(b, cross, Device::kPad, hi::PadStyle::kPlayStation) == "\x10" && hi::row_label(b, cross, Device::kPad, hi::PadStyle::kNintendo) == "B");
    CHECK(hi::row_label(b, cross, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "Space" && hi::row_label(b, row_named("Next Weapon"), Device::kPad, hi::PadStyle::kXbox) == "-");
    CHECK(hi::pad_style("PS5 Controller") == hi::PadStyle::kPlayStation && hi::pad_style("Xbox 360 Controller") == hi::PadStyle::kXbox &&
          hi::pad_style("Nintendo Switch Pro Controller") == hi::PadStyle::kNintendo && hi::pad_style("8BitDo") == hi::PadStyle::kGeneric);

    const auto rebinds = [&](int row, Device d, const std::vector<hi::HostState>& presses, std::vector<int>* swapped = nullptr) {
        hi::Remapper r;
        r.begin(row, d);
        for (const hi::HostState& p : presses) {
            for (int i = 0; i < 3; ++i) r.frame(b, idle);
            for (int i = 0; i < 3; ++i) r.frame(b, p);
        }
        return r.take_result(swapped);
    };
    // the D-pad moved to the left stick: the two change places
    hi::HostState push = with_pad();
    push.pad_axes[hi::AXIS_LEFT_Y] = 0.9f;
    std::vector<int> swapped;
    CHECK(rebinds(dpad, Device::kPad, {push}, &swapped) == hi::Remapper::Result::kDone && swapped.size() == 4);
    CHECK(hi::row_label(b, dpad, Device::kPad, hi::PadStyle::kXbox) == "Left Stick" && hi::row_label(b, left, Device::kPad, hi::PadStyle::kXbox) == "D-pad");
    CHECK(hi::row_label(b, dpad, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "Arrow Keys");  // (the other device's kept)
    // four keys in turn
    std::vector<hi::HostState> four;
    for (const int k : {hi::KEY_T, hi::KEY_G, hi::KEY_F, hi::KEY_H}) four.push_back(idle), four.back().keys[static_cast<std::size_t>(k)] = true;
    CHECK(rebinds(left, Device::kKeyboardMouse, four) == hi::Remapper::Result::kDone && hi::row_label(b, left, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "TFGH");
    CHECK(of(b, P::kLeftStickLeft).back() == key(hi::KEY_F) && hi::device_inputs(b, P::kSquare, Device::kKeyboardMouse).size() >= 1);
    // the mouse as a stick, never as the D-pad
    hi::HostState move = idle;
    move.mouse_dx = 30.0f;
    CHECK(rebinds(left, Device::kKeyboardMouse, {move}) == hi::Remapper::Result::kDone && hi::row_label(b, left, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "Mouse");
    CHECK(rebinds(dpad, Device::kKeyboardMouse, {move}) == hi::Remapper::Result::kNone);
    // the PS button is the system's
    hi::HostState guide = with_pad();
    guide.pad_buttons[hi::PAD_GUIDE] = true;
    CHECK(rebinds(cross, Device::kPad, {guide}) == hi::Remapper::Result::kNone);
    // back to the defaults, one device and then the other
    const hi::Bindings def = hi::default_bindings();
    b.mouse_sensitivity = 9.0f;
    hi::reset_device(b, Device::kPad);
    CHECK(hi::row_label(b, dpad, Device::kPad, hi::PadStyle::kXbox) == "D-pad" && hi::row_label(b, left, Device::kKeyboardMouse, hi::PadStyle::kXbox) == "Mouse" && b.mouse_sensitivity == 9.0f);
    hi::reset_device(b, Device::kKeyboardMouse);
    CHECK(b.map == def.map && b.mouse_sensitivity == def.mouse_sensitivity);
}

// any rebinding at all leaves each input on one control of its device, and every other device's as it was
void no_input_twice() {
    std::mt19937 rng(11);
    const std::vector<hi::HostInput> all = every_input();
    hi::Bindings b = hi::default_bindings();
    for (int i = 0; i < 3000 && g_failed == 0; ++i) {
        const hi::HostInput in = all[rng() % all.size()];
        const Device d = hi::on_device(in, Device::kPad) ? Device::kPad : Device::kKeyboardMouse, other = d == Device::kPad ? Device::kKeyboardMouse : Device::kPad;
        const P c = static_cast<P>(rng() % static_cast<unsigned>(P::kChat));
        const hi::Bindings before = b;
        hi::rebind(b, c, d, in);
        CHECK(hi::device_inputs(b, c, d) == std::vector{in});
        int times = 0;
        for (int k = 0; k < hi::kControlCount; ++k) {
            const auto& v = b.map[static_cast<std::size_t>(k)];
            times += static_cast<int>(std::count(v.begin(), v.end(), in));
            CHECK(hi::device_inputs(b, static_cast<P>(k), other) == hi::device_inputs(before, static_cast<P>(k), other));
        }
        CHECK(times == 1);
    }
}

// the settings' folder: found, made, and the other players' files beside player 1's
void files(const fs::path& dir) {
    fs::remove_all(dir);
    rac::platform::set_environment("RAC9_CONTROLS_FILE", (dir / "set" / "controls.txt").string());
    const std::string path = hi::controls_path();
    CHECK(path == (dir / "set" / "controls.txt").string());
    const hi::Bindings one = hi::load_or_create(path);
    CHECK(fs::exists(path) && one.map == hi::default_bindings().map);
    hi::player_bindings_start(&one, true);
    CHECK(&hi::player_bindings(1) == &one && &hi::player_bindings(2) == &one && &hi::player_bindings(9) == &one);
    hi::rebind(hi::player_bindings_own(2), P::kCross, Device::kKeyboardMouse, key(hi::KEY_P));
    hi::player_bindings_save(2);
    CHECK(hi::device_inputs(hi::player_bindings(2), P::kCross, Device::kKeyboardMouse) == std::vector{key(hi::KEY_P)} && &hi::player_bindings(3) == &one);
    CHECK(hi::load_or_create((dir / "set" / "controls_player2.txt").string()).map == hi::player_bindings(2).map && !fs::exists(dir / "set" / "controls_player3.txt"));
    CHECK(hi::device_inputs(one, P::kCross, Device::kKeyboardMouse) == std::vector{key(hi::KEY_SPACE)});
    rac::platform::unset_environment("RAC9_CONTROLS_FILE");
    rac::platform::set_environment("RAC9_CONTROLS_FILE", "");
    CHECK(fs::path(hi::controls_path()).filename() == "controls.txt");
    fs::remove_all(dir);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::printf("controls_test <scratch dir>\n"), 2;
    names();
    a_players_file();
    the_packet();
    wheel();
    several_pads();
    the_page();
    no_input_twice();
    files(argv[1]);
    std::printf("controls: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
