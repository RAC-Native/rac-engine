// tests/control/control_test.cpp: rac::control (docs/control-styles.md).
#include <cfenv>
#include <cmath>

#include "check.h"
#include "rac/control/aim.h"
#include "rac/control/feel.h"
#include "rac/control/menu.h"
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
        CHECK(row_value(Row::kStyle, s, Lang::kIt) == "Moderno" && row_name(Row::kAimView, Lang::kEn) == "Aim View");
        s = step(Row::kAimDistance, s, 1, rac3);
        CHECK(row_value(Row::kAimDistance, s, Lang::kEn) == "3.5");
        s.aim_distance = 6.0f;
        CHECK(step(Row::kAimDistance, s, 1, rac3).aim_distance == 2.5f);  // wraps
        CHECK(!row_help(Row::kTriggerFire, Lang::kDe).empty());
    }
    return finish("control");
}
