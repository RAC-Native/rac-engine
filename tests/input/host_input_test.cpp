// tests/input: rac::host_input (rac1-native-game's tests/host/remapper_test.cpp, and the controls file with a game's own words):
//   host_input_test <scratch dir>
// An input that is never let go does not hold the remapping page for ever; Mouse 4 / 5 are bound as any other input.
#include <rac/input/host_input.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace hi = rac::host_input;

namespace {
int g_failed = 0;

// one check
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

// frames of `s` until the game has its pad back (at most 2000)
int frames_until_back(hi::Remapper& r, hi::Bindings& b, const hi::HostState& s) {
    for (int i = 0; i < 2000; ++i)
        if (!r.frame(b, s)) return i;
    return -1;
}

// the Controls page's row of a button
int row_of(hi::PadControl c) {
    for (int i = 0; i < hi::kRemapRowCount; ++i)
        if (hi::remap_row(i).count == 1 && hi::remap_row(i).controls[0] == c) return i;
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::printf("host_input_test <scratch dir>\n"), 2;
    const int square = row_of(hi::PadControl::kSquare), triangle = row_of(hi::PadControl::kTriangle);
    const hi::Device kbm = hi::Device::kKeyboardMouse;
    hi::HostState idle, stuck_pad, stuck_mouse;
    stuck_pad.pad_present = true;
    stuck_pad.pad_buttons[hi::PAD_A] = true;  // (a pad gone silent while Cross was held)
    stuck_mouse.mouse_buttons[hi::MOUSE_5] = true;

    {  // a controls file that is there but cannot be read is not written over; one that is not there is made
        const std::filesystem::path dir = std::filesystem::path(argv[1]) / "files";
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        const std::string made = (dir / "made.txt").string(), held = (dir / "held.txt").string();
        hi::load_or_create(made);
        std::ofstream(held) << "# mine\n";
        std::filesystem::permissions(held, std::filesystem::perms::none);
        if (!std::ifstream(held)) hi::load_or_create(held);  // (root reads it all the same)
        std::filesystem::permissions(held, std::filesystem::perms::owner_all);
        std::string line;
        std::getline(std::ifstream(held) >> std::ws, line);
        check(std::filesystem::file_size(made) > 100, "no controls file: the defaults written");
        check(line == "# mine", "a controls file that cannot be read: left as it is");
    }

    for (const int m : {hi::MOUSE_4, hi::MOUSE_5}) {  // pressed and let go, as anyone does
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(m == hi::MOUSE_4 ? square : triangle, kbm);
        hi::HostState press;
        press.mouse_buttons[m] = true;
        for (int i = 0; i < 5; ++i) r.frame(b, idle);
        for (int i = 0; i < 5; ++i) r.frame(b, press);
        const hi::PadControl c = m == hi::MOUSE_4 ? hi::PadControl::kSquare : hi::PadControl::kTriangle;
        const auto v = hi::device_inputs(b, c, kbm);
        check(r.take_result(nullptr) == hi::Remapper::Result::kDone && v.size() == 1 && v[0].kind == hi::InputKind::kMouseButton && v[0].code == m &&
                  frames_until_back(r, b, idle) == 1,
              m == hi::MOUSE_4 ? "Mouse 4 bound, the pad back at once" : "Mouse 5 bound, the pad back at once");
    }
    {
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, kbm);
        check(frames_until_back(r, b, stuck_mouse) >= 0 && r.take_result(nullptr) == hi::Remapper::Result::kCancelled,
              "a mouse button never let go: the rebinding is cancelled and the game gets its pad back");
    }
    {
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, hi::Device::kPad);
        check(frames_until_back(r, b, stuck_pad) >= 0 && r.take_result(nullptr) == hi::Remapper::Result::kCancelled,
              "a pad button never let go, rebinding the pad: cancelled, the pad back");
    }
    {  // a stuck pad, and the mouse rebound
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(triangle, kbm);
        for (int i = 0; i < 200; ++i) r.frame(b, stuck_pad);
        hi::HostState both = stuck_pad;
        both.mouse_buttons[hi::MOUSE_5] = true;
        r.frame(b, both);
        check(r.take_result(nullptr) == hi::Remapper::Result::kDone, "a pad button never let go: Mouse 5 can still be bound");
        check(frames_until_back(r, b, stuck_pad) >= 0, "... and the game gets its pad back");
    }
    {  // the release after the end: the new input held long
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, kbm);
        r.frame(b, idle);
        r.frame(b, stuck_mouse);
        check(r.take_result(nullptr) == hi::Remapper::Result::kDone && frames_until_back(r, b, stuck_mouse) >= 60,
              "the new input held on: the pad idle a while, then back");
    }
    {  // nothing pressed
        hi::Bindings b = hi::default_bindings();
        hi::Remapper r;
        r.begin(square, kbm);
        const int n = frames_until_back(r, b, idle);
        check(n >= hi::Remapper::kTimeoutFrames && n < hi::Remapper::kTimeoutFrames + 10, "nothing pressed: cancelled after kTimeoutFrames");
    }
    {  // the pad's packet: Cross on the keyboard, the left stick pushed half by the pad
        hi::HostState st = idle;
        st.keys[hi::KEY_SPACE] = true;
        st.pad_present = true;
        st.pad_axes[hi::AXIS_LEFT_X] = 0.5f;
        std::uint8_t p[6];
        hi::to_packet(hi::compute(hi::default_bindings(), st), p);
        const std::uint8_t want[6] = {0xff, 0xbf, 0x7f, 0x7f, 0xbf, 0x7f};
        check(std::memcmp(p, want, 6) == 0, "the packet");
    }
    {  // a stick on the keyboard: its four directions bound together, or none of them when it is cancelled part way
        int stick = 0;
        while (hi::remap_row(stick).count != 4) ++stick;
        const int keys[] = {hi::KEY_Z, hi::KEY_Z, hi::KEY_SPACE, hi::KEY_Z - 1};  // (the same key twice: it changes place)
        for (const int pressed : {0, 1, 3, 4}) {
            const hi::Bindings before = hi::default_bindings();
            hi::Bindings b = before, want = before;
            for (int k = 0; k < 4 && pressed == 4; ++k) hi::rebind(want, hi::remap_row(stick).controls[k], kbm, {hi::InputKind::kKey, keys[k], 1}, nullptr);
            hi::Remapper r;
            r.begin(stick, kbm);
            r.frame(b, idle);
            for (int k = 0; k < pressed; ++k) {
                hi::HostState s;
                s.keys[static_cast<std::size_t>(keys[k])] = true;
                r.frame(b, s);
                r.frame(b, idle);
            }
            if (pressed < 4) r.cancel();
            check(r.take_result(nullptr) == (pressed < 4 ? hi::Remapper::Result::kCancelled : hi::Remapper::Result::kDone) && hi::bindings_to_text(b) == hi::bindings_to_text(want),
                  pressed < 4 ? "a stick cancelled part way: its keys as they were" : "a stick's four keys bound");
        }
    }
    {  // a game's own defaults and words, through the file
        const std::string file = (std::filesystem::path(argv[1]) / "controls" / "controls.txt").string();
        std::error_code ec;
        std::filesystem::remove_all(argv[1], ec);
        check(hi::bindings_to_text(hi::default_bindings()).find("vibration_strength") == std::string::npos, "no vibration line unless the game has it");
        hi::Game g;
        g.actions[static_cast<std::size_t>(hi::PadControl::kCross)] = "Jump";
        g.vibration = true;
        g.defaults = [](hi::Bindings& b) {
            b.map[static_cast<std::size_t>(hi::PadControl::kL2)] = {{hi::InputKind::kKey, hi::KEY_Z, 1}};
            b.mouse_mode = hi::MouseMode::kStick;
        };
        hi::set_game(g);
        hi::Bindings b = hi::load_or_create(file);  // (written: the defaults)
        check(std::filesystem::exists(file) && b.mouse_mode == hi::MouseMode::kStick && std::strcmp(hi::control_info(hi::PadControl::kCross).action, "Jump") == 0,
              "the game's defaults written");
        b.vibration = 0.25f;
        hi::rebind(b, hi::PadControl::kL2, kbm, {hi::InputKind::kKey, hi::KEY_SPACE, 1});
        check(hi::save(b, file), "saved");
        const hi::Bindings back = hi::load_or_create(file);
        check(back.vibration == 0.25f && back.map == b.map, "read back as it was saved");
        check(hi::device_inputs(back, hi::PadControl::kCross, kbm).front().code == hi::KEY_Z, "the key taken from Cross: Cross gets L2's");
        std::filesystem::remove_all(argv[1], ec);
    }
    {  // Mouse in Menus: a file from before it On, its line kept, back On with the keyboard and mouse's defaults
        check(hi::bindings_from_text("mouse_look = 1\n").menu_mouse, "menu_mouse: On unless the file says");
        hi::Bindings b = hi::bindings_from_text("menu_mouse = 0\n");
        check(!b.menu_mouse && !hi::bindings_from_text(hi::bindings_to_text(b)).menu_mouse, "menu_mouse 0 read and written");
        hi::reset_device(b, hi::Device::kPad);
        check(!b.menu_mouse, "the gamepad's defaults leave it");
        hi::reset_device(b, hi::Device::kKeyboardMouse);
        check(b.menu_mouse, "the mouse's put it back");
    }
    {  // the chat's key: only where a game has a chat, T, changed as the others, and not taken from a control that has T already
        const auto key = [](int code) { return hi::HostInput{hi::InputKind::kKey, code, 1}; };
        const auto chat = [](const hi::Bindings& b) { return b.map[static_cast<std::size_t>(hi::PadControl::kChat)]; };
        hi::set_game({});
        check(chat(hi::default_bindings()).empty() && hi::bindings_to_text(hi::default_bindings()).find("chat") == std::string::npos,
              "no chat's key unless the game has a chat");
        hi::Game g;
        g.chat = true;
        hi::set_game(g);
        hi::Bindings b = hi::default_bindings();
        hi::HostState s;
        s.keys[hi::KEY_T] = true;
        check(hi::control_held(b, hi::PadControl::kChat, s) && hi::compute(b, s).held == 0, "T is the chat's, nothing of the pad's");
        check(chat(hi::bindings_from_text("cross = key:space\n")) == std::vector{key(hi::KEY_T)}, "a file from before the chat: T");
        check(chat(hi::bindings_from_text("cross = key:t\n")).empty(), "a file from before the chat that uses T: left to its control");
        check(chat(hi::bindings_from_text("chat = key:y\n")) == std::vector{key(hi::KEY_Y)} && chat(hi::bindings_from_text("chat =\n")).empty(),
              "the file's key, or none");
        hi::Remapper r;
        r.begin(hi::kChatRow, kbm);
        hi::HostState press;
        press.keys[hi::KEY_Y] = true;
        for (int i = 0; i < 5; ++i) r.frame(b, idle);
        for (int i = 0; i < 5; ++i) r.frame(b, press);
        check(chat(b) == std::vector{key(hi::KEY_Y)}, "the Controls page changes it");
    }
    std::printf("%s\n", g_failed == 0 ? "all passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
