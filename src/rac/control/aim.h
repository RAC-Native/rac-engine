#pragma once
// rac/control/aim.h — the aim's state, per player: rac1's modern aim (src/game/enhance/advanced.cpp, native/1.0
// d7209f8d: advanced_aim_before_camera, aim_shoulder, aim_pitch_hold, advanced_aim_after_camera) without its EE memory.
//
// The game gives each frame whether the aim button is held and aiming is allowed (gameplay, a weapon, a state that
// strafes...), the right stick as the game's own camera options sign it, the mouse's angles, and the camera's heading and
// pitch; it gets back the aim's heading and pitch, the weights to ease the view in and out, and the view's offset in the
// aim's frame. The trigonometry and the collision stay the game's (its own sin / cos and ray test, so a port's results
// are its own to the bit): only additions, products and clamps here.

#include "rac/control/style.h"

namespace rac::control {

struct AimTuning {  // rac1's values (advanced.cpp)
    float turn_rate = 0.045f;    // radians a frame at full stick, at speed 100 %
    float pitch_rate = 0.03f;
    float pitch_min = -0.75f, pitch_max = 0.55f;  // looking down / up (radians)
    int ease_frames = 8;          // the shoulder view eased in / out
    int release_frames = 60;      // after the aim, the heading eased back to the camera's own
    int pitch_release_frames = 30;
    float stick_turn = 0.2f;      // the right stick's x past this while releasing: the release goes 4 times as fast
    float up = 0.1f;              // the shoulder view's height over the pivot
};

struct AimInput {
    bool button = false;     // the aim button (Modern: L2) held, as the remap read it
    bool allowed = false;    // the game allows aiming now
    float rx = 0.0f, ry = 0.0f;   // the right stick, signed as the game's camera options turn it: +rx turns the heading by +,
                                  // +ry pitches the view down (rac1: `a`, `b` of cam0_turn)
    float mouse_yaw = 0.0f, mouse_pitch = 0.0f;  // the Direct mouse's angles this frame (radians, added as they are)
    float camera_yaw = 0.0f, camera_pitch = 0.0f;  // the camera's own, taken when the aim starts
};

struct AimFrame {
    bool aiming = false;          // the aim held this frame
    bool started = false, ended = false;
    float yaw = 0.0f, pitch = 0.0f;  // the aim's heading and pitch (hold the camera and the hero on them)
    float shoulder = 0.0f;        // 0..1 smoothstep: how far the view is over the shoulder
    float yaw_release = 0.0f;     // after the aim: 0..1 smoothstep weight of the aim's heading over the camera's own
    float pitch_release = 0.0f;   // the same for the pitch
    // the view's offset from the pivot, in the aim's frame (back along the forward row, right, up), at full shoulder;
    // multiply by `shoulder`
    float back = 0.0f, right = 0.0f, up = 0.0f;
};

class Aim {
public:
    AimFrame step(const Settings& s, const AimInput& in, const AimTuning& t = {});
    void reset() { *this = Aim{}; }
    bool aiming() const { return was_; }
    float yaw() const { return yaw_; }
    float pitch() const { return pitch_; }

private:
    bool was_ = false;
    float yaw_ = 0.0f, pitch_ = 0.0f;
    float shoulder_ = 0.0f;   // linear, before the smoothstep
    int release_ = 0, pitch_release_ = 0;
};

// angle a + b wrapped to (-pi, pi]
float angle_add(float a, float b);
float smoothstep01(float x);

}  // namespace rac::control
