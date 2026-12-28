#version 450
#extension GL_GOOGLE_include_directive : require
// the sun's shadows on a finished picture under a head of its own, as a game writes it (tests/look/run.sh: it compiles)
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler2DArrayShadow uShMap;
layout(std140, set = 0, binding = 2) uniform Shadow {
    mat4 uShCasc[3];
    vec3 uShPart, uShTexel, uShSun, uShKey, uShEye, uAxisX, uAxisY, uAxisZ;
    float uShKeyAway, uShStrength, uShSunK, uNear;
};
#define RAC_LOOK_SKY(d) ((d) <= 0.0)
#define RAC_LOOK_KEY(d) (d)
#define RAC_LOOK_DTEX(uv) textureLod(uDepth, uv, 0.0).r
#define RAC_LOOK_DSIZE vec2(textureSize(uDepth, 0))
vec3 at_world(vec2 uv, float d) { return uShEye + (uNear / max(d, 1e-9)) * (uAxisX * (uv.x * 2.0 - 1.0) + uAxisY * (1.0 - uv.y * 2.0) + uAxisZ); }
#define RAC_LOOK_WORLD(uv, d) at_world(uv, d)
#define RAC_LOOK_CLEAR(P) 1.0
#include "rac_look/kSunSeenBody.glsl"
#include "rac_look/kSunShadeBody.glsl"
