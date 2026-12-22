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
#include <cstdint>
#include <vector>

namespace rac::fur {

// How the hair looks (the model's units where a length is meant)
struct Look {
    float cell = 14.0f;     // between two hairs
    float lean = 0.75f;     // how far a hair lies along the skin (0 upright, 1 as far as it is long)
    float root = 0.84f;     // the colour's brightness at the skin and at the tip
    float tip = 1.12f;
    float vary = 0.15f;     // from one lock to the next
};

// orig: (none) — the shells for a hair `pixels` long on the screen: one a pixel, 0 when it is too short to be seen
inline int shell_count(float pixels, int most) {
    if (!(pixels >= 0.75f)) return 0;
    return std::clamp(static_cast<int>(std::ceil(pixels * 1.25f)), 4, std::max(most, 4));
}
// orig: (none) — how much of the fur is there when its hair is `pixels` long: it fades in from shell_count's shortest
inline float shell_fade(float pixels) { return std::clamp((pixels - 0.75f) / 0.75f, 0.0f, 1.0f); }

// A triangle's class by its longest hair (0..1 of the groom's longest): each class is drawn with the shells its own hair needs,
// so that the short hair of a face does not pay for the ears' tufts. A class holds the hairs up to length_class_top()
inline constexpr int kLengthClasses = 4;
inline constexpr float length_class_top(int c) { return c == 0 ? 0.12f : c == 1 ? 0.25f : c == 2 ? 0.5f : 1.0f; }
inline int length_class(float longest) {
    int c = 0;
    while (c + 1 < kLengthClasses && longest > length_class_top(c)) ++c;
    return c;
}

// orig: (none) — every shell to draw for a longest hair of `pixels`: draw(length class, height 0..1, fade), the classes' shells
// together in the order of their height - a see-through edge must not hide a lower shell of its neighbour's
template <class Draw>
void each_shell(float pixels, int most, Draw&& draw) {
    int shells[kLengthClasses], next[kLengthClasses];
    for (int c = 0; c < kLengthClasses; ++c) {
        shells[c] = shell_count(pixels * length_class_top(c), most);
        next[c] = 1;
    }
    for (;;) {
        int c = -1;
        float h = 2.0f;
        for (int i = 0; i < kLengthClasses; ++i)
            if (next[i] <= shells[i] && static_cast<float>(next[i]) < h * static_cast<float>(shells[i])) {
                h = static_cast<float>(next[i]) / static_cast<float>(shells[i]);
                c = i;
            }
        if (c < 0) return;
        ++next[c];
        draw(c, h, shell_fade(pixels * length_class_top(c)));
    }
}

// The hairs as a volume the shaders repeat over the bind pose, kVolume^3 RGBA8 texels (linear filter, repeat, no mips):
// r the distance to the nearest hair (1: a whole cell), g that hair's number, b white noise for the locks, a the next slice's b.
// A renderer without 3D textures gives it as an array of kVolume layers (repeat in the layer's plane) and defines FUR_ARRAY
inline constexpr int kVolume = 64, kVolumeCells = 16;
std::vector<uint8_t> hair_volume();

// Vertex: where a shell's vertex is. `n` and `flow` unit vectors in the space of the result, `len` the hair's length there,
// h 0..1 the shell's height
inline constexpr const char* kVertexGlsl = R"(
vec3 fur_offset(vec3 n, vec3 flow, float len, float h, float lean) {
    // (a hair bends as it rises: up at the root, along the skin at the tip; as long whatever the lean)
    float s = lean * h * h;
    return (n * (h * sqrt(max(1.0 - 0.6 * lean * lean, 0.1))) + flow * s) * len;
}
)";

// Fragment (FUR_ARRAY: the volume is a 2D array): `vol` hair_volume's texture, `p` the point in the bind pose, `flow` the way the hair lies there (bind pose, any
// length), `len` the hair's length at this point, `cell` the hairs' spacing, `h` the shell's height
inline constexpr const char* kFragmentGlsl = R"(
#ifdef FUR_ARRAY
#define FurVolume sampler2DArray
// (the two slices about q.z mixed by hand; the noise's second one is in the same texel)
float fur_noise(FurVolume vol, vec3 q) {
    float z = q.z * 64.0 - 0.5, k = floor(z);
    vec2 n = textureLod(vol, vec3(q.xy, mod(k, 64.0)), 0.0).ba;
    return mix(n.x, n.y, z - k);
}
vec2 fur_hair(FurVolume vol, vec3 q) {
    float z = q.z * 64.0 - 0.5, k = floor(z);
    return mix(textureLod(vol, vec3(q.xy, mod(k, 64.0)), 0.0).rg, textureLod(vol, vec3(q.xy, mod(k + 1.0, 64.0)), 0.0).rg, z - k);
}
#else
#define FurVolume sampler3D
float fur_noise(FurVolume vol, vec3 q) { return textureLod(vol, q, 0.0).b; }
vec2 fur_hair(FurVolume vol, vec3 q) { return textureLod(vol, q, 0.0).rg; }
#endif
// the locks: noise smeared along the hair, strokes about eight hairs long and two wide (0..1)
float fur_lock(FurVolume vol, vec3 q, vec3 dir) {
    float s = 0.0;
    for (int k = -2; k <= 2; ++k) s += fur_noise(vol, (q * 0.6 + dir * (float(k) * 1.1)) / 64.0);
    return clamp((s * 0.2 - 0.5) * 2.8 + 0.5, 0.0, 1.0);
}
// x: how much of the pixel is hair (0..1), y: the hair's own number (0..1)
vec2 fur_coverage(FurVolume vol, vec3 p, vec3 flow, float len, float cell, float h) {
    vec3 q = p / cell;
    float px = max(length(dFdx(q)), length(dFdy(q)));  // (the pixel's size in hairs; before any discard)
    if (len < 0.5) return vec2(0.0);
    // a lock's hairs reach the same height: strokes on the skin, points on the outline
    float fl = length(flow);
    float lock_ = fur_lock(vol, q, fl > 1e-4 ? flow / fl : vec3(0.0));
    float t = h / mix(0.35, 1.0, lock_);
    if (t >= 1.0) return vec2(0.0);
    vec2 hair = fur_hair(vol, q / 16.0);
    float radius = 0.62 * sqrt(max(1.0 - t / (0.7 + 0.3 * hair.y), 0.0));
    float dots = radius > 0.0 ? clamp((radius - hair.x) / clamp(px, 0.08, 1.0) + 0.5, 0.0, 1.0) : 0.0;
    float mean = 0.75 * (1.0 - min(t / 0.85, 1.0));    // hairs thinner than a pixel: their mean instead of a sparkle
    float fade = clamp(len / (0.6 * cell), 0.0, 1.0);  // where the fur ends, its length to none, it thins out
    float calm = clamp(0.6 + 0.2 * len / cell, 0.0, 1.0);  // short hair is smoother: its locks show less
    return vec2(fade * mix(dots, mean, smoothstep(0.7, 1.6, px)), 0.5 + (mix(hair.y, lock_, 0.7) - 0.5) * calm);
}
vec3 fur_tint(vec3 lit, float h, float id, vec4 look) {  // look: root, tip, vary
    return lit * mix(look.x, look.y, h) * (1.0 + (id - 0.5) * 2.0 * look.z);
}
)";

}  // namespace rac::fur
