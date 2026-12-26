#pragma once
// tests/look/rac1_reference.h: the light files' reader and writer as rac1-native-game has them (src/game/render/mrp_lighting.cpp
// at 7b23b160), copied without a change but for what surrounds them (the game's memory, the environment, the log):
// what rac::look is compared with.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>
#include <cstdlib>
namespace ref {
struct UserLight {
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float col[3] = {1.0f, 0.8f, 0.55f};
    float intensity = 1.0f;  // the colour's scale
    float radius = 8.0f;     // units
    float flicker = 0.0f;    // 0 steady .. 1 a flame's
    bool on = true;
};
struct ClassLight {
    bool moby = false;
    bool shrub = false;  // (a shrub class: its instances as a tie's)
    int o_class = 0;
    float off[3] = {0.0f, 0.0f, 0.0f};
    float col[3] = {0.85f, 0.92f, 1.0f};
    float intensity = 1.0f, radius = 8.0f, flicker = 0.0f;
    float down = 0.0f;  // (the share of the light aimed straight down, as a ceiling fixture's: 0 every way alike, 1 a downward Lambert lobe)
    bool on = true;
    // a moby's: "joint <n>" - the offset in that joint's frame as the frame's pose moves it (its animated part: a flying Buzzer's body),
    // -1 the moby's own position and rotation
    int joint = -1;
    // "aim <dx dy dz> <cone>": the light shines only into a cone around that direction (in the moby's, the joint's or the tie's frame,
    // as the offset), `cone` its half angle in degrees (0: no aim - every way, as before); the edge softened over its inner 40 %
    float aim[3] = {1.0f, 0.0f, 0.0f};
    float cone = 0.0f;
    // (every level's: a line of data/lights/classes.txt, not of the level's file - mrp_user_lights_save writes it there; gidx its
    // place in that file's list, -1 one made global since the files were read)
    bool global = false;
    int gidx = -1;
};
enum ParticleKind : int { kPartDust, kPartAsh, kPartEmbers, kPartFireflies, kPartMotes, kPartRain, kPartSnow, kPartKinds };
struct ParticleSpec {
    int kind = kPartDust;
    float density = 1.0f;
    bool has_col = false;
    float col[3] = {1.0f, 1.0f, 1.0f};
    float wind[2] = {0.0f, 0.0f};
    float gust = 0.0f;       // (the wind's gusts: 0 none)
    bool src_lava = false;   // ("source lava": rising from the level's lava)
    float rise = 0.0f;       // ("rise <r>": from the lava, the rise in units a second; 0 the kind's)
    bool has_box = false;
    float lo[3] = {0.0f, 0.0f, 0.0f}, hi[3] = {0.0f, 0.0f, 0.0f};
    bool keep = false;  // (rain / snow: the game's own drawn too)
    bool on = true;     // (the debug menu: off - not drawn, not written)
    std::string text;   // (the line as read: written back when nothing changed)
    bool same_as(const ParticleSpec& o) const;
};
struct SunInterior {
    float lo[3] = {0.0f, 0.0f, 0.0f}, hi[3] = {0.0f, 0.0f, 0.0f};
};
enum MatType : int { MAT_EMISSIVE = 0, MAT_METAL, MAT_WET, MAT_PUDDLE, MAT_LAVA, MAT_WATER, MAT_MUD, MAT_QUICKSAND, MAT_GRASS, MAT_COUNT };
struct EmissiveSurface {
    int kind = 1;  // 0 tfrag, 1 tie, 2 shrub, 3 moby, 4 surface (VU1 program 7's)
    int o_class = 0;
    int tex = 0;
    float strength = 1.0f;   // the original's colour x this (0..4)
    float threshold = 0.0f;  // the texels' brightest channel from which they glow (0..1; 0: the whole texture)
    int type = MAT_EMISSIVE;
    float p[3] = {0.0f, 0.0f, 0.0f};  // a material's parameters (as in its line; MatParam names them)
    float glow = 0.0f, glow_threshold = 0.0f;  // a material's glow: as an emissive line's strength and threshold (0: none)
    float px_rough = -1.0f, px_strength = 0.0f, px_coat = 0.0f;  // "pixel <roughness> <strength> [coat]": with Per-Pixel Lighting (-1: none)
    bool global = false;  // (a moby's line of data/lights/classes.txt, every level's: as ClassLight::global)
    int gidx = -1;
};
struct MatParam {
    const char* name;
    float def, lo, hi;
};
struct NearestScope {};
struct SunFile { bool on = false; float az = 0.0f, el = 45.0f; } g_sun_file;
bool g_sun_rays_off = false, g_sun_snap = false;
float g_sun_rays_strength = 1.0f;
int g_user_light_selected = -1;
std::vector<SunInterior> g_interiors;
std::vector<int> g_interior_sets;
std::string g_level_file, g_classes_file;
std::vector<int> g_on_level;
std::string user_path(int) { return g_level_file; }
std::string classes_path() { return g_classes_file; }
std::vector<int> level_moby_classes() { return g_on_level; }
void mrp_user_emissive_changed() {}
bool ParticleSpec::same_as(const ParticleSpec& o) const {
    auto eq3 = [](const float* a, const float* b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; };
    return kind == o.kind && density == o.density && has_col == o.has_col && (!has_col || eq3(col, o.col)) && wind[0] == o.wind[0] && wind[1] == o.wind[1] &&
           gust == o.gust && src_lava == o.src_lava && rise == o.rise && has_box == o.has_box && (!has_box || (eq3(lo, o.lo) && eq3(hi, o.hi))) && keep == o.keep;
}
const char* mrp_emissive_kind_name(int kind) {
    static const char* names[5] = {"tfrag", "tie", "shrub", "moby", "surface"};
    return kind >= 0 && kind < 5 ? names[kind] : "?";
}
constexpr const char* kMatNames[MAT_COUNT] = {"emissive", "metal", "wet", "puddle", "lava", "water", "mud", "quicksand", "grass"};
// per type its parameters a, b, c: name, default, range (lava's c is the emissive threshold: the texels that glow)
constexpr MatParam kMatParams[MAT_COUNT][3] = {
    {{"strength", 1.0f, 0.0f, 4.0f}, {"threshold", 0.0f, 0.0f, 1.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"roughness", 0.35f, 0.03f, 1.0f}, {"strength", 1.0f, 0.0f, 2.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"wetness", 0.6f, 0.0f, 1.0f}, {"roughness", 0.45f, 0.05f, 1.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"coverage", 0.4f, 0.0f, 1.0f}, {"scale", 0.3f, 0.02f, 4.0f}, {"wetness", 0.6f, 0.0f, 1.0f}},
    {{"strength", 1.3f, 0.0f, 4.0f}, {"pulse", 0.15f, 0.0f, 1.0f}, {"threshold", 0.0f, 0.0f, 1.0f}},
    {{"strength", 1.0f, 0.0f, 2.0f}, {"ripples", 1.0f, 0.0f, 3.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"wetness", 0.5f, 0.0f, 1.0f}, {"drift", 1.0f, 0.0f, 3.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"drift", 1.0f, 0.0f, 3.0f}, {"gloss", 0.3f, 0.0f, 1.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    // (Options > Graphics > Grass: the blades' height in units, how many a unit across, how much the wind and Ratchet bend them)
    {{"height", 0.05f, 0.01f, 0.3f}, {"density", 18.0f, 2.0f, 40.0f}, {"bend", 0.6f, 0.0f, 2.0f}},
};
const char* mrp_material_name(int type) { return type >= 0 && type < MAT_COUNT ? kMatNames[type] : "?"; }
// orig: (host) see mrp_lighting.h
int mrp_material_type(const char* name) {
    for (int i = 0; i < MAT_COUNT; ++i)
        if (std::strcmp(name, kMatNames[i]) == 0) return i;
    return -1;
}
// orig: (host) see mrp_lighting.h
const MatParam* mrp_material_params(int type) { return kMatParams[std::clamp(type, 0, MAT_COUNT - 1)]; }
std::vector<UserLight> g_user;
std::vector<int> g_user_noauto;  // the tie classes whose automatic emitters are off
std::vector<ClassLight> g_class_lights;  // the lights per object class ("emit")
std::vector<EmissiveSurface> g_emissive_list;  // the emissive surfaces and the materials ("emissive", "material")
bool g_rain = false;                           // ("rain on": the puddles' and the water's rain ripples)
bool g_sky_file = false;                       // ("sky r g b": the reflections' sky colour; else kSkyDefault)
float g_sky[3] = {0.0f, 0.0f, 0.0f};
std::vector<ParticleSpec> g_particles, g_particles_read;  // the ambient particles ("particles"): now, and as the file was read
// the file's lines in their order, as the editor's Save writes them back: a comment (or a line not understood) by its text, an
// entry by its kind ('s' sun, 'r' sun_rays, 'w' sun_rays_strength, 'S' interior_set, 'e' emit, 'm' emissive / material, 'R' rain, 'k' sky, 'i' interior, 'o' noauto,
// 'l' light, 'p' particles) - the next of
// that kind's current list written in its place, the ones added since after the last line
struct FileLine {
    char kind = '#';
    std::string text;
};
std::vector<FileLine> g_user_layout;
int g_user_level = -1;
std::string g_user_path;
constexpr const char* kParticleKindNames[kPartKinds] = {"dust", "ash", "embers", "fireflies", "motes", "rain", "snow"};
// orig: (host) a "particles <kind> <density> [r g b] [wind <x> <y>] [gust <g>] [box x0 y0 z0 x1 y1 z1] [source lava] [rise <r>] [keep]" line
// read (false: not one)
bool particles_parse(const char* line, ParticleSpec& p) {
    char kind[16] = {};
    int at = 0;
    if (std::sscanf(line, "particles %15s %f%n", kind, &p.density, &at) != 2) return false;
    p.kind = -1;
    for (int k = 0; k < kPartKinds; ++k)
        if (std::strcmp(kind, kParticleKindNames[k]) == 0) p.kind = k;
    if (p.kind < 0) return false;
    p.density = std::clamp(p.density, 0.0f, 4.0f);
    const char* q = line + at;
    int n = 0;
    float c[3];
    if (std::sscanf(q, " %f %f %f%n", &c[0], &c[1], &c[2], &n) == 3) {
        p.has_col = true;
        for (int i = 0; i < 3; ++i) p.col[i] = c[i];
        q += n;
    }
    char word[16];
    while (std::sscanf(q, " %15s%n", word, &n) == 1) {
        q += n;
        if (std::strcmp(word, "wind") == 0 && std::sscanf(q, " %f %f%n", &p.wind[0], &p.wind[1], &n) == 2) {
            q += n;
        } else if (std::strcmp(word, "box") == 0 && std::sscanf(q, " %f %f %f %f %f %f%n", &p.lo[0], &p.lo[1], &p.lo[2], &p.hi[0], &p.hi[1], &p.hi[2], &n) == 6) {
            q += n;
            p.has_box = true;
            for (int i = 0; i < 3; ++i)
                if (p.lo[i] > p.hi[i]) std::swap(p.lo[i], p.hi[i]);
        } else if (std::strcmp(word, "gust") == 0 && std::sscanf(q, " %f%n", &p.gust, &n) == 1) {
            q += n;
            p.gust = std::clamp(p.gust, 0.0f, 4.0f);
        } else if (std::strcmp(word, "source") == 0 && std::sscanf(q, " %15s%n", word, &n) == 1) {
            q += n;
            p.src_lava = std::strcmp(word, "lava") == 0;
        } else if (std::strcmp(word, "rise") == 0 && std::sscanf(q, " %f%n", &p.rise, &n) == 1) {
            q += n;
            p.rise = std::clamp(p.rise, 0.0f, 10.0f);
        } else if (std::strcmp(word, "keep") == 0) {
            p.keep = true;
        } else if (word[0] == '#') {
            break;  // (a comment after the line's values)
        }
    }
    return true;
}
// orig: (host) a number as short as it reads back the same (%.3f's, its trailing zeros dropped)
std::string particles_num(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", v);
    std::string s(b);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}
// orig: (host) a particles line written from its values
std::string particles_line(const ParticleSpec& p) {
    std::string s = std::string("particles ") + kParticleKindNames[std::clamp(p.kind, 0, kPartKinds - 1)] + " " + particles_num(p.density);
    if (p.has_col) s += "  " + particles_num(p.col[0]) + " " + particles_num(p.col[1]) + " " + particles_num(p.col[2]);
    if (p.wind[0] != 0.0f || p.wind[1] != 0.0f) s += "  wind " + particles_num(p.wind[0]) + " " + particles_num(p.wind[1]);
    if (p.gust != 0.0f) s += "  gust " + particles_num(p.gust);
    if (p.has_box) {
        s += "  box";
        for (float v : {p.lo[0], p.lo[1], p.lo[2], p.hi[0], p.hi[1], p.hi[2]}) s += " " + particles_num(v);
    }
    if (p.src_lava) s += "  source lava";
    if (p.rise != 0.0f) s += "  rise " + particles_num(p.rise);
    if (p.keep) s += "  keep";
    return s;
}

// orig: (host) an "emit <tie|shrub|moby> <class> <ox oy oz> <r g b> <intensity> <radius> [flicker] [down] [joint <n>]" line read (false:
// not one; "joint" a moby's only)
bool emit_parse(const char* line, ClassLight& cl) {
    char kind[8] = {};
    int at = 0;
    const int got = std::sscanf(line, "emit %7s %d %f %f %f %f %f %f %f %f%n", kind, &cl.o_class, &cl.off[0], &cl.off[1], &cl.off[2], &cl.col[0], &cl.col[1],
                                &cl.col[2], &cl.intensity, &cl.radius, &at);
    if (got < 10 || !(std::strcmp(kind, "tie") == 0 || std::strcmp(kind, "moby") == 0 || std::strcmp(kind, "shrub") == 0)) return false;
    cl.moby = std::strcmp(kind, "moby") == 0;
    cl.shrub = std::strcmp(kind, "shrub") == 0;
    const char* q = line + at;
    int n = 0;
    if (std::sscanf(q, " %f%n", &cl.flicker, &n) == 1) {
        q += n;
        if (std::sscanf(q, " %f%n", &cl.down, &n) == 1) q += n;
    }
    cl.down = std::clamp(cl.down, 0.0f, 1.0f);
    if (float d[4]; std::sscanf(q, " aim %f %f %f %f%n", &d[0], &d[1], &d[2], &d[3], &n) == 4) {  // ("aim dx dy dz cone": a spot)
        q += n;
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > 1e-6f) {
            for (int k = 0; k < 3; ++k) cl.aim[k] = d[k] / len;
            cl.cone = std::clamp(d[3], 0.0f, 179.0f);
        }
    }
    if (int j = -1; cl.moby && std::sscanf(q, " joint %d", &j) == 1) cl.joint = std::max(j, -1);
    return true;
}
// orig: (host) an "emit" line written (the numbers as Save always wrote them)
std::string emit_line(const ClassLight& cl) {
    char b[256];
    std::snprintf(b, sizeof b, "emit %s %d  %.3f %.3f %.3f  %.3f %.3f %.3f  %.3f %.3f %.3f  %.2f", cl.moby ? "moby" : cl.shrub ? "shrub" : "tie", cl.o_class, cl.off[0],
                  cl.off[1], cl.off[2], cl.col[0], cl.col[1], cl.col[2], cl.intensity, cl.radius, cl.flicker, cl.down);
    std::string out(b);
    if (cl.cone > 0.0f) {
        std::snprintf(b, sizeof b, "  aim %.3f %.3f %.3f %.1f", cl.aim[0], cl.aim[1], cl.aim[2], cl.cone);
        out += b;
    }
    if (cl.moby && cl.joint >= 0) out += "  joint " + std::to_string(cl.joint);
    return out;
}
// orig: (host) an "emissive <tfrag|tie|shrub|moby|surface> <class> tex <n> [strength] [threshold]" or "material <kind> <class> tex <n>
// <type> [a] [b] [c] [glow <strength> [threshold]]" line read (false: neither)
bool emis_parse(const char* line, EmissiveSurface& out) {
    {
        EmissiveSurface es;
        char kind[8] = {};
        const int got = std::sscanf(line, "emissive %7s %d tex %d %f %f", kind, &es.o_class, &es.tex, &es.strength, &es.threshold);
        int k = -1;
        for (int i = 0; i < 5; ++i)
            if (std::strcmp(kind, mrp_emissive_kind_name(i)) == 0) k = i;
        if (got >= 3 && k >= 0 && es.tex >= 0) {
            es.kind = k;
            es.strength = std::clamp(es.strength, 0.0f, 4.0f);
            es.threshold = std::clamp(es.threshold, 0.0f, 1.0f);
            out = es;
            return true;
        }
    }
    EmissiveSurface es;
    char kind[8] = {}, type[16] = {};
    float a[3] = {0.0f, 0.0f, 0.0f};
    int at = 0;
    const int got = std::sscanf(line, "material %7s %d tex %d %15s%n %f %f %f", kind, &es.o_class, &es.tex, type, &at, &a[0], &a[1], &a[2]);
    int k = -1;
    for (int i = 0; i < 5; ++i)
        if (std::strcmp(kind, mrp_emissive_kind_name(i)) == 0) k = i;
    const int ty = got >= 4 ? mrp_material_type(type) : -1;
    if (k < 0 || es.tex < 0 || ty < 0) return false;
    es.kind = k;
    es.type = ty;
    const MatParam* mp = mrp_material_params(ty);
    for (int i = 0; i < 3; ++i) es.p[i] = mp[i].name == nullptr ? 0.0f : std::clamp(got >= 5 + i ? a[i] : mp[i].def, mp[i].lo, mp[i].hi);
    if (ty == MAT_EMISSIVE) {  // ("material ... emissive [strength] [threshold]": the emissive line's numbers)
        es.strength = es.p[0];
        es.threshold = es.p[1];
    } else if (const char* g = at > 0 ? std::strstr(line + at, " glow ") : nullptr; g != nullptr && ty != MAT_LAVA) {  // (its glow: lava glows by itself)
        float gs = 0.0f, gt = 0.0f;
        const int n = std::sscanf(g, " glow %f %f", &gs, &gt);
        if (n >= 1) {
            es.glow = std::clamp(gs, 0.0f, 4.0f);
            es.glow_threshold = n >= 2 ? std::clamp(gt, 0.0f, 1.0f) : 0.0f;
        }
    }
    if (const char* g = at > 0 && ty == MAT_METAL && k == 3 ? std::strstr(line + at, " pixel ") : nullptr; g != nullptr) {  // (with Per-Pixel Lighting)
        float r = 0.0f, st = 0.0f, coat = 0.0f;
        if (std::sscanf(g, " pixel %f %f %f", &r, &st, &coat) >= 2) {
            es.px_rough = std::clamp(r, mp[0].lo, mp[0].hi);
            es.px_strength = std::clamp(st, mp[1].lo, mp[1].hi);
            es.px_coat = std::clamp(coat, 0.0f, 1.0f);
        }
    }
    out = es;
    return true;
}
// orig: (host) an emissive line and a material line for the same texture (a list read from one file): the emissive's strength and
// threshold become the material's glow, the emissive entry dropped (before batch 1 of #102 the later line's slot won and the other
// was not drawn: "a metal can't also be emissive"); `drop` says which entries go
std::vector<bool> emis_fold(std::vector<EmissiveSurface*> L) {
    std::vector<bool> drop(L.size(), false);
    for (size_t i = 0; i < L.size(); ++i) {
        const EmissiveSurface& e = *L[i];
        if (e.type != MAT_EMISSIVE) continue;
        for (size_t j = 0; j < L.size(); ++j) {
            EmissiveSurface& m = *L[j];
            if (j == i || drop[j] || m.type == MAT_EMISSIVE || m.type == MAT_LAVA || m.kind != e.kind || m.o_class != e.o_class || m.tex != e.tex) continue;
            if (m.glow <= 0.0f) {  // (a glow written on the material line itself wins)
                m.glow = e.strength;
                m.glow_threshold = e.threshold;
            }
            drop[i] = true;
            break;
        }
    }
    return drop;
}
// orig: (host) an "emissive" / "material" line written
std::string emis_line(const EmissiveSurface& es) {
    char b[256];
    if (es.type == MAT_EMISSIVE) {
        std::snprintf(b, sizeof b, "emissive %s %d tex %d  %.2f %.2f", mrp_emissive_kind_name(es.kind), es.o_class, es.tex, es.strength, es.threshold);
        return b;
    }
    std::snprintf(b, sizeof b, "material %s %d tex %d %s", mrp_emissive_kind_name(es.kind), es.o_class, es.tex, mrp_material_name(es.type));
    std::string out(b);
    const MatParam* mp = mrp_material_params(es.type);
    for (int i = 0; i < 3; ++i)
        if (mp[i].name != nullptr) {
            std::snprintf(b, sizeof b, " %g", static_cast<double>(es.p[i]));
            out += b;
        }
    if (es.px_rough >= 0.0f) {
        std::snprintf(b, sizeof b, "  pixel %g %g", static_cast<double>(es.px_rough), static_cast<double>(es.px_strength));
        out += b;
        if (es.px_coat > 0.0f) {
            std::snprintf(b, sizeof b, " %g", static_cast<double>(es.px_coat));
            out += b;
        }
    }
    if (es.glow > 0.0f && es.type != MAT_LAVA) {
        std::snprintf(b, sizeof b, "  glow %.2f %.2f", static_cast<double>(es.glow), static_cast<double>(es.glow_threshold));
        out += b;
    }
    return out;
}
bool same_emit(const ClassLight& a, const ClassLight& b) {
    return a.moby == b.moby && a.shrub == b.shrub && a.o_class == b.o_class && std::memcmp(a.off, b.off, sizeof a.off) == 0 && std::memcmp(a.col, b.col, sizeof a.col) == 0 &&
           a.intensity == b.intensity && a.radius == b.radius && a.flicker == b.flicker && a.down == b.down && a.on == b.on && a.joint == b.joint &&
           a.cone == b.cone && (a.cone == 0.0f || std::memcmp(a.aim, b.aim, sizeof a.aim) == 0);
}
bool same_emis(const EmissiveSurface& a, const EmissiveSurface& b) {
    return a.kind == b.kind && a.o_class == b.o_class && a.tex == b.tex && a.strength == b.strength && a.threshold == b.threshold && a.type == b.type && a.px_rough == b.px_rough && a.px_strength == b.px_strength && a.px_coat == b.px_coat &&
           std::memcmp(a.p, b.p, sizeof a.p) == 0 && a.glow == b.glow && a.glow_threshold == b.glow_threshold;
}

struct GlobalLine {
    char kind = '#';    // '#' a comment / a line kept as it is, 'e' an emit line, 'm' an emissive / material line
    std::string text;   // (as read: written back while the entry is not edited)
    ClassLight cl;      // ('e')
    EmissiveSurface es; // ('m')
    bool shown = false; // (added to the current level's lists: not overridden by its file)
    bool gone = false;  // (deleted / moved to the level's file since: not written)
};
std::vector<GlobalLine> g_global;
std::string g_global_path;
// orig: (host) the file read (its moby lines; anything else kept as a comment)
void classes_load() {
    g_global.clear();
    g_global_path = classes_path();
    FILE* f = std::fopen(g_global_path.c_str(), "r");
    if (f == nullptr) return;
    [[maybe_unused]] const NearestScope nearest;
    char line[256];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        GlobalLine g;
        g.text = line;
        while (!g.text.empty() && (g.text.back() == '\n' || g.text.back() == '\r')) g.text.pop_back();
        if (line[0] != '#') {
            if (emit_parse(line, g.cl) && g.cl.moby) g.kind = 'e';
            else if (emis_parse(line, g.es) && g.es.kind == 3) g.kind = 'm';
            else if (g.text.find_first_not_of(" \t") != std::string::npos)
                (void)std::snprintf(nullptr, 0, "[lights] %s: a line not used (only moby emit / emissive / material lines are), kept as it is: %s\n", g_global_path.c_str(), g.text.c_str());
        }
        g.cl.global = g.es.global = g.kind != '#';
        g_global.push_back(g);
    }
    std::fclose(f);
    std::vector<EmissiveSurface*> L;  // (an emissive and a material line for the same class and texture: one entry, the glowing material)
    std::vector<size_t> at;
    for (size_t i = 0; i < g_global.size(); ++i)
        if (g_global[i].kind == 'm') {
            L.push_back(&g_global[i].es);
            at.push_back(i);
        }
    const std::vector<bool> drop = emis_fold(L);
    for (size_t k = 0; k < drop.size(); ++k)
        if (drop[k]) g_global[at[k]].kind = '#';  // (its line kept as it is, not used: read again, folded again)
}
std::vector<int> g_global_classes;  // (the level's classes classes_apply saw: a change - the level's classes registered after its file was
                                    // read - applies the lines again)
// orig: (host) the file's lines added to the level's lists (after its own), but where the level's file has its own line for that class
// (emit) or class and texture (emissive, material), and only for the classes the level has (#121: every line took a slot on every
// level, and with Anya-Thoughtmane's batches 2 and 3 the slots ran out)
void classes_apply() {
    size_t ne = 0, nm = 0, skipped = 0;
    g_global_classes = level_moby_classes();
    auto on_level = [&](int o_class) { return std::binary_search(g_global_classes.begin(), g_global_classes.end(), o_class); };
    for (size_t i = 0; i < g_global.size(); ++i) {
        GlobalLine& g = g_global[i];
        g.shown = false;
        if ((g.kind == 'e' || g.kind == 'm') && !on_level(g.kind == 'e' ? g.cl.o_class : g.es.o_class)) {
            ++skipped;
            continue;
        }
        if (g.kind == 'e') {
            const bool own = std::any_of(g_class_lights.begin(), g_class_lights.end(), [&](const ClassLight& c) { return !c.global && c.moby && c.o_class == g.cl.o_class; });
            if (own) continue;
            ClassLight c = g.cl;
            c.global = true;
            c.gidx = static_cast<int>(i);
            g_class_lights.push_back(c);
            g.shown = true;
            ++ne;
        } else if (g.kind == 'm') {
            const bool own = std::any_of(g_emissive_list.begin(), g_emissive_list.end(),
                                         [&](const EmissiveSurface& e) { return !e.global && e.kind == 3 && e.o_class == g.es.o_class && e.tex == g.es.tex; });
            if (own) continue;
            EmissiveSurface e = g.es;
            e.global = true;
            e.gidx = static_cast<int>(i);
            g_emissive_list.push_back(e);
            g.shown = true;
            ++nm;
        }
    }
    if (ne + nm > 0) (void)std::snprintf(nullptr, 0, "[lights] %s: %zu emit and %zu emissive / material lines for every level\n", g_global_path.c_str(), ne, nm);
    static const bool trace = std::getenv("RAC1_LIGHTS_TRACE") != nullptr;
    if (trace)
        (void)std::snprintf(nullptr, 0, "[lights] %s: skipped %zu, class not on level (%zu moby classes registered)\n", g_global_path.c_str(), skipped, g_global_classes.size());
}
// orig: (host) the file's lines taken out of the level's lists (classes_apply puts them back): its own entries stay, in their order
void classes_unapply() {
    g_class_lights.erase(std::remove_if(g_class_lights.begin(), g_class_lights.end(), [](const ClassLight& c) { return c.global; }), g_class_lights.end());
    g_emissive_list.erase(std::remove_if(g_emissive_list.begin(), g_emissive_list.end(), [](const EmissiveSurface& e) { return e.global; }),
                          g_emissive_list.end());
}
// orig: (host) the file written when its lines changed: the level's global entries (edited, deleted, made global or made the level's
// own) folded into the file's list, each line in its place, a line not edited as it was read; true when written or nothing to write
bool classes_save() {
    std::vector<int> found(g_global.size(), -1);  // (the global line's entry in the level's lists)
    bool changed = false;
    for (size_t i = 0; i < g_class_lights.size(); ++i) {
        ClassLight& c = g_class_lights[i];
        if (c.gidx >= 0 && static_cast<size_t>(c.gidx) < g_global.size()) {
            GlobalLine& g = g_global[static_cast<size_t>(c.gidx)];
            if (!c.global || !c.on) {  // (made the level's own, or turned off: out of the file)
                if (!g.gone) changed = true;
                g.gone = true;
                if (!c.global) c.gidx = -1;
                continue;
            }
            found[static_cast<size_t>(c.gidx)] = 1;
            if (!same_emit(c, g.cl)) {
                ClassLight k = c;
                g.cl = k;
                g.text = emit_line(k);
                changed = true;
            }
        } else if (c.global && c.moby && c.on) {
            GlobalLine g;
            g.kind = 'e';
            g.cl = c;
            g.text = emit_line(c);
            g.shown = true;
            c.gidx = static_cast<int>(g_global.size());
            g_global.push_back(g);
            found.push_back(1);
            changed = true;
        }
    }
    for (size_t i = 0; i < g_emissive_list.size(); ++i) {
        EmissiveSurface& e = g_emissive_list[i];
        if (e.gidx >= 0 && static_cast<size_t>(e.gidx) < g_global.size()) {
            GlobalLine& g = g_global[static_cast<size_t>(e.gidx)];
            if (!e.global) {
                if (!g.gone) changed = true;
                g.gone = true;
                e.gidx = -1;
                continue;
            }
            found[static_cast<size_t>(e.gidx)] = 1;
            if (!same_emis(e, g.es)) {
                g.es = e;
                g.text = emis_line(e);
                changed = true;
            }
        } else if (e.global && e.kind == 3) {
            GlobalLine g;
            g.kind = 'm';
            g.es = e;
            g.text = emis_line(e);
            g.shown = true;
            e.gidx = static_cast<int>(g_global.size());
            g_global.push_back(g);
            found.push_back(1);
            changed = true;
        }
    }
    for (size_t i = 0; i < g_global.size(); ++i)  // (shown on this level and no longer in its lists: deleted)
        if (g_global[i].kind != '#' && g_global[i].shown && found[i] < 0 && !g_global[i].gone) {
            g_global[i].gone = true;
            changed = true;
        }
    if (!changed) return true;
    std::error_code ec;
    const std::filesystem::path p(g_global_path);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    FILE* f = std::fopen(g_global_path.c_str(), "w");
    if (f == nullptr) return false;
    [[maybe_unused]] const NearestScope nearest;
    if (g_global.empty() || g_global.front().kind != '#')
        std::fprintf(f, "# rac1-native: moby lights, emissive surfaces and materials for every level (the debug menu's \"for every level\")\n");
    for (const GlobalLine& g : g_global)
        if (!g.gone) std::fprintf(f, "%s\n", g.text.c_str());
    std::fclose(f);
    (void)std::snprintf(nullptr, 0, "[lights] %s written\n", g_global_path.c_str());
    return true;
}

// orig: (host) read: one light a line, "light x y z r g b intensity radius flicker on" ('#' comments)
void user_load(int level) {
    g_user.clear();
    g_user_noauto.clear();
    g_sun_file = SunFile{};
    g_interiors.clear();
    g_interior_sets.clear();
    g_class_lights.clear();
    g_emissive_list.clear();
    g_rain = false;
    g_sky_file = false;
    g_particles.clear();
    g_particles_read.clear();
    g_sun_snap = true;  // (a level's sun, or the file read again: at once)
    g_user_layout.clear();
    g_sun_rays_off = false;
    g_sun_rays_strength = 1.0f;
    g_user_level = level;
    g_user_path = user_path(level);
    g_user_light_selected = -1;
    FILE* f = std::fopen(g_user_path.c_str(), "r");
    classes_load();
    if (f == nullptr) {
        classes_apply();
        mrp_user_emissive_changed();
        return;
    }
    [[maybe_unused]] const NearestScope nearest;  // (the numbers read as written: this thread runs toward zero)
    char line[256];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        UserLight l;
        int on = 1, cls = 0;
        std::string text(line);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        if (std::strncmp(line, "# rac1-native: lights placed by hand", 36) == 0 || std::strncmp(line, "# light x y z", 13) == 0) continue;  // (the header: Save's own)
        auto entry = [&](char kind) { g_user_layout.push_back(FileLine{kind, {}}); };
        if (line[0] == '#') {
            g_user_layout.push_back(FileLine{'#', text});
            continue;
        }
        if (float k = 1.0f; std::sscanf(line, "sun_rays_strength %f", &k) == 1) {  // the Sun Rays' strength on this level (0..2)
            g_sun_rays_strength = std::isfinite(k) ? std::clamp(k, 0.0f, 2.0f) : 1.0f;
            entry('w');
            continue;
        }
        if (char w[8] = {}; std::sscanf(line, "sun_rays %7s", w) == 1) {  // "sun_rays off": no Sun Rays on this level
            g_sun_rays_off = std::strcmp(w, "off") == 0 || std::strcmp(w, "0") == 0;
            entry('r');
            continue;
        }
        if (std::sscanf(line, "noauto %d", &cls) == 1) {
            g_user_noauto.push_back(cls);
            entry('o');
            continue;
        }
        if (ParticleSpec ps; particles_parse(line, ps)) {
            ps.text = text;
            g_particles.push_back(ps);
            g_particles_read.push_back(ps);
            entry('p');
            continue;
        }
        if (SunInterior b; std::sscanf(line, "interior %f %f %f %f %f %f", &b.lo[0], &b.lo[1], &b.lo[2], &b.hi[0], &b.hi[1], &b.hi[2]) == 6) {
            for (int i = 0; i < 3; ++i)
                if (b.lo[i] > b.hi[i]) std::swap(b.lo[i], b.hi[i]);
            g_interiors.push_back(b);
            entry('i');
            continue;
        }
        if (ClassLight cl; emit_parse(line, cl)) {  // "emit <tie|shrub|moby> <class> <ox oy oz> <r g b> <intensity> <radius> [flicker] [down] [joint n]"
            g_class_lights.push_back(cl);
            entry('e');
            continue;
        }
        if (EmissiveSurface es; emis_parse(line, es)) {  // "emissive ..." / "material ..."
            g_emissive_list.push_back(es);
            entry('m');
            continue;
        }
        if (char w[8] = {}; std::sscanf(line, "rain %7s", w) == 1) {  // "rain on": the materials' rain ripples
            g_rain = std::strcmp(w, "on") == 0 || std::strcmp(w, "1") == 0;
            entry('R');
            continue;
        }
        if (float r = 0, g = 0, b = 0; std::sscanf(line, "sky %f %f %f", &r, &g, &b) == 3) {  // the reflections' sky colour
            g_sky_file = true;
            g_sky[0] = std::clamp(r, 0.0f, 2.0f);
            g_sky[1] = std::clamp(g, 0.0f, 2.0f);
            g_sky[2] = std::clamp(b, 0.0f, 2.0f);
            entry('k');
            continue;
        }
        if (int n = 0; std::sscanf(line, "interior_set %d", &n) == 1) {
            g_interior_sets.push_back(n);
            entry('S');
            continue;
        }
        if (float az = 0, el = 0; std::sscanf(line, "sun %f %f", &az, &el) == 2) {
            if (!g_sun_file.on) entry('s');  // (a second sun line: the last one wins, written once)
            g_sun_file.on = true;
            g_sun_file.az = az;
            g_sun_file.el = std::clamp(el, 5.0f, 90.0f);
            continue;
        }
        if (std::sscanf(line, "light %f %f %f %f %f %f %f %f %f %d", &l.pos[0], &l.pos[1], &l.pos[2], &l.col[0], &l.col[1], &l.col[2], &l.intensity, &l.radius,
                        &l.flicker, &on) >= 9) {
            l.on = on != 0;
            g_user.push_back(l);
            entry('l');
            continue;
        }
        if (text.find_first_not_of(" \t") != std::string::npos)  // (a line not understood: said, so a typo does not go unseen)
            (void)std::snprintf(nullptr, 0, "[lights] %s: a line not understood, kept as it is: %s\n", g_user_path.c_str(), text.c_str());
        g_user_layout.push_back(FileLine{'#', text});  // (a blank line, or one not understood: kept as it is)
    }
    std::fclose(f);
    {  // (an emissive and a material line for the same texture: one entry, the glowing material - Save writes it as one line)
        std::vector<EmissiveSurface*> L;
        for (EmissiveSurface& e : g_emissive_list) L.push_back(&e);
        const std::vector<bool> drop = emis_fold(L);
        std::vector<EmissiveSurface> kept;
        for (size_t i = 0; i < g_emissive_list.size(); ++i)
            if (!drop[i]) kept.push_back(g_emissive_list[i]);
        if (kept.size() != g_emissive_list.size())
            (void)std::snprintf(nullptr, 0, "[lights] level %d: %zu emissive lines folded into the material of the same texture (its glow)\n", level, g_emissive_list.size() - kept.size());
        g_emissive_list.swap(kept);
    }
    (void)std::snprintf(nullptr, 0, "[lights] level %d: %zu lights placed by hand (%s)\n", level, g_user.size(), g_user_path.c_str());
    if (!g_emissive_list.empty()) {
        const size_t nm = static_cast<size_t>(std::count_if(g_emissive_list.begin(), g_emissive_list.end(), [](const EmissiveSurface& e) { return e.type != MAT_EMISSIVE; }));
        (void)std::snprintf(nullptr, 0, "[lights] level %d: %zu emissive surfaces, %zu materials%s\n", level, g_emissive_list.size() - nm, nm, g_rain ? " (rain)" : "");
    }
    if (g_sun_file.on) (void)std::snprintf(nullptr, 0, "[lights] level %d: the sun turned to azimuth %.1f, elevation %.1f degrees\n", level, g_sun_file.az, g_sun_file.el);
    classes_apply();
    mrp_user_emissive_changed();
}
bool mrp_user_lights_save() {
    if (g_user_level < 0) return false;
    std::error_code ec;
    const std::filesystem::path p(g_user_path);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    FILE* f = std::fopen(g_user_path.c_str(), "w");
    if (f == nullptr) return false;
    [[maybe_unused]] const NearestScope nearest;  // (the numbers written as they are: this thread runs toward zero)
    std::fprintf(f, "# rac1-native: lights placed by hand for level %d (the debug menu's Lights tab)\n", g_user_level);
    std::fprintf(f, "# light x y z  r g b  intensity radius flicker on\n");
    // each entry written in the place of the file's line of its kind (the next one of the list), the rest after the last line
    bool sun_done = false, rays_done = false, strength_done = false, rain_done = false, sky_done = false;
    const bool has_rays = std::any_of(g_user_layout.begin(), g_user_layout.end(), [](const FileLine& ln) { return ln.kind == 'r'; });
    const bool has_strength = std::any_of(g_user_layout.begin(), g_user_layout.end(), [](const FileLine& ln) { return ln.kind == 'w'; });
    const bool strength_set = g_sun_rays_strength != 1.0f;
    size_t n_set = 0, n_emit = 0, n_emis = 0, n_box = 0, n_off = 0, n_light = 0, n_part = 0;
    auto put = [&](char kind) {
        switch (kind) {
        case 's':
            if (!sun_done && g_sun_file.on) std::fprintf(f, "sun %.1f %.1f\n", g_sun_file.az, g_sun_file.el);
            sun_done = true;
            if (!has_rays && !rays_done && g_sun_rays_off) std::fprintf(f, "sun_rays off\n");  // (new to the file: under the sun)
            rays_done = rays_done || !has_rays;
            if (!has_strength && !strength_done && strength_set) std::fprintf(f, "sun_rays_strength %.2f\n", g_sun_rays_strength);  // (new to the file: under the sun)
            strength_done = strength_done || !has_strength;
            break;
        case 'r':
            if (!rays_done && g_sun_rays_off) std::fprintf(f, "sun_rays off\n");
            rays_done = true;
            break;
        case 'w':
            if (!strength_done && strength_set) std::fprintf(f, "sun_rays_strength %.2f\n", g_sun_rays_strength);
            strength_done = true;
            break;
        case 'S':
            if (n_set < g_interior_sets.size()) std::fprintf(f, "interior_set %d\n", g_interior_sets[n_set++]);
            break;
        case 'e':
            // (one turned off: not written; one for every level: classes.txt's)
            while (n_emit < g_class_lights.size() && (!g_class_lights[n_emit].on || g_class_lights[n_emit].global)) ++n_emit;
            if (n_emit < g_class_lights.size()) std::fprintf(f, "%s\n", emit_line(g_class_lights[n_emit++]).c_str());
            break;
        case 'm':
            while (n_emis < g_emissive_list.size() && g_emissive_list[n_emis].global) ++n_emis;  // (one for every level: classes.txt's)
            if (n_emis < g_emissive_list.size()) std::fprintf(f, "%s\n", emis_line(g_emissive_list[n_emis++]).c_str());
            break;
        case 'R':
            if (!rain_done && g_rain) std::fprintf(f, "rain on\n");
            rain_done = true;
            break;
        case 'k':
            if (!sky_done && g_sky_file) std::fprintf(f, "sky %.2f %.2f %.2f\n", g_sky[0], g_sky[1], g_sky[2]);
            sky_done = true;
            break;
        case 'i':
            if (n_box < g_interiors.size()) {
                const SunInterior& b = g_interiors[n_box++];
                std::fprintf(f, "interior %.1f %.1f %.1f  %.1f %.1f %.1f\n", b.lo[0], b.lo[1], b.lo[2], b.hi[0], b.hi[1], b.hi[2]);
            }
            break;
        case 'o':
            if (n_off < g_user_noauto.size()) std::fprintf(f, "noauto %d\n", g_user_noauto[n_off++]);
            break;
        case 'p':
            while (n_part < g_particles.size() && !g_particles[n_part].on) ++n_part;  // (one turned off: not written)
            if (n_part < g_particles.size()) {
                ParticleSpec& p = g_particles[n_part];
                // (a line not edited: as it was read, its numbers and spacing kept)
                const bool same = !p.text.empty() && std::any_of(g_particles_read.begin(), g_particles_read.end(), [&](const ParticleSpec& r) { return r.text == p.text && p.same_as(r); });
                if (!same) p.text = particles_line(p);
                std::fprintf(f, "%s\n", p.text.c_str());
                ++n_part;
            }
            break;
        case 'l':
            if (n_light < g_user.size()) {
                const UserLight& l = g_user[n_light++];
                std::fprintf(f, "light %.3f %.3f %.3f  %.3f %.3f %.3f  %.3f %.3f %.3f %d\n", l.pos[0], l.pos[1], l.pos[2], l.col[0], l.col[1], l.col[2], l.intensity,
                             l.radius, l.flicker, l.on ? 1 : 0);
            }
            break;
        default:
            break;
        }
    };
    for (const FileLine& ln : g_user_layout) {
        if (ln.kind == '#') std::fprintf(f, "%s\n", ln.text.c_str());
        else put(ln.kind);
    }
    put('s');
    put('r');
    put('w');
    while (n_set < g_interior_sets.size()) put('S');
    while (n_emit < g_class_lights.size()) put('e');
    put('R');
    put('k');
    while (n_emis < g_emissive_list.size()) put('m');
    while (n_box < g_interiors.size()) put('i');
    while (n_off < g_user_noauto.size()) put('o');
    while (n_light < g_user.size()) put('l');
    while (n_part < g_particles.size()) put('p');
    std::fclose(f);
    g_particles_read.clear();  // (the lines written are the file's now: a later Save keeps them as they are)
    for (const ParticleSpec& p : g_particles)
        if (p.on) g_particles_read.push_back(p);
    return classes_save();  // (the lines for every level: their own file)
}
}  // namespace ref
