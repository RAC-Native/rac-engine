// rac/look/cascades.h: the sun's shadow maps fitted to a view (docs/graphics.md, G4): three slices of it, near to far, each in a box of the
// world seen from the sun. RAC1's (its mrp_lighting.cpp, fit_cascades), the same operations in the same order.
//
//   A slice's box is round its bounding sphere, whose size does not change as the camera turns, and its middle goes by whole texels: the
//   shadows' edges do not swim.
//   With `keep`, a box is kept (its map too, as far as nothing in it moved) while the slice's sphere stays inside it: it is then
//   kCascadeGrow times as wide.
#pragma once

#include <rac/look/sun.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace rac::look {

inline constexpr int kCascades = 3;
inline constexpr float kCascadeSplits[kCascades] = {18.0f, 60.0f, 220.0f};  // where each slice ends, world units from the eye
inline constexpr float kCascadeOverlap = 0.9f;    // the next begins at this much of it (the band where one turns into the other)
inline constexpr float kCascadeGrow = 1.25f;
inline constexpr float kCascadeTexelMin = 0.018f; // what is lit is moved off its own shadow by a texel, but never less (units)
// What the shaders read of a cascade's side (rac/look/shadow_glsl.h): not its last kCascadeMargin, and over kCascadeBand it turns into the next
inline constexpr float kCascadeMargin = 0.02f, kCascadeBand = 0.08f;

// Column by column, as GLSL's mat4
struct Mat4 {
    float m[16] = {};
};

struct Cascade {
    Mat4 clip;            // the world to the map's clip space: x, y -1 .. 1, z -1 toward the sun .. 1
    Mat4 to_map;          // the same 0 .. 1 all three, before `part`
    scene::Vec3 middle;   // the box's, in the sun's frame (CascadeFit::frame)
    float side = 1;       // half its width, units
    float back = 0;       // how far toward the sun from its middle what casts is looked for
    float texel = 0;      // what is lit is moved by (kCascadeTexelMin)
    float part = 1;       // how much of the layer's side the map fills, from 0, 0
    int texels = 0;       // a side of it
    bool fresh = true;    // its box is another than the last frame's: its map is to be drawn again
};

struct CascadeView {
    // the view: its axes in the world (`ahead` where it looks), the half picture's tangents
    scene::Vec3 eye, right{1, 0, 0}, up{0, 1, 0}, ahead{0, 0, 1};
    float tan_x = 1, tan_y = 0.75f;
};

struct CascadeOptions {
    int texels = 2048;          // the layers' side
    bool far_half = false;      // the second and third at half of it (RAC1's High: 4096 for the near one alone)
    bool keep = true;           // boxes kept between frames
    float reach = 400.0f;       // from the eye toward the sun, how far what casts is looked for
    float texel_min = kCascadeTexelMin;
    const float* splits = kCascadeSplits;
};

class CascadeFit {
public:
    Cascade at[kCascades];
    Mat4 frame;            // the world turned to the sun's frame: z toward it
    bool leaving = false;  // a kept box may be left within a few frames

    // The boxes of the last frame are no more (another level, another sun, what they hold changed)
    void forget() {
        for (Kept& k : kept_) k.valid = false;
    }
    void forget(int k) { kept_[k].valid = false; }
    // Cascade k's map is not whole: its box is not kept, the next frame draws it again
    void unfinished(int k) { kept_[k].unfinished = true; }

    // `sun`: toward it, unit
    void fit(const CascadeView& v, const scene::Vec3& sun, const CascadeOptions& o) {
        if (sun.x != sun_.x || sun.y != sun_.y || sun.z != sun_.z || o.texels != texels_ || !o.keep) forget();
        sun_ = sun, texels_ = o.texels;
        const bool level = std::fabs(sun.z) > 0.95f;  // (nearly overhead: another axis is the map's up)
        frame = turned(sun, level ? scene::Vec3{1.0f, 0.0f, 0.0f} : scene::Vec3{0.0f, 0.0f, 1.0f});
        leaving = !o.keep;
        float near_d = 0.1f;
        for (int k = 0; k < kCascades; ++k) {
            const float far_d = o.splits[k];
            scene::Vec3 c{0.0f, 0.0f, 0.0f}, pts[8];
            int n = 0;
            for (const float d : {near_d, far_d})
                for (int sy = -1; sy <= 1; sy += 2)
                    for (int sx = -1; sx <= 1; sx += 2) {
                        const float x = static_cast<float>(sx) * d * v.tan_x, y = static_cast<float>(sy) * d * v.tan_y;
                        const auto along = [&](float r, float u, float a, float e) { return (r * x + u * y) + (a * d + e); };
                        pts[n] = {along(v.right.x, v.up.x, v.ahead.x, v.eye.x), along(v.right.y, v.up.y, v.ahead.y, v.eye.y),
                                  along(v.right.z, v.up.z, v.ahead.z, v.eye.z)};
                        c = {c.x + pts[n].x, c.y + pts[n].y, c.z + pts[n].z};
                        ++n;
                    }
            c = {c.x / 8.0f, c.y / 8.0f, c.z / 8.0f};
            float r = 0.0f;
            for (const scene::Vec3& p : pts) r = std::max(r, length({p.x - c.x, p.y - c.y, p.z - c.z}));
            r = std::ceil(r * 1.05f);  // (whole units: the box's size does not change as the camera turns)
            const int texels = o.far_half && k > 0 ? o.texels / 2 : o.texels;
            const scene::Vec3 here = turn(frame, c);
            float side = r, back = 0.0f;
            scene::Vec3 middle = here;
            Kept& was = kept_[k];
            Cascade& out = at[k];
            out.fresh = true;
            if (o.keep) {
                side = std::ceil(r * kCascadeGrow);
                const float slack = side - (length({here.x - was.middle.x, here.y - was.middle.y, here.z - was.middle.z}) + r);
                if (was.valid && was.texels == texels && was.side == side && slack >= 0.0f && !was.unfinished) {
                    out.fresh = false;
                    middle = was.middle, back = was.back;
                }
                const float speed = was.valid ? length({here.x - was.here.x, here.y - was.here.y, here.z - was.here.z}) : side;
                was.here = here;
                leaving = leaving || !was.valid || was.unfinished || slack < 4.0f * speed + 0.02f * side;
            }
            const float texel = 2.0f * side / static_cast<float>(texels);
            if (out.fresh) {
                // (what casts: as far as `reach` from the eye toward the sun, wherever the camera goes while the box is kept)
                back = side + o.reach + length({c.x - v.eye.x, c.y - v.eye.y, c.z - v.eye.z}) + (o.keep ? side : 0.0f);
                middle.x = std::floor(middle.x / texel) * texel;
                middle.y = std::floor(middle.y / texel) * texel;
                was = {true, false, middle, here, side, back, texels};
            }
            out.middle = middle, out.side = side, out.back = back, out.texels = texels;
            out.part = static_cast<float>(texels) / static_cast<float>(o.texels);
            out.texel = std::max(texel, o.texel_min);
            matrices(out);
            near_d = far_d * kCascadeOverlap;
        }
    }
    // Whether a sphere can hide the sun from something in cascade k's box: in it, or between it and the sun
    bool casts(int k, const scene::Sphere& s) const {
        const Cascade& c = at[k];
        const scene::Vec3 p = turn(frame, s.centre);
        return std::fabs(p.x - c.middle.x) <= c.side + s.radius && std::fabs(p.y - c.middle.y) <= c.side + s.radius &&
               p.z - s.radius <= c.middle.z + c.back && p.z + s.radius >= c.middle.z - c.side;
    }

private:
    struct Kept {
        bool valid = false, unfinished = false;
        scene::Vec3 middle, here;
        float side = 0, back = 0;
        int texels = 0;
    } kept_[kCascades];
    scene::Vec3 sun_{0, 0, 0};
    int texels_ = 0;

    static float length(const scene::Vec3& v) { return std::sqrt(detail::dot3(v, v)); }
    // looking from the sun: the third axis toward it
    static Mat4 turned(const scene::Vec3& sun, const scene::Vec3& up) {
        const scene::Vec3 f = detail::unit({-sun.x, -sun.y, -sun.z});
        const auto cross = [](const scene::Vec3& a, const scene::Vec3& b) {
            return scene::Vec3{a.y * b.z - b.y * a.z, a.z * b.x - b.z * a.x, a.x * b.y - b.x * a.y};
        };
        const scene::Vec3 s = detail::unit(cross(f, up)), u = cross(s, f);
        return {{s.x, u.x, -f.x, 0, s.y, u.y, -f.y, 0, s.z, u.z, -f.z, 0, 0, 0, 0, 1}};
    }
    static scene::Vec3 turn(const Mat4& f, const scene::Vec3& p) {
        const auto row = [&](int r) { return (f.m[r] * p.x + f.m[4 + r] * p.y) + f.m[8 + r] * p.z; };
        return {row(0), row(1), row(2)};
    }
    void matrices(Cascade& c) const {
        // (z: from middle + back, toward the sun, to middle - side)
        const float sx = 1.0f / c.side, sz = -2.0f / (c.side + c.back), tz = -(c.side - c.back) / (c.side + c.back);
        for (int i = 0; i < 4; ++i) {
            const float w = i == 3 ? 1.0f : 0.0f;
            const float x = i == 3 ? -c.middle.x : frame.m[4 * i], y = i == 3 ? -c.middle.y : frame.m[4 * i + 1], z = i == 3 ? -c.middle.z : frame.m[4 * i + 2];
            float* m = c.clip.m + 4 * i;
            m[0] = x * sx, m[1] = y * sx, m[2] = z * sz + w * tz, m[3] = w;
            float* t = c.to_map.m + 4 * i;
            for (int r = 0; r < 3; ++r) t[r] = 0.5f * m[r] + 0.5f * w;
            t[3] = w;
        }
    }
};

// A cascade as the box its casters are looked for in and drawn with (rac/scene/cast.h)
inline scene::CastView cast_view(const Cascade& c) {
    // (the rows of its matrix: the sun's axes over the half side, over the depth of the box; its third, toward the sun, goes down)
    const float* m = c.clip.m;
    const float deep = -0.5f * (c.side + c.back);
    scene::CastView v;
    v.right = {m[0] * c.side, m[4] * c.side, m[8] * c.side};
    v.up = {m[1] * c.side, m[5] * c.side, m[9] * c.side};
    v.to_sun = {m[2] * deep, m[6] * deep, m[10] * deep};
    const auto at = [&](float r, float u, float s) { return r * c.middle.x + u * c.middle.y + s * c.middle.z; };
    v.at = {at(v.right.x, v.up.x, v.to_sun.x), at(v.right.y, v.up.y, v.to_sun.y), at(v.right.z, v.up.z, v.to_sun.z)};
    v.side = c.side, v.towards = c.back, v.away = c.side;
    v.rows_up = true;
    return v;
}

}  // namespace rac::look
