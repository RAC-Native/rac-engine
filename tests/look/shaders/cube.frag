#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec3 vWorld;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform samplerCubeArrayShadow uPtMap;
layout(push_constant) uniform Lamp { vec4 lamp; float uPtNear; };
#include "rac_look/kSunCubeBody.glsl"
void main() { FragColor = vec4(sh_cube(vWorld, lamp.xyz, lamp.w, 0.0)); }
