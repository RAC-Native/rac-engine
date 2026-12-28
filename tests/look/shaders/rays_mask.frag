#version 450
#extension GL_GOOGLE_include_directive : require
// (a depth that is 0 at the sky: RAC2's)
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler2D uColor;
layout(push_constant) uniform Rays { vec2 uSun, uAspect; vec4 tint; };
#define uTint tint.rgb
#define RAC_LOOK_SRC_UV vUv
#define RAC_LOOK_RAYS_NEAR(d) ((d) > 0.0)
#include "rac_look/kRaysMaskBody.glsl"
