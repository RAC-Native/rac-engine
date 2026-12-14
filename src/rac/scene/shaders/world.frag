#version 450
#ifdef LIT
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
#include "sun.glsl"
#include "points.glsl"
#endif
// The world's pixels. A cutout's are drawn twice: CUTOUT those opaque enough to cover what is behind (with their depth), FRINGE
// the others, only mixed. The other surfaces' shader has no discard, so that the depth test runs before it.
// LIT: the level's colours with their key light's share taken off and the sun's, from where it is and as far as it is seen, put in
// its place, then the point lights'; OBJECT: an object's, whose key light is hidden where the sun is.
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;
    vec4 bands;
#ifdef LIT
    vec4 glow;  // where the texture's layers start in `glows`, how many those are
#endif
};
layout(location = 0) in vec3 uvl;
layout(location = 1) noperspective in vec4 colour;
layout(location = 2) noperspective in float clear_;
layout(location = 0) out vec4 pixel;
#ifdef LIT
layout(location = 3) in vec3 from_eye;
layout(std430, binding = 6) readonly buffer Glows { vec2 glows[]; };  // strength, from which brightness

#ifdef OBJECT
layout(location = 4) noperspective in vec3 unkeyed;  // the colour without its key light
#endif

vec3 share(vec3 n, vec3 to) {
    float d = dot(n, to);
    return light.key_colour.rgb * max(d, light.key.w * d);
}
vec3 lit(vec3 c) {
    if (light.sun.w == 0.0 && light.texel.w == 0.0) return c;
    vec3 n = cross(dFdx(from_eye), dFdy(from_eye));
    float len = length(n);
    if (!(len > 0.0)) return c;  // (a triangle seen on its edge)
    n /= dot(n, from_eye) > 0.0 ? -len : len;  // (towards the eye, whatever its winding)
    vec3 at = light.eye.xyz + from_eye;
    if (light.sun.w != 0.0) {
#ifdef OBJECT
        c = mix(unkeyed, c, 1.0 - (1.0 - sun_seen(at, n)) * light.key_colour.w * light.sun.w);
#else
        float seen = dot(n, light.sun.xyz) > 0.0 ? 1.0 - (1.0 - sun_seen(at, n)) * light.key_colour.w : 1.0;
        c = max(c + light.sun.w * (share(n, light.sun.xyz) * seen - share(n, light.key.xyz)), 0.0);
#endif
    }
    return light.texel.w == 0.0 ? c : c + points_light(from_eye, n);
}
// What shines by itself: no darker than the level's own colours make it (`own`)
vec3 glowing(vec3 c, vec3 own, vec3 t) {
    float at = glow.x + floor(uvl.z + 0.5);
    if (at >= glow.y) return c;
    vec2 g = glows[uint(at)];
    if (g.x <= 0.0) return c;
    float much = g.y > 0.0 ? smoothstep(g.y - 0.04, g.y + 0.04, max(t.r, max(t.g, t.b))) : 1.0;
    return mix(c, max(c, own * g.x), much);
}
#endif

void main() {
    vec4 t = texture(tex, uvl);
#ifdef LIT
    vec4 c = t * vec4(lit(colour.rgb), colour.a);
    c.rgb = glowing(c.rgb, t.rgb * colour.rgb, t.rgb);
#else
    vec4 c = t * colour;
#endif
#ifdef CUTOUT
    if (c.a < fog_colour.w) discard;
#elif defined(FRINGE)
    if (c.a >= fog_colour.w || c.a <= 0.0) discard;
#endif
    pixel = vec4(mix(fog_colour.rgb, min(c.rgb, 1.0), clear_), min(c.a, 1.0));
}
