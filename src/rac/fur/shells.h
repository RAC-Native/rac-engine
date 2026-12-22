// The fur's shells (docs/fur.md): the furred triangles drawn again a few times, each time a little farther out along the
// hair, keeping only the dots where a hair passes. The hairs are cells in the bind pose, so they stay where they are on the
// skin whatever the pose, and no seam of the UV map shows. On the outline the shells are seen from the side: that is the
// fringe, with no fins needed while two shells are less than about a pixel apart (shell_count).
//
// The GLSL goes into the game's own shaders after their #version line; both functions are plain GLSL 4.5, the same text for
// OpenGL and Vulkan. The game keeps its lighting: fur_coverage says how much of the pixel is hair, fur_tint shades it.
#pragma once

#include <algorithm>
#include <cmath>

namespace rac::fur {

// How the hair looks (the model's units where a length is meant)
struct Look {
    float cell = 14.0f;     // between two hairs
    float lean = 0.75f;     // how far a hair lies along the skin (0 upright, 1 as far as it is long)
    float root = 0.88f;     // the colour's brightness at the skin and at the tip
    float tip = 1.10f;
    float vary = 0.08f;     // from one lock to the next
};

// orig: (none) — the shells for a hair `pixels` long on the screen: one a pixel, 0 when it is too short to be seen
inline int shell_count(float pixels, int most) {
    if (!(pixels >= 0.75f)) return 0;
    return std::clamp(static_cast<int>(std::ceil(pixels * 1.15f)), 4, std::max(most, 4));
}

// Vertex: where a shell's vertex is. `n` and `flow` unit vectors in the space of the result, `len` the hair's length there,
// h 0..1 the shell's height
inline constexpr const char* kVertexGlsl = R"(
vec3 fur_offset(vec3 n, vec3 flow, float len, float h, float lean) {
    // (a hair bends as it rises: up at the root, along the skin at the tip; as long whatever the lean)
    float s = lean * h * h;
    return (n * (h * sqrt(max(1.0 - 0.6 * lean * lean, 0.1))) + flow * s) * len;
}
)";

// Fragment: `p` the point in the bind pose, `nb` the bind pose's normal (the hairs' axis), `flow` the way the hair lies there
// (bind pose, any length), `len` the hair's length at this point, `cell` the hairs' spacing, `h` the shell's height
inline constexpr const char* kFragmentGlsl = R"(
uint fur_hash(uvec3 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return v.x ^ v.z;
}
vec4 fur_rand(ivec3 c) {
    uint a = fur_hash(uvec3(c + 32768));
    uint b = a * 747796405u + 2891336453u;
    b = (b >> 16u) ^ b;
    return vec4(float(a & 0xffffu), float(a >> 16u), float(b & 0xffffu), float(b >> 16u)) / 65535.0;
}
float fur_noise(vec3 p) {
    ivec3 i = ivec3(floor(p));
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float r[8];
    for (int k = 0; k < 8; ++k) r[k] = fur_rand(i + ivec3(k & 1, (k >> 1) & 1, k >> 2)).x;
    vec4 x = mix(vec4(r[0], r[2], r[4], r[6]), vec4(r[1], r[3], r[5], r[7]), f.x);
    vec2 y = mix(x.xz, x.yw, f.y);
    return mix(y.x, y.y, f.z);
}
// the locks: noise smeared along the hair, strokes about eight hairs long and two wide (0..1)
float fur_lock(vec3 q, vec3 dir) {
    float s = 0.0;
    for (int k = -2; k <= 2; ++k) s += fur_noise(q * 0.6 + dir * (float(k) * 1.1));
    return clamp((s * 0.2 - 0.5) * 2.8 + 0.5, 0.0, 1.0);
}
// x: how much of the pixel is hair (0..1), y: the hair's own number (0..1)
vec2 fur_coverage(vec3 p, vec3 nb, vec3 flow, float len, float cell, float h) {
    vec3 q = p / cell;
    float px = max(length(dFdx(q)), length(dFdy(q)));  // (the pixel's size in hairs; before any discard)
    if (len < 0.5) return vec2(0.0);
    // a lock's hairs reach the same height: strokes on the skin, points on the outline
    float fl = length(flow);
    float lock_ = fur_lock(q, fl > 1e-4 ? flow / fl : vec3(0.0));
    float top = mix(0.35, 1.0, lock_);
    float t = h / top;
    if (t >= 1.0) return vec2(0.0);
    ivec3 base = ivec3(floor(q - 0.5));
    float best = 1e9, id = 0.0, high = 1.0;
    for (int k = 0; k < 8; ++k) {
        ivec3 c = base + ivec3(k & 1, (k >> 1) & 1, k >> 2);
        vec4 r = fur_rand(c);
        vec3 d = q - (vec3(c) + 0.5 + (r.xyz - 0.5) * 0.7);
        d -= nb * dot(d, nb);  // (a hair is a line along the normal: a dot on every shell)
        float l = dot(d, d);
        if (l < best) { best = l; id = r.w; high = 0.7 + 0.3 * r.x; }
    }
    t /= high;
    if (t >= 1.0) return vec2(0.0);
    float radius = 0.52 * sqrt(1.0 - t);
    float w = clamp(px, 0.08, 1.0);
    float dots = clamp((radius - sqrt(best)) / w + 0.5, 0.0, 1.0);
    // hairs thinner than a pixel: their mean instead of a sparkle; where the fur ends (its length to none) it thins out
    return vec2(clamp(len / (0.6 * cell), 0.0, 1.0) * mix(dots, clamp(1.6 * radius * radius * 1.6, 0.0, 1.0), smoothstep(0.7, 1.6, px)), mix(id, lock_, 0.7));
}
vec3 fur_tint(vec3 lit, float h, float id, vec4 look) {  // look: root, tip, vary
    return lit * mix(look.x, look.y, h) * (1.0 + (id - 0.5) * 2.0 * look.z);
}
)";

}  // namespace rac::fur
