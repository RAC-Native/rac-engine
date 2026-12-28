// tests/control/control_test.cpp: rac::control (docs/control-styles.md).
#include <cfenv>
#include <cmath>
#include <vector>

#include "check.h"
#include "rac/control/aim.h"
#include "rac/control/feel.h"
#include "rac/control/lock.h"
#include "rac/control/menu.h"
#include "rac/control/quick_tap.h"
#include "rac/control/remap.h"
#include "rac/control/shot.h"
#include "rac/control/style.h"

using namespace rac::control;

namespace {
bool near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) < e; }
}

int main() {
    {  // the defaults are the original's; the presets
        const Settings s;
        CHECK(s.style == Style::kThirdPerson && s.movement == Movement::kOriginal && s.vibration == Vibration::kOff);
        CHECK(preset(Preset::kOriginal, true) == Settings{});
        const Settings m = preset(Preset::kModern, true);
        CHECK(m.style == Style::kModern && m.movement == Movement::kResponsive && m.vibration == Vibration::kHigh && m.adaptive_triggers);
        CHECK(!preset(Preset::kModern, false).adaptive_triggers);
    }
    {  // text both ways; unknown keys ignored; clamps
        Settings s = preset(Preset::kModern, true);
        s.view = AimView::kCentred;
        s.aim_distance = 4.5f;
        s.speed_h = 150;
        s.fixed_camera_aim = true;
        CHECK(from_text(to_text(s)) == s);
        const Settings t = from_text("style modern future_key 7 distance 99 speed_v 3");
        CHECK(t.style == Style::kModern && t.aim_distance == 8.0f && t.speed_v == 25);
    }
    {  // rac1's bytes: old saves load, and Modern needs a strafe there
        const Settings s = from_rac1({2, 2, 1, 1});
        CHECK(s.style == Style::kModern && s.view == AimView::kCentred && s.movement == Movement::kResponsive);
        CHECK(s.vibration == Vibration::kLow && s.adaptive_triggers);
        const Rac1Bytes b = to_rac1(s);
        CHECK(b.aiming == 2 && b.movement == 2 && b.vibration == 1 && b.triggers == 1);
        Settings m;
        m.style = Style::kModern;
        CHECK(to_rac1(m).movement == 1);
        CHECK(to_rac1(Settings{}).aiming == 0);
    }
    {  // profiles: the preferences, and a co-op save giving back the profiles present (Daino and Pippo)
        Profiles p;
        p.set_name(1, "Daino");
        p.set_name(2, "Pippo");
        Settings d = preset(Preset::kModern, true), q;
        q.style = Style::kModern;
        q.view = AimView::kCentred;
        p.set(1, d);
        p.set(2, q);
        const uint64_t r = p.revision();
        p.set(2, q);
        CHECK(p.revision() == r);  // no change, no write
        Profiles back;
        back.load(p.save());
        CHECK(back.name(1) == "Daino" && back.get(1) == d && back.get(2) == q);

        const std::string block = p.save_block({1, 2});
        Profiles tomorrow;  // Daino alone the next day, with other settings now
        tomorrow.set_name(1, "Daino");
        const std::vector<int> got = tomorrow.load_block(block);
        CHECK(got.size() == 1 && got[0] == 1 && tomorrow.get(1) == d);
        CHECK(tomorrow.get(2) == Settings{});  // Pippo is not here: skipped
        Profiles both;
        both.set_name(1, "Pippo");
        both.set_name(2, "Daino");  // seated the other way round
        CHECK(both.load_block(block).size() == 2 && both.get(1) == q && both.get(2) == d);
    }
    {  // the aim: off unless Modern; heading and pitch from the stick at the speeds; clamps; easing; release
        Aim a;
        Settings orig;
        AimInput in;
        in.button = in.allowed = true;
        CHECK(!a.step(orig, in).aiming);
        Settings s = preset(Preset::kModern, false);
        in.camera_yaw = 1.0f;
        in.camera_pitch = 0.1f;
        in.rx = 1.0f;
        AimFrame f = a.step(s, in);
        CHECK(f.started && f.aiming && near(f.yaw, 1.045f) && near(f.pitch, 0.1f));
        CHECK(near(f.shoulder, smoothstep01(1.0f / 8.0f)) && f.right == s.aim_side && f.back == s.aim_distance);
        s.speed_h = 200;
        f = a.step(s, in);
        CHECK(near(f.yaw, 1.135f));
        in.rx = 0.0f;
        in.ry = 1.0f;  // down
        for (int i = 0; i < 100; ++i) f = a.step(s, in);
        CHECK(near(f.pitch, -0.75f) && near(f.shoulder, 1.0f));
        in.ry = 0.0f;
        in.allowed = false;  // the game refuses it now (a fixed camera, a vehicle)
        f = a.step(s, in);
        CHECK(f.ended && !f.aiming && f.yaw_release > 0.99f && f.pitch_release > 0.99f && f.shoulder < 1.0f);
        for (int i = 0; i < 70; ++i) f = a.step(s, in);
        CHECK(f.yaw_release == 0.0f && f.shoulder == 0.0f);
        Settings c = s;
        c.view = AimView::kCentred;
        in.allowed = true;
        f = a.step(c, in);
        CHECK(f.aiming && f.shoulder == 0.0f && f.right == 0.0f);
        CHECK(near(angle_add(3.1f, 0.1f), 3.2f - 2.0f * 3.14159265f));
    }
    {  // the remap: rac1 (R2 -> Circle) and RAC3 (R2 -> R1), only when active and Modern
        Settings s = preset(Preset::kModern, false);
        const uint32_t held = ps2::kL2 | ps2::kR2 | ps2::kCross;
        Remapped r = remap(held, true, s);
        CHECK(r.aim && r.held == (ps2::kCross | ps2::kCircle));
        r = remap(held, true, s, RemapRule{ps2::kL2, ps2::kR1, ps2::kL2 | ps2::kR2});
        CHECK(r.held == (ps2::kCross | ps2::kR1));
        CHECK(remap(held, false, s).held == held);
        CHECK(remap(held, true, Settings{}).held == held);
        s.trigger_fire = false;
        CHECK(remap(held, true, s).held == ps2::kCross);
    }
    {  // the shot onto the reticle's point
        const Vec3 eye{0, -3, 1.2f}, fwd{0, 1, 0}, hand{0.75f, 0, 1};
        const Vec3 p = aim_point(eye, fwd, 80.0f, nullptr);
        CHECK(near(p.y, 77.0f));
        const Vec3 hit{0, 5, 1.2f};
        CHECK(near(aim_point(eye, fwd, 80.0f, &hit).y, 5.0f));
        const Vec3 close{0, -2, 1.2f};
        CHECK(near(aim_point(eye, fwd, 80.0f, &close).y, 77.0f));  // right at the camera: ignored
        const Vec3 d = shot_toward(hand, hit, 2.0f, fwd);
        CHECK(near(length(d), 2.0f) && d.x < 0.0f);  // turned left toward the centre
        Vec3 f, sd, up;
        CHECK(frame_on(d, f, sd, up) && near(up.z, std::sqrt(1.0f - f.z * f.z), 1e-3f));
        CHECK(!frame_on(Vec3{0, 0, 1}, f, sd, up));
    }
    {  // a game's thread may round toward zero (the PS2's floats): the same texts
        Settings s;
        s.aim_side = 0.9f;
        const std::string near = to_text(s);
        std::fesetround(FE_TOWARDZERO);
        const std::string value = row_value(Row::kAimSide, s, Lang::kEn), zero = to_text(s);
        std::fesetround(FE_TONEAREST);
        CHECK(value == "0.90" && zero == near && near.find(" side 0.9 ") != std::string::npos);
        CHECK(fixed_text(-0.05f, 2) == "-0.05" && fixed_text(3.5f, 1) == "3.5" && fixed_text(2.0f, 0) == "2");
    }
    {  // the triggers
        Settings s = preset(Preset::kModern, true);
        CHECK(trigger_feel(s, true, true, WeaponFeel::kSemi).on && trigger_feel(s, true, true, WeaponFeel::kSemi).r2.kind == 2);
        CHECK(trigger_feel(s, true, false, WeaponFeel::kSemi).r2.kind == 0);
        CHECK(!trigger_feel(s, false, true, WeaponFeel::kSemi).on);
        CHECK(!trigger_feel(Settings{}, true, true, WeaponFeel::kSemi).on);
    }
    {  // the rows
        GameRows rac3;
        rac3.styles = 0xf;
        rac3.own_speeds = true;
        Settings s;
        CHECK(shown(Row::kStyle, s, rac3) && !shown(Row::kAimView, s, rac3) && !shown(Row::kMovement, s, rac3));
        s = step(Row::kStyle, s, 1, rac3);
        CHECK(s.style == Style::kModern && shown(Row::kAimDistance, s, rac3) && !shown(Row::kAimSpeedH, s, rac3));
        GameRows rac1;
        rac1.movement = true;
        rac1.styles |= 1u << static_cast<int>(Style::kLockStrafe);
        Settings t;
        t = step(Row::kStyle, t, -1, rac1);
        CHECK(t.style == Style::kLockStrafe);  // First Person skipped: rac1 has none
        CHECK(row_value(Row::kStyle, s, Lang::kIt) == "Moderna" && row_name(Row::kAimView, Lang::kEn) == "Aim View");
        s = step(Row::kAimDistance, s, 1, rac3);
        CHECK(row_value(Row::kAimDistance, s, Lang::kEn) == "3.5");
        s.aim_distance = 6.0f;
        CHECK(step(Row::kAimDistance, s, 1, rac3).aim_distance == 2.5f);  // wraps
        CHECK(!row_help(Row::kTriggerFire, Lang::kDe).empty());
    }
    {  // the aim height (Anya, rac3 PR #7): an offset over the game's own, in the text and a menu row
        Settings s = preset(Preset::kModern, false);
        CHECK(s.aim_height == 0.0f && row_value(Row::kAimHeight, s, Lang::kEn) == "0.0");
        s = step(Row::kAimHeight, s, 1, GameRows{});
        CHECK(near(s.aim_height, 0.1f) && row_value(Row::kAimHeight, s, Lang::kEn) == "+0.1");
        s = step(Row::kAimHeight, step(Row::kAimHeight, s, -1, GameRows{}), -1, GameRows{});
        CHECK(row_value(Row::kAimHeight, s, Lang::kIt) == "-0.1" && row_name(Row::kAimHeight, Lang::kIt) == "Altezza di mira");
        CHECK(near(from_text(to_text(s)).aim_height, -0.1f) && from_text("height 9").aim_height == 1.5f);
        CHECK(shown(Row::kAimHeight, s, GameRows{}) && !shown(Row::kAimHeight, Settings{}, GameRows{}));
        // (Modern Gadgets: a game with gadgets of its own, Modern only; kept in the text)
        GameRows gg;
        gg.gadgets = true;
        CHECK(!shown(Row::kGadgetModern, s, GameRows{}) && shown(Row::kGadgetModern, s, gg) && !shown(Row::kGadgetModern, Settings{}, gg));
        s = step(Row::kGadgetModern, s, 1, gg);
        CHECK(s.gadget_modern && from_text(to_text(s)).gadget_modern && row_value(Row::kGadgetModern, s, Lang::kIt) == "Sì");
    }
    {  // the Lock-Strafe Mode with a direct mouse: its angles added as they are, the stick still
        Settings s;
        s.style = Style::kLockStrafe;
        Lock lock;
        LockInput in;
        in.allowed = true;
        lock.step(s, in, lock_tuning(LockLayout::kRac3));
        in.mouse_yaw = 0.25f;
        in.mouse_pitch = -0.1f;
        const LockFrame f = lock.step(s, in, lock_tuning(LockLayout::kRac3));
        CHECK(near(f.yaw, 0.25f) && near(f.pitch, -0.1f));
    }
    {  // the aim height (Anya, rac3 PR #7): an offset over the game's own, in the text and a menu row
        Settings s = preset(Preset::kModern, false);
        CHECK(s.aim_height == 0.0f && row_value(Row::kAimHeight, s, Lang::kEn) == "0.0");
        s = step(Row::kAimHeight, s, 1, GameRows{});
        CHECK(near(s.aim_height, 0.1f) && row_value(Row::kAimHeight, s, Lang::kEn) == "+0.1");
        s = step(Row::kAimHeight, step(Row::kAimHeight, s, -1, GameRows{}), -1, GameRows{});
        CHECK(row_value(Row::kAimHeight, s, Lang::kIt) == "-0.1" && row_name(Row::kAimHeight, Lang::kIt) == "Altezza di mira");
        CHECK(near(from_text(to_text(s)).aim_height, -0.1f) && from_text("height 9").aim_height == 1.5f);
        CHECK(shown(Row::kAimHeight, s, GameRows{}) && !shown(Row::kAimHeight, Settings{}, GameRows{}));
    }
    {  // the Lock-Strafe Mode (lock.h): buttons, settings text, the stick, the limits, the camera
        using namespace ps2;
        CHECK(lock_actions(kR1 | kL1, LockLayout::kRac3) == (kActFire | kActJump));
        CHECK(lock_actions(kR2, LockLayout::kRac3) == kActCrouch && lock_actions(kR2, LockLayout::kDeadlocked) == kActSelect);
        Settings s;
        s.style = Style::kLockStrafe;
        // rac1's bits: R1 (fire) -> Circle, L2 (look) -> L1, start (0x800) kept; off the style: unchanged
        CHECK(lock_remap(kR1 | kL2 | 0x800u, true, s) == (kCircle | kL1 | 0x800u));
        CHECK(lock_remap(kR1, false, s) == kR1 && lock_remap(kR1, true, Settings{}) == kR1);
        Settings d = s;
        d.lock_layout = LockLayout::kDeadlocked;
        d.lock_speed = 99;
        d.aim_assist = false;
        const Settings back = from_text(to_text(d));
        CHECK(back.lock_layout == LockLayout::kDeadlocked && back.lock_speed == 64 && !back.aim_assist);
        CHECK(from_text("style lock-strafe").lock_speed == 50);  // an older line: the defaults

        const LockTuning t = lock_tuning(LockLayout::kRac3);
        CHECK(near(lock_scale(50, t.base_fov, t), 1.03125f));
        CHECK(lock_score(0.5f, 0.9f) == 0.0f && near(lock_score(1.0f, 0.9f), 1.0f) && near(lock_score(0.95f, 0.9f), 0.5f));
        Lock lock;
        LockInput in;
        in.allowed = true;
        in.weapon = true;
        in.camera_yaw = 0.5f;
        LockFrame f = lock.step(Settings{}, in, t);
        CHECK(!f.active);  // another style
        f = lock.step(s, in, t);
        CHECK(f.active && f.started && f.strafe && near(f.yaw, 0.5f) && near(f.distance, 6.0f));
        // the stick, full left past the turbo: RAC3 turns at once, the speed grows by the turbo's accel
        in.rx = -1.0f;
        f = lock.step(s, in, t);
        CHECK(near(f.yaw, 0.5f + 0.00581776f * 1.03125f));
        {
            std::vector<double> saved;
            auto write = [&](auto x) { saved.push_back(x); };
            lock.visit_state(write);
            Lock restored, reference = lock;
            size_t at = 0;
            auto read = [&](auto& x) { x = saved.at(at++); };
            restored.visit_state(read);
            for (int i = 0; i < 30; ++i) {
                const auto a = reference.step(s, in, t), b = restored.step(s, in, t);
                CHECK(a.yaw == b.yaw && a.pitch == b.pitch && a.height == b.height && a.distance == b.distance);
            }
        }
        // half stick (squared: 0.25): the wanted speed under the current one is taken at once
        in.rx = -0.5f;
        const float y0 = f.yaw;
        f = lock.step(s, in, t);
        CHECK(near(f.yaw - y0, std::min(0.00581776f * 1.03125f + 0.00193926f * 0.25f * 1.03125f, 0.0261799f * 0.25f * 1.03125f)));
        in.rx = 0.0f;
        // the stick held one way then the other: the pitch stops at 60 degrees up (p = -up) and 70 down (p = down);
        // RAC3's flag for the mode inverts the pad's y
        in.ry = 1.0f;
        for (int i = 0; i < 300; ++i) f = lock.step(s, in, t);
        CHECK(near(f.pitch, -t.up));
        in.ry = -1.0f;
        for (int i = 0; i < 300; ++i) f = lock.step(s, in, t);
        CHECK(near(f.pitch, t.down));
        Settings inv = s;  // the player's Inverted on top of it
        inv.lock_invert_pitch = true;
        for (int i = 0; i < 200; ++i) f = lock.step(inv, in, t);
        CHECK(near(f.pitch, -t.up));
        in.ry = 0.0f;
        // a wall: in at once, out by the spring
        in.wall = 2.0f;
        f = lock.step(s, in, t);
        CHECK(near(f.distance, 2.0f));
        in.wall = -1.0f;
        f = lock.step(s, in, t);
        CHECK(near(f.distance, 2.0f + 0.0055556f));
        // the look standing still: first person, the eye, the distance going to 0; released: back at max(current, 2)
        in.look = in.can_look = true;
        for (int i = 0; i < 120; ++i) f = lock.step(s, in, t);
        CHECK(f.first_person && near(f.distance, 0.0f) && near(f.height, 1.75f));
        in.look = false;
        f = lock.step(s, in, t);
        CHECK(!f.first_person && f.distance >= 2.0f);
        // suspended (a vehicle...): the game's own camera, the stick's speed dropped
        in.allowed = false;
        f = lock.step(s, in, t);
        CHECK(!f.active && f.ended);
    }
    {  // Tap Triangle: the short press and the hold, the last items (rac1's tests/unit/quick_tap_test.cpp)
        using A = QuickTap::Action;
        QuickTap q;
        auto all = [](uint32_t) { return true; };
        for (int n = 1; n <= 16; ++n) {
            for (int i = 0; i < n; ++i) CHECK(q.update(i == 0, true, false) == (i == 8 ? A::kHold : A::kWait));
            CHECK(q.update(false, false, true) == (n < 9 ? A::kTap : A::kWait));
        }
        q.update(true, true, false);
        CHECK(q.update(false, false, false) == A::kWait);
        CHECK(q.update(false, false, true) == A::kWait);
        q.observe(1);
        CHECK(q.choose(3, all) == 0);
        q.observe(2);
        q.observe(3);
        for (uint32_t i : {2, 1, 3, 2, 1, 3}) {
            CHECK(q.choose(3, all) == i);
            q.observe(i);
        }
        for (uint32_t i : {2, 3, 2, 3}) {
            CHECK(q.choose(2, all) == i);
            q.observe(i);
        }
        CHECK(q.choose(3, [](uint32_t i) { return i != 2; }) == 1);
        q.observe(1);
        CHECK(q.choose(3, all) == 3);
        q.observe(4);
        CHECK(q.choose(3, all) == 1);
        CHECK(q.choose(3, [](uint32_t) { return false; }) == 0);
    }
    {  // the tap of a ring that opens on the press
        // held for `hold` ticks, the ring open from tick `from` for `len` ticks, a place chosen from tick `pick`, the item asked for
        // changed at tick `ask`: how many taps, over 100 ticks
        auto taps = [](RingTap& r, int hold, int from, int len, int pick = 1000, int ask = 1000) {
            int n = 0;
            for (int t = 0; t < 100; ++t) n += r.step(t < hold, t >= from && t < from + len, t >= pick, t >= ask ? 7u : 3u);
            return n;
        };
        RingTap r;
        CHECK(taps(r, 4, 1, 7) == 1);       // the ring lingers after the release (RAC2's)
        CHECK(taps(r, 4, 0, 4) == 1);       // closed with it
        CHECK(taps(r, 2, 6, 2) == 1);       // opened after it (the pause first)
        CHECK(taps(r, 8, 1, 9) == 1);
        CHECK(taps(r, 9, 1, 12) == 0);      // a hold
        CHECK(taps(r, 40, 1, 45) == 0);
        CHECK(taps(r, 4, 200, 0) == 0);     // no ring: a vendor's press
        CHECK(taps(r, 4, 80, 5) == 0);      // a ring much later is not this press's
        CHECK(taps(r, 6, 1, 9, 4) == 0);    // a quick flick to a place: the ring's own choice
        CHECK(taps(r, 6, 1, 9, 1000, 9) == 0);  // the ring took an item as it closed
        CHECK(taps(r, 4, 1, 7) == 1);       // and none of it stays
        // two taps in a row, the second before the ring has closed: one tap, the last press's
        int n = 0;
        for (int t = 0; t < 60; ++t) n += r.step(t < 3 || (t >= 5 && t < 8), t >= 1 && t < 12, false, 3);
        CHECK(n == 1);
        r.items.observe(5);
        r.reset();
        CHECK(r.items.recent[0] == 0);
    }
    return finish("control");
}
