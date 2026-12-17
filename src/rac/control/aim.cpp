// rac/control/aim.cpp — aim.h
#include "rac/control/aim.h"

#include <algorithm>

namespace rac::control {

namespace {
constexpr float kPi = 3.14159265358979f;
}

float angle_add(float a, float b) {
    float r = a + b;
    while (r > kPi) r -= 2.0f * kPi;
    while (r <= -kPi) r += 2.0f * kPi;
    return r;
}

float smoothstep01(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

AimFrame Aim::step(const Settings& s, const AimInput& in, const AimTuning& t) {
    AimFrame f;
    const bool modern = s.style == Style::kModern;
    const bool aim = modern && in.button && in.allowed;
    f.started = aim && !was_;
    f.ended = !aim && was_;
    if (f.started) {
        yaw_ = in.camera_yaw;
        pitch_ = std::clamp(in.camera_pitch, t.pitch_min, t.pitch_max);
        release_ = 0;
        pitch_release_ = 0;
    }
    if (f.ended) {
        release_ = t.release_frames;
        pitch_release_ = t.pitch_release_frames;
    }
    was_ = aim;
    if (aim) {
        yaw_ = angle_add(yaw_, in.rx * t.turn_rate * static_cast<float>(s.speed_h) / 100.0f);
        if (in.mouse_yaw != 0.0f) yaw_ = angle_add(yaw_, in.mouse_yaw);
        pitch_ = std::clamp(pitch_ - in.ry * t.pitch_rate * static_cast<float>(s.speed_v) / 100.0f - in.mouse_pitch, t.pitch_min,
                            t.pitch_max);
    } else {
        if (release_ > 0) {
            f.yaw_release = smoothstep01(static_cast<float>(release_) / static_cast<float>(t.release_frames));
            release_ -= (in.rx < t.stick_turn && -in.rx < t.stick_turn) ? 1 : 4;
            if (release_ < 0) release_ = 0;
        }
        if (pitch_release_ > 0) {
            f.pitch_release = smoothstep01(static_cast<float>(pitch_release_) / static_cast<float>(t.pitch_release_frames));
            --pitch_release_;
        }
    }
    // the shoulder view eases in while aiming, out after (Centred: no shoulder, the follow distance kept)
    const bool shoulder_on = aim && s.view == AimView::kShoulder;
    const float rate = t.ease_frames > 0 ? 1.0f / static_cast<float>(t.ease_frames) : 1.0f;
    shoulder_ = shoulder_on ? std::min(1.0f, shoulder_ + rate) : std::max(0.0f, shoulder_ - rate);
    f.shoulder = smoothstep01(shoulder_);
    f.aiming = aim;
    f.yaw = yaw_;
    f.pitch = pitch_;
    f.back = s.aim_distance;
    f.right = s.view == AimView::kCentred ? 0.0f : s.aim_side;
    f.up = t.up;
    return f;
}

}  // namespace rac::control
