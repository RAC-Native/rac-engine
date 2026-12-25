#include <rac/look/material_table.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rac::look {

namespace {
void set(float* v, float x, float y, float z, float w) { v[0] = x, v[1] = y, v[2] = z, v[3] = w; }
}  // namespace

bool surface_drawn(const Surface& s, const MatOptions& o) {
    if (s.type == MAT_EMISSIVE || (s.glow > 0.0f && s.type != MAT_LAVA && s.type != MAT_GRASS)) return true;  // (its glow alone, at least)
    if (s.type == MAT_GRASS) return o.grass != 0;
    return o.surface_detail != 0;
}

int surface_slot(const std::vector<Surface>& surfaces, int kind, int o_class, int tex, const MatOptions& o) {
    for (size_t i = std::min<size_t>(surfaces.size(), kMatSlots); i-- > 0;) {
        const Surface& s = surfaces[i];
        if (s.kind == kind && s.o_class == o_class && s.tex == tex && surface_drawn(s, o)) return static_cast<int>(i) + 1;
    }
    return 0;
}

SharedSlots share_slots(const std::vector<Surface>& surfaces) {
    SharedSlots out;
    out.slot.reserve(surfaces.size());
    for (const Surface& s : surfaces) {
        size_t i = 0;
        while (i < out.list.size() && !same_look(out.list[i], s)) ++i;
        if (i == out.list.size() && i < static_cast<size_t>(kMatSlots)) out.list.push_back(s);
        const bool has = i < out.list.size();
        out.slot.push_back(static_cast<std::uint8_t>(has ? i + 1 : 0));
        out.dropped += !has;
    }
    return out;
}

MatUse fill_material_table(const std::vector<Surface>& surfaces, const MatOptions& o, MatTable& out) {
    std::memset(&out, 0, sizeof out);
    MatUse use;
    out.emis[0][0] = o.glow ? 1.0f : 0.0f;
    const size_t n = std::min<size_t>(surfaces.size(), kMatSlots);
    for (size_t i = 0; i < n; ++i) {
        const Surface& s = surfaces[i];
        if (s.type == MAT_EMISSIVE) {
            set(out.emis[i + 1], s.strength, s.threshold, 0.0f, 0.0f);
            continue;
        }
        set(out.emis[i + 1], s.type == MAT_LAVA ? 0.0f : s.glow, s.glow_threshold, static_cast<float>(s.type), 0.0f);
        set(out.mat[i + 1], s.p[0], s.p[1], s.p[2], 0.0f);
        const bool px = s.type == MAT_METAL && o.pixel_light;  // (a metal's only: the menu can turn the line into another type)
        if (px && s.px_rough >= 0.0f) set(out.mat[i + 1], s.px_rough, s.px_strength, 1.0f + s.px_coat, 0.0f);  // (c 1: the smooth normal's metal; above, its coat)
        else if (px && s.hide_rough >= 0.0f) set(out.mat[i + 1], s.p[0], s.p[1], -s.hide_rough, s.hide_strength);  // (c below 0: leather)
        use.any = true;
        use.picture = use.picture || s.type == MAT_PUDDLE || s.type == MAT_WATER || s.type == MAT_LAVA || (s.type == MAT_METAL && s.p[0] < 0.45f);
        use.water = use.water || s.type == MAT_WATER;
    }
    set(out.emis[kMatPreviewSlot], 0.25f + 0.45f * static_cast<float>(0.5 + 0.5 * std::sin(o.seconds * 6.0)), 0.0f, 0.0f, 1.0f);
    set(out.mat[0], use.any ? static_cast<float>(o.surface_detail) : 0.0f, static_cast<float>(o.seconds), o.rain ? 1.0f : 0.0f, o.picture_ready ? 1.0f : 0.0f);
    set(out.mat[kMatPreviewSlot], 0.0f, 0.0f, static_cast<float>(o.grass), o.picture_this_frame ? 1.0f : 0.0f);
    return use;
}

void reflection_sky(const Sky& sky, float out[3]) {
    constexpr float kDefault[3] = {0.52f, 0.58f, 0.68f};
    for (int i = 0; i < 3; ++i) out[i] = sky.on ? sky.rgb[i] : kDefault[i];
}

}  // namespace rac::look
