#version 450
#ifdef LIT
#extension GL_GOOGLE_include_directive : require
#include "light.glsl"
#include "sun.glsl"
#include "points.glsl"
#include "material.glsl"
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
layout(location = 1) noperspective in vec4 colour_;
layout(location = 2) noperspective in float clear_;
#ifdef OBJECT
// Objects still use the perspective fallback when a vertex is behind the eye.
layout(location = 3) in vec4 colour_there;
layout(location = 4) in vec2 past;
#endif
layout(location = 0) out vec4 pixel;
#ifdef LIT
#ifdef OBJECT
layout(location = 5) in vec3 from_eye;
#else
layout(location = 3) in vec3 from_eye;
#endif
layout(std430, binding = 6) readonly buffer Glows { Glow glows[]; };

#ifdef OBJECT
layout(location = 6) noperspective in vec3 unkeyed;  // the colour without its key light
#endif

vec3 share(vec3 n, vec3 to) {
    float d = dot(n, to);
    return light.key_colour.rgb * max(d, light.key.w * d);
}
vec3 face = vec3(0.0);  // towards the eye; none: a triangle seen on its edge
float seen = 1.0;       // the sun, 0 .. 1
vec3 lit(vec3 c) {
    vec3 n = cross(dFdx(from_eye), dFdy(from_eye));
    float len = length(n);
    if (!(len > 0.0)) return c;  // (a triangle seen on its edge)
    n /= dot(n, from_eye) > 0.0 ? -len : len;  // (whatever its winding)
    face = n;
    vec3 at = light.eye.xyz + from_eye;
    if (light.sun.w != 0.0) {
#ifdef OBJECT
        seen = sun_seen(at, n);
        c = mix(unkeyed, c, 1.0 - (1.0 - seen) * light.key_colour.w * light.sun.w);
#else
        if (dot(n, light.sun.xyz) > 0.0) seen = sun_seen(at, n);
        c = max(c + light.sun.w * (share(n, light.sun.xyz) * (1.0 - (1.0 - seen) * light.key_colour.w) - share(n, light.key.xyz)), 0.0);
#endif
    }
    return light.texel.w == 0.0 ? c : c + points_light(from_eye, n);
}
// What shines by itself: no darker than the level's own colours make it (`own`)
vec3 glowing(vec3 c, vec3 own, vec3 t, vec2 g) {
    if (g.x <= 0.0) return c;
    float much = g.y > 0.0 ? smoothstep(g.y - 0.04, g.y + 0.04, max(t.r, max(t.g, t.b))) : 1.0;
    return mix(c, max(c, own * g.x), much);
}
#endif

void main() {
#if defined(OBJECT) && !defined(LIT)
    vec4 colour = past.x > 0.0 ? colour_there : colour_;
#else
    vec4 colour = colour_;
#endif
#ifdef OBJECT
    float left = past.x > 0.0 ? past.y : clear_;
#else
    float left = clear_;
#endif
#ifdef LIT
    float which = glow.x + floor(uvl.z + 0.5);
    Glow g = Glow(vec2(0.0), 0u, 0.0, 0.0, 0.0);
    if (which < glow.y) g = glows[uint(which)];
    vec4 t = texture(tex, vec3(flowing(uvl.xy, light.eye.xyz + from_eye, g), uvl.z));
    vec3 l = lit(colour.rgb);
    vec4 c = t * vec4(l, colour.a);
    vec3 own = t.rgb * colour.rgb;
    if (g.material != 0u && face != vec3(0.0)) c.rgb = made_of(g, c.rgb, own, t.rgb, l, from_eye, face, seen);
    c.rgb = glowing(c.rgb, own, t.rgb, g.shine);
#else
    vec4 t = texture(tex, uvl);
    vec4 c = t * colour;
#endif
#ifdef CUTOUT
    if (c.a < fog_colour.w) discard;
#elif defined(FRINGE)
    if (c.a >= fog_colour.w || c.a <= 0.0) discard;
#endif
    pixel = vec4(mix(fog_colour.rgb, min(c.rgb, 1.0), left), min(c.a, 1.0));
#if !defined(CUTOUT) && !defined(FRINGE)
    if (fog_colour.w < 0.0) pixel = vec4(pixel.rgb * (fog_colour.w == -16.0 ? pixel.a : -fog_colour.w), 0.0);  // (Surface::Add)
#endif
}
