// rac/control/lock.cpp — the Lock-Strafe Mode of R&C 3 and Deadlocked (lock.h). Numbers read from the games' code (level 1
// of each): RAC3 0x410b08 (stick), 0x411538 (camera, walls), 0x411918 (assist), 0x50ff18 (mode in force); Deadlocked
// 0x5620a0, 0x562e40, 0x563710, 0x68de60 (docs/control-styles.md 3.4).
#include "rac/control/lock.h"

#include <algorithm>
#include <cmath>

#include "rac/control/remap.h"

namespace rac::control {

namespace {

float sign(float v) { return v > 0.0f ? 1.0f : v < 0.0f ? -1.0f : 0.0f; }

// A speed toward `wanted`: set at once when smaller in size than the current one, else approached by `accel` (both
// games' stick)
float approach(float cur, float wanted, float accel) {
    if (std::fabs(wanted) < std::fabs(cur)) return wanted;
    if (cur < wanted) return std::min(cur + accel, wanted);
    return std::max(cur - accel, wanted);
}

// A value sprung toward `target`: the speed grows by `accel` a tick up to `max`, never past the target (the camera's
// height and distance)
void spring(float& value, float& speed, float target, float accel, float max) {
    const float diff = target - value;
    if (diff == 0.0f) {
        speed = 0.0f;
        return;
    }
    float v = std::fabs(speed) + accel;
    if (v > max) v = max;
    if (v >= std::fabs(diff)) {
        value = target;
        speed = 0.0f;
        return;
    }
    speed = v * sign(diff);
    value += speed;
}

}  // namespace

LockButtons lock_buttons(LockLayout l) {
    using namespace ps2;
    if (l == LockLayout::kDeadlocked)  // L2 looks (standing) and crouches, R2 is the weapon select
        return {kL2, kL2, kCross | kL1, kCircle | kR1, kTriangle | kR2, kSquare};
    return {kL2, kR2, kCross | kL1, kCircle | kR1, kTriangle, kSquare};
}

uint32_t lock_actions(uint32_t held, LockLayout l) {
    const LockButtons b = lock_buttons(l);
    uint32_t a = 0;
    if (held & b.look) a |= kActLook;
    if (held & b.crouch) a |= kActCrouch;
    if (held & b.jump) a |= kActJump;
    if (held & b.fire) a |= kActFire;
    if (held & b.select) a |= kActSelect;
    if (held & b.wrench) a |= kActWrench;
    return a;
}

uint32_t lock_remap(uint32_t held, bool active, const Settings& s, const ActionBits& bits) {
    if (!active || s.style != Style::kLockStrafe) return held;
    const uint32_t a = lock_actions(held, s.lock_layout);
    uint32_t out = held & ~0xffu;
    if (a & kActLook) out |= bits.look;
    if (a & kActCrouch) out |= bits.crouch;
    if (a & kActJump) out |= bits.jump;
    if (a & kActFire) out |= bits.fire;
    if (a & kActSelect) out |= bits.select;
    if (a & kActWrench) out |= bits.wrench;
    return out;
}

LockTuning lock_tuning(LockLayout l) {
    LockTuning t;  // RAC3's
    if (l == LockLayout::kDeadlocked) {
        t.eye = 1.15f;
        t.eye_crouch = 0.6f;
        t.height_accel = 32.0f / 3600.0f;  // 32 u/s2 at 60 ticks
        t.height_max = 64.0f / 60.0f;
        t.jump_follow = 3.5f;
        t.up = 1.2217305f;  // up 70 degrees
        t.square = false;
        t.yaw_rate = 0.0523599f;
        t.turbo_accel = 0.00349066f;
        t.turbo_delay = 1;  // from the 2nd tick, with a target or not
        t.turbo_delay_target = 1;
        t.invert_yaw = false;
        t.invert_pitch = false;
        t.cone = 0.3490659f;
        t.range = 45.0f;
    }
    return t;
}

float lock_scale(int speed, float fov, const LockTuning& t) {
    const float k = static_cast<float>(std::clamp(speed, 0, 64)) / 64.0f;
    return (fov / t.base_fov) * (0.25f + k * (1.25f - 0.25f));
}

float lock_cone(float fov, const LockTuning& t) { return t.cone * fov / t.base_fov; }

float lock_score(float c, float C) {
    if (c < C || C >= 1.0f) return 0.0f;
    return std::min((c - C) / (1.0f - C), 1.0f);
}

LockFrame Lock::step(const Settings& s, const LockInput& in, const LockTuning& t) {
    LockFrame f;
    f.active = s.style == Style::kLockStrafe && in.allowed;
    f.started = f.active && !was_;
    f.ended = !f.active && was_;
    was_ = f.active;
    if (!f.active) {
        fp_ = false;
        turbo_ = 0;
        yaw_speed_ = pitch_speed_ = 0.0f;
        return f;
    }
    if (f.started) {
        yaw_ = in.camera_yaw;
        pitch_ = in.camera_pitch;
        up_ = t.up;
        distance_ = t.back;
        dist_speed_ = 0.0f;
        height_ = t.eye;  // (RAC3: the pivot starts at 1.75 and springs to 2.0)
        height_speed_ = 0.0f;
    }

    // first person: the look held standing still; back to the lock at max(current, 2.0)
    const bool fp = in.look && in.can_look;
    if (fp && !fp_) up_ = t.fp_limit;
    if (!fp && fp_) distance_ = std::max(distance_, 2.0f);
    fp_ = fp;

    // the stick: x = -rx, y = ry; a set inversion flag negates the axis (the game's for the mode, then the player's)
    float x = -in.rx, y = in.ry;
    if (t.invert_yaw != s.lock_invert_yaw) x = -x;
    if (t.invert_pitch != s.lock_invert_pitch) y = -y;
    if (t.square) {
        x *= std::fabs(x);
        y *= std::fabs(y);
    }
    const float S = lock_scale(s.lock_speed, in.fov, t);
    const bool target = s.aim_assist && in.target;
    turbo_ = std::fabs(x) > t.turbo_on ? turbo_ + 1 : 0;
    const bool turbo = turbo_ > (target ? t.turbo_delay_target : t.turbo_delay);
    float want_yaw, yaw_accel;
    if (turbo) {
        want_yaw = t.turbo_rate * sign(x) * S;
        yaw_accel = t.turbo_accel * S * (target ? t.target_turbo_accel : 1.0f);
    } else {
        want_yaw = t.yaw_rate * x * S;
        yaw_accel = t.yaw_accel * std::fabs(x) * S;
    }
    float want_pitch = t.pitch_rate * y * S;
    const float pitch_accel = t.pitch_accel * std::fabs(y) * S;
    if (target) {  // the assist slows the stick over a target (not the turbo's yaw)
        if (!turbo) want_yaw *= 1.0f - t.slow_yaw * in.score;
        want_pitch *= 1.0f - t.slow_pitch * in.score;
    }
    yaw_speed_ = approach(yaw_speed_, want_yaw, yaw_accel);
    pitch_speed_ = approach(pitch_speed_, want_pitch, pitch_accel);
    yaw_ += yaw_speed_ + in.mouse_yaw;
    pitch_ += pitch_speed_ + in.mouse_pitch;

    // the assist keeps the reticle on the target while the hero or the target moves (only with the stick off centre, no
    // turbo): this tick's relative movement, its length capped, over the distance
    if (target && !turbo && (x != 0.0f || y != 0.0f) && in.distance > 0.0f) {
        float l = in.rel_left, u = in.rel_up;
        const float len = std::sqrt(l * l + u * u);
        if (len > t.follow_cap) {
            l *= t.follow_cap / len;
            u *= t.follow_cap / len;
        }
        yaw_ += std::clamp(-(l / in.distance) * t.follow_yaw * in.score, -t.follow_yaw_max, t.follow_yaw_max);
        float k = 1.0f;
        if (in.distance < t.follow_near)
            k = std::max(0.0f, (in.distance - t.follow_near_from) / (t.follow_near - t.follow_near_from));
        pitch_ += (u / in.distance) * t.follow_pitch * in.score * k;
    }
    // wrapped to (-pi, pi]
    constexpr float kPi = 3.14159265f;
    if (yaw_ > kPi) yaw_ -= 2.0f * kPi;
    if (yaw_ <= -kPi) yaw_ += 2.0f * kPi;

    // the pitch's limits: the up limit eases back to the mode's each frame
    if (up_ > t.up) up_ = std::max(up_ - t.up_ease, t.up);
    const float down = fp ? t.fp_limit : t.down;
    pitch_ = std::clamp(pitch_, -up_, down);

    // the pivot's height: the eye in first person; in the lock 2.0, not following a jump under `jump_follow`
    float h = t.pivot;
    if (fp) h = in.crouched ? t.eye_crouch : t.eye;
    else if (in.airborne && in.above_ground < t.jump_follow) h = t.pivot - in.above_ground;
    spring(height_, height_speed_, h, t.height_accel, t.height_max);

    // the distance: 0 in first person; in the lock `back`, snapped in to a wall at once, sprung out after it
    if (fp) {
        spring(distance_, dist_speed_, 0.0f, t.fp_accel, t.fp_max);
    } else {
        float want = t.back;
        if (in.wall >= 0.0f && in.wall < want) want = in.wall;
        if (want < distance_) {
            distance_ = want;
            dist_speed_ = 0.0f;
        } else {
            spring(distance_, dist_speed_, want, t.wall_accel, t.wall_max);
        }
    }

    f.strafe = in.weapon;
    f.first_person = fp;
    f.yaw = yaw_;
    f.pitch = pitch_;
    f.distance = distance_;
    f.height = height_;
    return f;
}

}  // namespace rac::control
