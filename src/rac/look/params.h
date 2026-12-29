// rac/look/params.h: the ambient occlusion's modes as the shaders take them, and each one's reach, strength and bias
// (docs/graphics.md, G1b). RAC1's tuning (its mrp_lighting.cpp, 0.5.x), shared so that a mode looks the same in every game whose
// depth runs in world units.
#pragma once

namespace rac::look {

// The shader a mode runs: kAoBody's uParam.w 1 .. 4, or MXAO (kMxaoCommon / kMxaoBody)
enum AoShader : int { kAoSsao = 1, kAoSsaoPlus = 2, kAoHbao = 3, kAoGtao = 4, kAoMxao = 5 };

struct AoTuning {
    float radius;    // the reach, world units
    float strength;  // at an intensity of 100 % (Options > Graphics > AO Intensity scales it)
    float bias;      // kAoBody: the taps' offset along the normal (units); MXAO: the cosine a tap must pass
};

// The sphere-sampling modes 1.5 units, the horizon-based ones 3 (their falloff is smoother), MXAO 2.5. Until RAC1 0.4.x every
// mode used 0.9 units and 70 %: on its scenes (a crate about 2 units, Ratchet about 1.5, buildings tens) that darkened 1 to 2
// levels of 255 on average, so the modes looked the same.
constexpr AoTuning ao_tuning(int shader) {
    switch (shader) {
        case kAoSsao: return {1.5f, 1.0f, 0.02f};
        case kAoSsaoPlus: return {1.5f, 1.2f, 0.02f};
        case kAoHbao: return {3.0f, 2.0f, 0.02f};
        case kAoGtao: return {3.0f, 2.5f, 0.02f};
        default: return {2.5f, 2.8f, 0.30f};  // (MXAO)
    }
}

}  // namespace rac::look
