#version 450
// The world's pixels. CUTOUT: those under half opaque are dropped (the opaque ones' shader has no discard, so that the depth
// test runs before it).
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;
    vec4 morph;
};
layout(location = 0) in vec3 uvl;
layout(location = 1) in vec4 colour;
layout(location = 2) in float clear_;
layout(location = 0) out vec4 pixel;

void main() {
    vec4 t = texture(tex, uvl);
#ifdef CUTOUT
    if (t.a < 0.5) discard;
#endif
    vec4 c = t * colour;
    pixel = vec4(mix(fog_colour.rgb, min(c.rgb, 1.0), clear_), min(c.a, 1.0));
}
