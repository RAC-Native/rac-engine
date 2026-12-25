// rac/look/sun.h: the sun a PS2 level is lit with, from the game's light sets, and its turning as the player walks from a zone to another
// (docs/graphics.md, G4). RAC1's (its mrp_lighting.cpp: set_sun, game_sun, fit_cascades), the same operations in the same order. RAC2's
// sets are laid out as RAC1's.
//
// A light set is 16 floats: two directional lights, each a colour (rgb) with what of it reaches the faces turned away, and a direction,
// the way the light goes (so the sun is against it).
#pragma once

#include <rac/facade/scene.h>

#include <algorithm>
#include <cmath>

namespace rac::look {

inline constexpr int kLightSets = 16;
inline constexpr int kLightSetFloats = 16;

struct Sun {
    scene::Vec3 to{0.0f, 0.0f, 1.0f};  // toward it, unit
    float weight = 0;                   // its shadows': its share of its set's brightest light (a dim second light: weak shadows)
    bool ok = false;                    // false: no light of the set comes from above
    float key[4] = {};                  // its colour as the set holds it, and how much of it reaches the faces turned away (0 .. 1)
};

namespace detail {
inline float dot3(const scene::Vec3& a, const scene::Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline scene::Vec3 unit(const scene::Vec3& v) {
    const float k = 1.0f / std::sqrt(dot3(v, v));
    return {v.x * k, v.y * k, v.z * k};
}
inline scene::Vec3 lerp3(const scene::Vec3& a, const scene::Vec3& b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }
}  // namespace detail

// A set's sun: the brightest of its two lights that comes from above, at least 11 degrees up (`up`: the world's axis that is up is z)
inline Sun set_sun(const float* set) {
    Sun r;
    float lum[2], best = 0.0f;
    scene::Vec3 dir[2];
    for (int l = 0; l < 2; ++l) {
        const float *c = set + 8 * l, *d = c + 4;
        lum[l] = std::max({c[0], c[1], c[2], 0.0f});
        dir[l] = {-d[0], -d[1], -d[2]};
        best = std::max(best, lum[l]);
    }
    int pick = -1;
    for (int l = 0; l < 2; ++l) {
        const float n = std::sqrt(detail::dot3(dir[l], dir[l]));
        if (!(n > 1e-3f) || dir[l].z < 0.2f * n || !(lum[l] > 0.0f)) continue;
        if (pick < 0 || lum[l] > lum[pick]) pick = l;
    }
    if (pick < 0 || !(best > 0.0f)) return r;
    r.to = detail::unit(dir[pick]);
    r.weight = lum[pick] / best;
    r.ok = true;
    const float* c = set + 8 * pick;
    for (int i = 0; i < 3; ++i) r.key[i] = std::max(c[i], 0.0f);
    r.key[3] = std::clamp(c[3], 0.0f, 1.0f);
    return r;
}

// The level's sun for whom sets `a` and `b` light, `blend` of the way from a to b (a moby's +0x38, +0x39 and +0x3a / 256; the hero's).
// It stands where set 0, the level's outdoors, has it: the zones' sets say how strong it is, not where (`turn`: where too).
// `sets`: kLightSets of kLightSetFloats. No sun: weight 0
inline Sun level_sun(const float* sets, unsigned a, unsigned b, float blend, bool turn = false) {
    if (a >= kLightSets) a = 0;  // (none: the level's own)
    if (b >= kLightSets) b = a;
    if (a == kLightSets - 1) a = b = 0;
    const Sun s0 = set_sun(sets), sa = set_sun(sets + kLightSetFloats * a), sb = set_sun(sets + kLightSetFloats * b);
    Sun r;
    r.ok = true;
    if (!turn && s0.ok) {
        const float wa = sa.ok ? sa.weight : 0.0f, wb = sb.ok ? sb.weight : 0.0f;
        r = s0;
        r.weight = wa + (wb - wa) * blend;
        return r;
    }
    if (sa.ok && sb.ok) {
        r.weight = sa.weight + (sb.weight - sa.weight) * blend;
        for (int i = 0; i < 4; ++i) r.key[i] = sa.key[i] + (sb.key[i] - sa.key[i]) * blend;
        r.to = detail::unit(detail::lerp3(sa.to, sb.to, blend));
        return r;
    }
    if (sa.ok || sb.ok) {
        r = sa.ok ? sa : sb;
        r.weight = r.weight * (sa.ok ? 1.0f - blend : blend);
        return r;
    }
    r.to = detail::unit({0.4f, -0.85f, 0.35f});
    r.weight = 0.0f;
    r.ok = false;
    return r;
}

// The sun as it is drawn: another zone's comes in a little a frame (a sixtieth of a second each)
struct SunEase {
    scene::Vec3 to{0.0f, 0.0f, 1.0f};  // turned at most a degree a frame; at once while its shadows cannot be seen
    float weight = 0;                   // a thirtieth a frame
    float key[4] = {};                  // a tenth of the way a frame
    scene::Vec3 key_to{0.0f, 0.0f, 1.0f};

    // `key_dir`: toward the key light as the game lights with it (the sun's own way, unless the game moved its sun)
    void set(const Sun& t, const scene::Vec3& key_dir) {
        to = t.to, weight = t.weight, key_to = key_dir;
        std::copy(t.key, t.key + 4, key);
    }
    void step(const Sun& t, const scene::Vec3& key_dir) {
        for (int i = 0; i < 4; ++i) key[i] += (t.key[i] - key[i]) * 0.1f;
        const scene::Vec3 kd = detail::lerp3(key_to, key_dir, 0.1f);
        if (detail::dot3(kd, kd) > 1e-6f) key_to = detail::unit(kd);
        weight += std::clamp(t.weight - weight, -1.0f / 30.0f, 1.0f / 30.0f);
        if (weight <= 0.02f) {
            to = t.to;
            return;
        }
        constexpr float kStep = 0.01745329251994329576923690768489f;
        const float c = std::clamp(detail::dot3(to, t.to), -1.0f, 1.0f), ang = std::acos(c);
        if (ang <= kStep) {
            to = t.to;
            return;
        }
        const float s = std::sin(ang), a = std::sin(ang - kStep), b = std::sin(kStep);
        to = detail::unit({to.x * a / s + t.to.x * b / s, to.y * a / s + t.to.y * b / s, to.z * a / s + t.to.z * b / s});
    }
};

}  // namespace rac::look
