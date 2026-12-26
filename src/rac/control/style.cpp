// rac/control/style.cpp — style.h
#include "rac/control/style.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

#if defined(__ANDROID__)
#include "rac/control/android_touch.h"
#include <atomic>

namespace {
std::atomic_bool touch_cross{false};
}

extern "C" __attribute__((visibility("default"))) void rac_android_set_touch_dpad(int held) {
    touch_cross.store(held != 0, std::memory_order_relaxed);
}

bool rac::control::android_touch_dpad(std::uint16_t buttons) {
    return (buttons & 0xf000u) && touch_cross.load(std::memory_order_relaxed);
}
#endif

namespace rac::control {

namespace {
constexpr const char* kStyle[] = {"third_person", "modern", "lock_strafe", "first_person"};
constexpr const char* kView[] = {"shoulder", "centred"};
constexpr const char* kMovement[] = {"original", "strafing", "responsive"};
constexpr const char* kVibration[] = {"off", "low", "high"};
constexpr const char* kLayout[] = {"rac3", "deadlocked"};

template <size_t N>
int find(const char* const (&names)[N], const std::string& v, int fallback) {
    for (size_t i = 0; i < N; ++i)
        if (v == names[i]) return static_cast<int>(i);
    return fallback;
}
std::string num(float f) {
    std::string t = fixed_text(f, 3);
    while (t.back() == '0') t.pop_back();
    if (t.back() == '.') t.pop_back();
    return t;
}
}  // namespace

std::string fixed_text(float v, int decimals) {
    long unit = 1;
    for (int i = 0; i < decimals; ++i) unit *= 10;
    const long n = std::lround(v * static_cast<float>(unit)), a = std::labs(n);
    std::string t = std::to_string(a / unit);
    if (decimals > 0) {
        const std::string d = std::to_string(a % unit);
        t += "." + std::string(static_cast<size_t>(decimals) - d.size(), '0') + d;
    }
    return n < 0 ? "-" + t : t;
}

const char* name(Style s) { return kStyle[static_cast<int>(s) & 3]; }
const char* name(AimView v) { return kView[static_cast<int>(v) & 1]; }
const char* name(Movement m) { return kMovement[std::min(static_cast<int>(m), 2)]; }
const char* name(Vibration v) { return kVibration[std::min(static_cast<int>(v), 2)]; }
const char* name(LockLayout l) { return kLayout[std::min(static_cast<int>(l), 1)]; }

Settings preset(Preset p, bool dualsense) {
    Settings s;
    if (p == Preset::kModern) {
        s.style = Style::kModern;
        s.movement = Movement::kResponsive;
        s.vibration = Vibration::kHigh;
        s.adaptive_triggers = dualsense;
    }
    return s;
}

Settings clamped(Settings s) {
    if (static_cast<int>(s.style) > 3) s.style = Style::kThirdPerson;
    if (static_cast<int>(s.view) > 1) s.view = AimView::kShoulder;
    if (static_cast<int>(s.movement) > 2) s.movement = Movement::kOriginal;
    if (static_cast<int>(s.vibration) > 2) s.vibration = Vibration::kOff;
    s.aim_distance = std::clamp(s.aim_distance, 1.5f, 8.0f);
    s.aim_side = std::clamp(s.aim_side, 0.0f, 1.5f);
    s.aim_height = std::clamp(s.aim_height, -0.5f, 1.5f);
    s.speed_h = std::clamp(s.speed_h, 25, 200);
    s.speed_v = std::clamp(s.speed_v, 25, 200);
    if (static_cast<int>(s.lock_layout) > 1) s.lock_layout = LockLayout::kRac3;
    s.lock_speed = std::clamp(s.lock_speed, 0, 64);
    return s;
}

Settings from_rac1(const Rac1Bytes& b, Settings base) {
    Settings s = base;
    s.style = b.aiming == 0 ? Style::kThirdPerson : Style::kModern;
    s.view = b.aiming == 2 ? AimView::kCentred : AimView::kShoulder;
    s.movement = static_cast<Movement>(std::min<int>(b.movement, 2));
    s.vibration = static_cast<Vibration>(std::min<int>(b.vibration, 2));
    s.adaptive_triggers = b.triggers != 0;
    return s;
}

Rac1Bytes to_rac1(const Settings& s) {
    Rac1Bytes b;
    b.aiming = s.style == Style::kModern ? (s.view == AimView::kCentred ? 2 : 1) : 0;
    b.movement = static_cast<uint8_t>(s.movement);
    // rac1's Modern aim is built on its strafe: Modern with Original movement is Strafing there (advanced_setting_changed)
    if (b.aiming != 0 && b.movement == 0) b.movement = 1;
    b.vibration = static_cast<uint8_t>(s.vibration);
    b.triggers = s.adaptive_triggers ? 1 : 0;
    return b;
}

std::string to_text(const Settings& s) {
    std::ostringstream o;
    o << "style " << name(s.style) << " view " << name(s.view) << " distance " << num(s.aim_distance) << " side "
      << num(s.aim_side) << " height " << num(s.aim_height) << " speed_h " << s.speed_h << " speed_v " << s.speed_v << " trigger_fire " << (s.trigger_fire ? 1 : 0)
      << " fixed_camera_aim " << (s.fixed_camera_aim ? 1 : 0) << " movement " << name(s.movement) << " vibration "
      << name(s.vibration) << " adaptive_triggers " << (s.adaptive_triggers ? 1 : 0) << " lock_layout " << name(s.lock_layout)
      << " lock_speed " << s.lock_speed << " lock_invert_yaw " << (s.lock_invert_yaw ? 1 : 0) << " lock_invert_pitch "
      << (s.lock_invert_pitch ? 1 : 0) << " aim_assist " << (s.aim_assist ? 1 : 0)
      << " gadget_modern " << (s.gadget_modern ? 1 : 0);
    return o.str();
}

Settings from_text(const std::string& line, Settings base) {
    Settings s = base;
    std::istringstream in(line);
    std::string k, v;
    while (in >> k >> v) {
        if (k == "style") s.style = static_cast<Style>(find(kStyle, v, static_cast<int>(s.style)));
        else if (k == "view") s.view = static_cast<AimView>(find(kView, v, static_cast<int>(s.view)));
        else if (k == "distance") s.aim_distance = std::strtof(v.c_str(), nullptr);
        else if (k == "side") s.aim_side = std::strtof(v.c_str(), nullptr);
        else if (k == "height") s.aim_height = std::strtof(v.c_str(), nullptr);
        else if (k == "speed_h") s.speed_h = std::atoi(v.c_str());
        else if (k == "speed_v") s.speed_v = std::atoi(v.c_str());
        else if (k == "trigger_fire") s.trigger_fire = v != "0";
        else if (k == "fixed_camera_aim") s.fixed_camera_aim = v != "0";
        else if (k == "movement") s.movement = static_cast<Movement>(find(kMovement, v, static_cast<int>(s.movement)));
        else if (k == "vibration") s.vibration = static_cast<Vibration>(find(kVibration, v, static_cast<int>(s.vibration)));
        else if (k == "adaptive_triggers") s.adaptive_triggers = v != "0";
        else if (k == "lock_layout") s.lock_layout = static_cast<LockLayout>(find(kLayout, v, static_cast<int>(s.lock_layout)));
        else if (k == "lock_speed") s.lock_speed = std::atoi(v.c_str());
        else if (k == "lock_invert_yaw") s.lock_invert_yaw = v != "0";
        else if (k == "lock_invert_pitch") s.lock_invert_pitch = v != "0";
        else if (k == "aim_assist") s.aim_assist = v != "0";
        else if (k == "gadget_modern") s.gadget_modern = v != "0";
    }
    return clamped(s);
}

void Profiles::set(int player, const Settings& s) {
    Player& p = players_[index(player)];
    const Settings c = clamped(s);
    if (p.settings == c) return;
    p.settings = c;
    ++revision_;
}

void Profiles::set_name(int player, const std::string& n) {
    std::string clean;
    for (const char ch : n) clean += (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') ? '_' : ch;
    Player& p = players_[index(player)];
    if (p.name == clean) return;
    p.name = clean;
    ++revision_;
}

std::string Profiles::save() const {
    std::ostringstream o;
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (!players_[i].name.empty()) o << "player " << i + 1 << " profile " << players_[i].name << "\n";
        o << "player " << i + 1 << " " << to_text(players_[i].settings) << "\n";
    }
    return o.str();
}

void Profiles::load(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        std::string word;
        int n = 0;
        if (!(l >> word >> n) || word != "player" || n < 1 || n > kMaxPlayers) continue;
        std::string rest;
        std::getline(l, rest);
        std::istringstream r(rest);
        std::string k, v;
        if (r >> k >> v && k == "profile") {
            players_[n - 1].name = v;
            continue;
        }
        players_[n - 1].settings = from_text(rest, players_[n - 1].settings);
    }
    ++revision_;
}

std::string Profiles::save_block(const std::vector<int>& players) const {
    std::ostringstream o;
    for (const int p : players) {
        const Player& pl = players_[index(p)];
        o << "profile " << (pl.name.empty() ? std::string("player") + std::to_string(index(p) + 1) : pl.name) << " "
          << to_text(pl.settings) << "\n";
    }
    return o.str();
}

std::vector<int> Profiles::load_block(const std::string& text) {
    std::vector<int> got;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        std::string word, prof;
        if (!(l >> word >> prof) || word != "profile") continue;
        std::string rest;
        std::getline(l, rest);
        for (int i = 0; i < kMaxPlayers; ++i) {
            const std::string own = players_[i].name.empty() ? "player" + std::to_string(i + 1) : players_[i].name;
            if (own != prof || std::find(got.begin(), got.end(), i + 1) != got.end()) continue;
            set(i + 1, from_text(rest, players_[i].settings));
            got.push_back(i + 1);
            break;
        }
    }
    return got;
}

}  // namespace rac::control
