// rac/look/rays.h: the sun's rays' CPU side (docs/graphics.md, G1b): the three steps, where the sun is on the picture, and what the four
// passes of rac/look/glsl.h (kRaysMaskBody, kRaysBlurBody, kRaysSplitBody, kRaysAddBody) are given. RAC1's (its mrp_lighting.cpp, whose
// OpenGL and Vulkan paths each had these sums), the same operations in the same order: the same floats.
//
//   the mask    the sky's texels near the sun, tinted: RGBA16F at 1 / div of the picture, from its depth and its colour
//   the blur    toward the sun, `taps` of them: another image as large
//   the split   the shafts apart from the broad light: into the mask's image
//   the add     onto the picture, blended (ONE_MINUS_DST_COLOR, ONE), its alpha left as it was
#pragma once

#include <algorithm>
#include <cmath>

namespace rac::look {

// A step of the option: the images' size (the picture's over it), the blur's taps, the light's gain and the most it adds
struct RaysStep {
    int div, taps;
    float gain, cap;
};
inline constexpr int kRaysSteps = 3;
constexpr RaysStep rays_step(int level) {  // 1 Low, 2 Medium, 3 High
    switch (level) {
        case 3: return {3, 56, 7.0f, 0.45f};
        case 2: return {4, 40, 5.0f, 0.36f};
        default: return {8, 24, 3.5f, 0.28f};
    }
}

// How much of the broad light stays in front of an open sky, near the sun and far from it, and how fast it goes from one to the other
struct RaysShape {
    float open_near = 0.7f, open_far = 0.12f, fall = 5.0f;
};

struct RaysIn {
    int level = 1;             // 1 .. 3
    float clip[4] = {};        // the sun in the view's clip space: a point far toward it (kRaysFar units from the eye), w <= 0 behind
    float key[3] = {};         // the key light's colour, in any scale; none: a warm white
    float weight = 0;          // the sun's here: 0 none .. 1
    float strength = 1;        // the level's
    float gain = 1;            // (testing) times the step's
    int w = 0, h = 0;          // the picture's pixels
};
inline constexpr float kRaysFar = 2000.0f;

// What the passes take. uSun and vUv run 0 .. 1 over the picture, as clip * 0.5 + 0.5 (a game whose pictures' first row is the other end
// gives `clip` in the way its vUv goes)
struct RaysPass {
    int w = 0, h = 0;          // the mask's and the blur's images
    float sun[2] = {};         // uSun
    float aspect = 1;          // uAspect.x (y: 1), RAC_LOOK_ASPECT, uB.x
    float tint[3] = {};        // uTint
    int taps = 40;             // uTaps
    float blur[4] = {};        // uParam
    float fade = 0;            // 1 on the picture .. 0 at 0.6 of it past its edge
    float add = 0, cap = 1;    // uK, uCap
};

// False: nothing to draw (off, no sun, behind the camera or too far off the picture)
inline bool rays_pass(const RaysIn& in, RaysPass& out) {
    if (in.level <= 0 || !(in.weight > 0.0f) || !(in.strength > 0.0f) || in.w <= 0 || in.h <= 0) return false;
    const float cw = in.clip[3];
    if (!(cw > 0.0f)) return false;
    out.sun[0] = in.clip[0] / cw * 0.5f + 0.5f, out.sun[1] = in.clip[1] / cw * 0.5f + 0.5f;
    const float off = std::max({-out.sun[0], out.sun[0] - 1.0f, -out.sun[1], out.sun[1] - 1.0f, 0.0f});
    out.fade = std::clamp(1.0f - off / 0.6f, 0.0f, 1.0f);
    if (!(out.fade > 0.0f)) return false;
    const RaysStep step = rays_step(std::min(in.level, kRaysSteps));
    out.w = std::max(1, in.w / step.div), out.h = std::max(1, in.h / step.div);
    out.aspect = static_cast<float>(in.w) / static_cast<float>(in.h);
    const float most = std::max({in.key[0], in.key[1], in.key[2], 1e-3f});
    const bool lit = in.key[0] + in.key[1] + in.key[2] > 0.0f;
    constexpr float kWarm[3] = {1.0f, 0.95f, 0.85f};
    for (int i = 0; i < 3; ++i) out.tint[i] = lit ? in.key[i] / most : kWarm[i];
    out.taps = step.taps;
    out.blur[0] = 0.9f;  // (the reach: this much of the way to the sun)
    // (the taps' decay and weight for the step's count: the reach and the fall-off along it as with 40)
    out.blur[1] = step.taps == 40 ? 0.945f : static_cast<float>(std::pow(0.945, 40.0 / step.taps));
    out.blur[2] = 1.0f / static_cast<float>(step.taps) * 4.0f;
    out.blur[3] = 1.0f;
    const float weight = std::min(in.weight, 1.0f);
    out.add = step.gain * in.gain * in.strength * out.fade * weight;
    out.cap = step.cap * in.strength * std::max(out.fade * weight, 1e-3f);
    return true;
}

}  // namespace rac::look
