#version 450
// The world's pixels. A cutout's are drawn twice: CUTOUT those opaque enough to cover what is behind (with their depth), FRINGE
// the others, only mixed. The other surfaces' shader has no discard, so that the depth test runs before it.
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;
    vec4 bands;
};
layout(location = 0) in vec3 uvl;
layout(location = 1) noperspective in vec4 colour;
layout(location = 2) noperspective in float clear_;
layout(location = 0) out vec4 pixel;

void main() {
    vec4 t = texture(tex, uvl);
    vec4 c = t * colour;
#ifdef CUTOUT
    if (c.a < fog_colour.w) discard;
#elif defined(FRINGE)
    if (c.a >= fog_colour.w || c.a <= 0.0) discard;
#endif
    pixel = vec4(mix(fog_colour.rgb, min(c.rgb, 1.0), clear_), min(c.a, 1.0));
}
