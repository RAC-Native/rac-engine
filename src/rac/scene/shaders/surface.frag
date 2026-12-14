#version 450
// The surfaces' pixels, their colour by how much there is of it already (as effect.frag)
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;    // the fog's colour; the opacity (less than 0: the alpha's own)
    vec4 how;    // the least and the most the fog leaves, the alpha's cut, the way to the next texture
    uvec4 what;  // 1 a texture, 2 it turns into another, 4 its alpha counts, 8 solid, 16 it adds; the two layers
};
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 colour;
layout(location = 2) in float clear;
layout(location = 0) out vec4 pixel;

void main() {
    vec4 c = colour;
    if ((what.x & 1u) != 0u) {
        vec4 t = texture(tex, vec3(uv, float(what.y)));
        if ((what.x & 2u) != 0u) t = mix(t, texture(tex, vec3(uv, float(what.z))), how.w);
        c.rgb *= t.rgb;
        if ((what.x & 4u) != 0u) c.a *= t.a;
    }
    if (c.a < how.z) discard;
    float a = (what.x & 8u) != 0u ? 1.0 : min(fog.a < 0.0 ? c.a : fog.a, 1.0);
    vec3 seen = mix(fog.rgb, min(c.rgb, 1.0), clamp(clear, how.x, how.y));
    pixel = vec4(seen * a, (what.x & 16u) != 0u ? 0.0 : a);
}
