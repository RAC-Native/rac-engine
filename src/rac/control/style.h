#pragma once
// rac/control/style.h — the movement and aiming style a player picks, and where it is kept (docs/control-styles.md 4.1, 6).
//
// Daino (2026-12-15): rac1's modern controls (L2 aims, R2 fires, the view over the shoulder or centred, the rotation
// speeds, vibration, adaptive triggers) offered in every game, as tabs Modern / Third Person / Lock-Strafe / First Person.
// The style belongs to the player's profile, and is also written in a save for each profile that played it: loading a
// co-op save gives each profile present its own settings back, a profile not there this time is skipped.
//
// Value 0 of every enum is the original game's behaviour: a Settings{} changes nothing.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac::control {

constexpr int kMaxPlayers = 4;

// The style tabs. Third Person is the original game's own scheme (rac1's Aiming Original); a game offers only the
// ones it has (menu.h shown()).
enum class Style : uint8_t { kThirdPerson = 0, kModern = 1, kLockStrafe = 2, kFirstPerson = 3 };
enum class AimView : uint8_t { kShoulder = 0, kCentred = 1 };
// rac1's Movement row: Original, Strafing (L2 / R2 strafes, rac1's own numbers), Responsive (UYA's on-foot rules,
// rac1's "RAC 3"). Only rac1 offers it: the later games already move that way.
enum class Movement : uint8_t { kOriginal = 0, kStrafing = 1, kResponsive = 2 };
enum class Vibration : uint8_t { kOff = 0, kLow = 1, kHigh = 2 };
// The Lock-Strafe tab's buttons (lock.h lock_buttons): R&C 3's (R1 fires, L1 jumps, R2 crouches) or Deadlocked's (R2 the
// weapon select, L2 looks and crouches).
enum class LockLayout : uint8_t { kRac3 = 0, kDeadlocked = 1 };

struct Settings {
    Style style = Style::kThirdPerson;
    AimView view = AimView::kShoulder;
    float aim_distance = 3.0f;  // Modern, Shoulder: the view this far behind the pivot above the hero (units)
    float aim_side = 0.75f;     // and this far to the right (Centred: 0)
    // the view's height while aiming, added to the game's own (rac1 shoulder 1.3 over the feet with its pivot, RAC3
    // shoulder 1.3 / centred 1.6): -0.5 .. 1.5, 0 = the game's (Anya's ask on rac3 PR #7, 2026-12-17)
    float aim_height = 0.0f;
    int speed_h = 100;          // the aim's turn speed, % of the base rate (aim.h AimTuning), 25..200
    int speed_v = 100;          // its pitch speed
    bool trigger_fire = true;   // Modern: R2 fires (the game's own fire button still does)
    bool fixed_camera_aim = false;  // aim where the level fixes the camera (the originals refuse it there)
    Movement movement = Movement::kOriginal;
    Vibration vibration = Vibration::kOff;
    bool adaptive_triggers = false;  // a DualSense's triggers (feel.h)
    // Lock-Strafe (lock.h): the layout, the stick's speed as the games' Camera Rotation Speed row (0..64, their default
    // 50), Inverted for each axis (on top of the game's own flags for the mode: lock.h LockTuning), the aim assist
    LockLayout lock_layout = LockLayout::kRac3;
    int lock_speed = 50;
    bool lock_invert_yaw = false, lock_invert_pitch = false;
    bool aim_assist = true;
    // Modern: the gadgets aimed with the Modern aim, a game's own (RAC2's Tractor Beam: the view level, the right stick up / down
    // pushes and pulls what it holds; Anya's rac2 #45). Off: the original's. A game without such gadgets ignores it.
    bool gadget_modern = false;
    bool operator==(const Settings&) const = default;
};

enum class Preset : uint8_t { kOriginal, kModern };
// The two presets (rac1's New Game choice). Modern: the Modern tab, the shoulder, the triggers, vibration High,
// Responsive movement (the games that do not offer it ignore it) and the adaptive triggers on a DualSense.
Settings preset(Preset p, bool dualsense);

// The values clamped to their ranges (a hand-edited file, an older build's).
Settings clamped(Settings s);

// The rows of rac1's save<N>.pc and advanced_options.txt, both ways (old saves load): Aiming 0 Original, 1 Modern,
// 2 Modern No Zoom; Movement 0 / 1 / 2; Vibration 0 / 1 / 2; Adaptive Triggers 0 / 1.
struct Rac1Bytes {
    uint8_t aiming = 0, movement = 0, vibration = 0, triggers = 0;
};
Settings from_rac1(const Rac1Bytes& b, Settings base = {});
Rac1Bytes to_rac1(const Settings& s);

// A number with that many decimals, rounded to the nearest whatever the thread rounds to (printf follows the thread, and a game's
// own thread may round toward zero, as the PS2 does: 0.9 was shown as 0.89).
std::string fixed_text(float v, int decimals);

// One line of text per setting set, "key value" pairs: "style modern view shoulder distance 3 side 0.75 ...". Unknown
// keys are ignored (a newer build's), missing ones keep `base`'s.
std::string to_text(const Settings& s);
Settings from_text(const std::string& line, Settings base = {});

// Every local player's settings and profile name (the machine's preferences file holds them all; a save holds the
// profiles that played it). One thread.
class Profiles {
public:
    const Settings& get(int player) const { return players_[index(player)].settings; }
    void set(int player, const Settings& s);
    const std::string& name(int player) const { return players_[index(player)].name; }
    void set_name(int player, const std::string& name);
    // moves on each change: write the preferences when it moved
    uint64_t revision() const { return revision_; }

    // The preferences: "player <n> profile <name>" and "player <n> <to_text>" lines, for every player
    std::string save() const;
    void load(const std::string& text);

    // A save's block: "profile <name> <to_text>" for each of `players` (the ones in the game being saved)
    std::string save_block(const std::vector<int>& players) const;
    // Loading a save: each line's profile given to the local player who has that profile name; a profile nobody here
    // has is skipped. Returns the players whose settings came from the block.
    std::vector<int> load_block(const std::string& text);

private:
    struct Player {
        std::string name;
        Settings settings;
    };
    static int index(int player) { return player < 1 ? 0 : player > kMaxPlayers ? kMaxPlayers - 1 : player - 1; }
    std::array<Player, kMaxPlayers> players_{};
    uint64_t revision_ = 0;
};

const char* name(Style s);
const char* name(AimView v);
const char* name(Movement m);
const char* name(Vibration v);
const char* name(LockLayout l);

}  // namespace rac::control
