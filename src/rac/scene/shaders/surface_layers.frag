#version 450
// Lava, sludge: a colour and two pairs of pictures that move over it, in one go. A pair is as much of its second picture's colour as its
// first one's alpha says, added to what is there or taken from it
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;    // the fog's colour; the opacity (less than 0: the alpha's own)
    vec4 how;    // the least and the most the fog leaves
    uvec4 what;  // 8 solid, 32 four pictures (else two), 64 they take; the texture's layer; -
};
layout(location = 0) in vec4 uv01;
layout(location = 1) in vec4 uv23;
layout(location = 2) in vec4 colour;
layout(location = 3) in vec4 over;
layout(location = 4) in float clear;
layout(location = 0) out vec4 pixel;

void pair(vec2 uv_much, vec2 uv_light, float seen, inout vec3 rgb, inout float behind) {
    float much = min(texture(tex, vec3(uv_much, float(what.y))).a * over.a, 255.0 / 128.0);
    vec3 light = mix(fog.rgb, min(texture(tex, vec3(uv_light, float(what.y))).rgb * over.rgb, 1.0), seen);
    if ((what.x & 64u) != 0u)
        rgb += (rgb - light) * much, behind *= 1.0 + much;
    else
        rgb += light * much;
    rgb = clamp(rgb, 0.0, 1.0);
}

void main() {
    float a = (what.x & 8u) != 0u ? 1.0 : min(fog.a < 0.0 ? colour.a : fog.a, 1.0);
    float seen = clamp(clear, how.x, how.y);
    vec3 rgb = mix(fog.rgb, min(colour.rgb, 1.0), seen) * a;
    float behind = 1.0 - a;  // how much is left of what is behind
    pair(uv01.xy, uv01.zw, seen, rgb, behind);
    if ((what.x & 32u) != 0u) pair(uv23.xy, uv23.zw, seen, rgb, behind);
    pixel = vec4(rgb, 1.0 - min(behind, 1.0));
}
