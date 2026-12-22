#pragma once
// rac/control/lock.h — the Lock-Strafe Mode of R&C 3 and Deadlocked ("Blocco spostamento"), game-neutral, so that the
// games without it (rac1, RAC2) can offer the real one and not an imitation (Daino, 2026-12-16: rac1's "Lock-Strafe" tab
// was our Modern aim without the shoulder view, L2 held).
//
// What the mode is (read from RAC3 0x410b08 / 0x411538 / 0x411918 / 0x50ff18 and Deadlocked 0x5620a0 / 0x562e40 /
// 0x563710 / 0x68de60, level 1 of each; docs/control-styles.md 3.4):
// - with any item but the wrench in hand the hero strafes all the time, his heading the aim's: no button held;
// - the camera is locked behind the aim, 6 back and at a pivot 2.0 over the hero, the right stick turns the aim (squared
//   in RAC3, linear in Deadlocked) with an acceleration and a "turbo" past 0.99;
// - an aim assist slows the stick over a target and keeps the reticle on it while strafing (it does not pull toward it);
// - L2 held standing still looks in first person; the buttons move (RAC3: R1 fires, L1 jumps, R2 crouches);
// - it is suspended (the game's third person) on vehicles, in level camera zones, dead, in some states: the game's call.
//
// Units: radians, game units, one step = one 60 Hz tick. The aim's pitch `p` is minus the elevation: p > 0 looks down.
// As aim.h: no sin / cos and no collision here, those stay the game's (its own results to the bit); the game gives the
// wall test's answer and the assist's measures, and applies the yaw / pitch / distance / height it gets back.

#include <cstdint>

#include "rac/control/style.h"

namespace rac::control {

// The actions a lock-strafe layout gives the buttons (the game maps them onto its own button word: lock_remap).
enum Action : uint32_t {
    kActLook = 0x1,    // first person while held standing still
    kActCrouch = 0x2,
    kActJump = 0x4,
    kActFire = 0x8,
    kActSelect = 0x10,  // the weapon select
    kActWrench = 0x20,
};

// Which physical button does what in the Lock-Strafe Mode (PS2 bits: remap.h ps2::)
struct LockButtons {
    uint32_t look, crouch, jump, fire, select, wrench;
};
// RAC3: look L2, crouch R2, jump Cross or L1, fire Circle or R1, select Triangle, wrench Square (RAC3's remap: R1 -> R2
// bit's fire, L1 -> L2 bit's jump, Cross -> Cross | L1).
LockButtons lock_buttons(LockLayout l);

// The actions held in a lock-strafe layout from the physical word.
uint32_t lock_actions(uint32_t held, LockLayout l);

// The game's own bit for each action (rac1: look L1, crouch R1, jump Cross, fire Circle, select Triangle, wrench Square).
struct ActionBits {
    uint32_t look = 0x4, crouch = 0x8, jump = 0x40, fire = 0x20, select = 0x10, wrench = 0x80;
};
// The word the game reads while the mode is in force: the layout's actions on the game's bits; the start / select /
// d-pad / sticks' buttons (above 0xff) as they were. Outside (`active` false, or another style) the word unchanged.
uint32_t lock_remap(uint32_t held, bool active, const Settings& s, const ActionBits& bits = {});

// A game's numbers for the mode (the two presets: the games' own).
struct LockTuning {
    // the camera
    float back = 6.0f;        // behind the pivot, along the aim
    float pivot = 2.0f;       // over the hero (first person: eye)
    float eye = 1.75f, eye_crouch = 1.0f;
    float height_accel = 0.0044444f, height_max = 0.5333334f;  // the pivot height's spring, per tick
    float jump_follow = 3.0f; // in the air under this height above the ground the pivot stays put (target 2.0 - height)
    float wall_accel = 0.0055556f, wall_max = 0.3333333f;  // the distance's spring out after a wall (in: at once)
    float fp_accel = 0.0444444f, fp_max = 1.3333334f;      // the distance going to 0 for first person
    // the pitch's limits (p > 0 down): lock [-up, down], first person [-fp_limit, fp_limit]; each frame the up limit eases
    // back to `up` by `up_ease`: first person ends at up `up`, down `fp_limit`
    float up = 1.0471976f, down = 1.2217305f, fp_limit = 1.5533431f, up_ease = 0.0349066f;
    // the stick
    bool square = true;          // RAC3 squares the axes (v * |v|), Deadlocked does not
    float yaw_rate = 0.0261799f, yaw_accel = 0.00193926f;
    float turbo_rate = 0.1047198f, turbo_accel = 0.00581776f, turbo_on = 0.99f;
    int turbo_delay = 0, turbo_delay_target = 9;  // ticks past `turbo_on` before the turbo (with a target)
    float target_turbo_accel = 0.333f;            // the turbo's accel with a target, times this
    float pitch_rate = 0.0349066f, pitch_accel = 0.00145444f;
    bool invert_yaw = false, invert_pitch = true;  // the game's own flags for the mode (a set flag negates the axis)
    // the aim assist
    float cone = 0.2617994f, range = 30.0f;  // the cone's half angle at the base field of view; the range (the game's per weapon)
    float slow_yaw = 0.5f, slow_pitch = 0.6f;
    float follow_cap = 0.1333333f, follow_yaw = 0.666f, follow_yaw_max = 0.0261799f, follow_pitch = 0.85f;
    float follow_near = 12.0f, follow_near_from = 4.0f;  // under `follow_near` the pitch's share ramps from 0 at `follow_near_from`
    float base_fov = 1.1100293f;
};
LockTuning lock_tuning(LockLayout l);

// The stick's scale: (fov / base) * lerp(0.25, 1.25, speed / 64); speed 0..64, the games' default 50.
float lock_scale(int speed, float fov, const LockTuning& t);

// The assist's cone half angle at that field of view (cone * fov / base), and a candidate's score in it: c = cos(the angle
// to it), C = cos(the cone), both the game's own cos: 0 outside, 1 dead ahead. The games' choice: a ray along the aim
// first (a hit scores 1), else the best by cost d + d * score with a free line of sight.
float lock_cone(float fov, const LockTuning& t);
float lock_score(float c, float C);

struct LockInput {
    bool allowed = false;    // the game lets the mode run now (not suspended: no vehicle, camera zone, death, state...)
    bool weapon = false;     // an item that strafes in hand (RAC3: any but the wrench)
    bool look = false;       // kActLook held
    bool can_look = false;   // standing still (RAC3 states 1 / 0x1d): the look goes first person
    bool crouched = false;
    float rx = 0.0f, ry = 0.0f;  // the right stick, -1..1 (+rx right, +ry down as the pad gives them)
    float mouse_yaw = 0.0f, mouse_pitch = 0.0f;  // a direct mouse's angles this tick (+yaw left, +pitch down), added as they are
    float fov = 1.1100293f;
    float camera_yaw = 0.0f, camera_pitch = 0.0f;  // where the camera looks when the mode starts
    // the assist: a target found by the game (ray first, then the cone: lock_score), its score, the distance to it, and
    // this tick's hero movement minus the target's along the aim's left and up axes
    bool target = false;
    float score = 0.0f, distance = 0.0f, rel_left = 0.0f, rel_up = 0.0f;
    // the wall test (the game's: sphere from the hero to the pivot, then the ray along the offset): the distance allowed,
    // < 0 when nothing is in the way
    float wall = -1.0f;
    float above_ground = 0.0f;  // the hero's height over the ground (0 standing)
    bool airborne = false;
};

struct LockFrame {
    bool active = false;        // the mode in force: hold the hero's heading on yaw, strafe, camera from the values below
    bool strafe = false;        // with a weapon (LockInput::weapon): the hero strafes, his heading the aim's
    bool first_person = false;  // the look: the view at the eye, the hero hidden
    bool started = false, ended = false;
    float yaw = 0.0f, pitch = 0.0f;  // the aim (p > 0 down); forward = (yaw, -pitch)
    float distance = 0.0f;           // the camera behind the pivot along the aim
    float height = 0.0f;             // the pivot over the hero
};

class Lock {
public:
    LockFrame step(const Settings& s, const LockInput& in, const LockTuning& t);
    void reset() { *this = Lock{}; }
    bool active() const { return was_; }

    // Visit a copy for writing, or a temporary Lock for reading. The camera frame alone
    // cannot resume an active lock. Its springs and turbo delay affect the next tick.
    template <class Visitor>
    void visit_state(Visitor& v) {
        v(was_);
        v(fp_);
        v(yaw_);
        v(pitch_);
        v(up_);
        v(yaw_speed_);
        v(pitch_speed_);
        v(distance_);
        v(dist_speed_);
        v(height_);
        v(height_speed_);
        v(turbo_);
    }

private:
    bool was_ = false, fp_ = false;
    float yaw_ = 0.0f, pitch_ = 0.0f, up_ = 0.0f;
    float yaw_speed_ = 0.0f, pitch_speed_ = 0.0f;
    float distance_ = 0.0f, dist_speed_ = 0.0f;
    float height_ = 0.0f, height_speed_ = 0.0f;
    int turbo_ = 0;
};

}  // namespace rac::control
