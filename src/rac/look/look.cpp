#include <rac/look/look.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <type_traits>

namespace rac::look {

namespace {
constexpr const char* kKinds[5] = {"tfrag", "tie", "shrub", "moby", "surface"};
constexpr const char* kMats[MAT_COUNT] = {"emissive", "metal", "wet", "puddle", "lava", "water", "mud", "quicksand", "grass", "glass"};
// per type its parameters a, b, c: name, default, range (lava's c is the emissive threshold: the texels that glow)
constexpr MatParam kParams[MAT_COUNT][3] = {
    {{"strength", 1.0f, 0.0f, 4.0f}, {"threshold", 0.0f, 0.0f, 1.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"roughness", 0.35f, 0.03f, 1.0f}, {"strength", 1.0f, 0.0f, 2.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"wetness", 0.6f, 0.0f, 1.0f}, {"roughness", 0.45f, 0.05f, 1.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"coverage", 0.4f, 0.0f, 1.0f}, {"scale", 0.3f, 0.02f, 4.0f}, {"wetness", 0.6f, 0.0f, 1.0f}},
    {{"strength", 1.3f, 0.0f, 4.0f}, {"pulse", 0.15f, 0.0f, 1.0f}, {"threshold", 0.0f, 0.0f, 1.0f}},
    {{"strength", 1.0f, 0.0f, 2.0f}, {"ripples", 1.0f, 0.0f, 3.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"wetness", 0.5f, 0.0f, 1.0f}, {"drift", 1.0f, 0.0f, 3.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"drift", 1.0f, 0.0f, 3.0f}, {"gloss", 0.3f, 0.0f, 1.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
    {{"height", 0.05f, 0.01f, 0.3f}, {"density", 18.0f, 2.0f, 40.0f}, {"bend", 0.6f, 0.0f, 2.0f}},
    {{"strength", 1.0f, 0.0f, 2.0f}, {"roughness", 0.12f, 0.03f, 1.0f}, {nullptr, 0.0f, 0.0f, 0.0f}},
};
constexpr const char* kPart[kPartKinds] = {"dust", "ash", "embers", "fireflies", "motes", "rain", "snow"};

int kind_of(const char* name) {
    for (int i = 0; i < 5; ++i)
        if (std::strcmp(name, kKinds[i]) == 0) return i;
    return -1;
}
int particle_kind_of(const char* name) {
    for (int k = 0; k < kPartKinds; ++k)
        if (std::strcmp(name, kPart[k]) == 0) return k;
    return -1;
}
bool eq3(const float* a, const float* b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }

// the "id <name>" and "was <x y z>" after a light's or an emit's own values (a '#' ends the line)
void parse_tail(const char* q, std::string& id, bool& has_was, float was[3]) {
    char word[64];
    int n = 0;
    while (std::sscanf(q, " %63s%n", word, &n) == 1) {
        q += n;
        if (word[0] == '#') return;
        if (std::strcmp(word, "id") == 0 && std::sscanf(q, " %63s%n", word, &n) == 1 && word[0] != '#') {
            id = word;
            q += n;
        } else if (float w[3]; std::strcmp(word, "was") == 0 && std::sscanf(q, " %f %f %f%n", &w[0], &w[1], &w[2], &n) == 3) {
            has_was = true;
            std::copy(w, w + 3, was);
            q += n;
        }
    }
}
std::string tail(const std::string& id, bool has_was, const float was[3], bool exact = false) {
    std::string s;
    if (!id.empty()) s += "  id " + id;
    if (has_was) {
        char b[160];
        std::snprintf(b, sizeof b, exact ? "  was %.9g %.9g %.9g" : "  was %.3f %.3f %.3f", static_cast<double>(was[0]), static_cast<double>(was[1]), static_cast<double>(was[2]));
        s += b;
    }
    return s;
}

bool parse_particles(const char* line, Particles& p) {
    char kind[16] = {};
    int at = 0;
    if (std::sscanf(line, "particles %15s %f%n", kind, &p.density, &at) != 2) return false;
    p.kind = particle_kind_of(kind);
    if (p.kind < 0) return false;
    p.density = std::clamp(p.density, 0.0f, 4.0f);
    const char* q = line + at;
    int n = 0;
    float c[3];
    if (std::sscanf(q, " %f %f %f%n", &c[0], &c[1], &c[2], &n) == 3) {
        p.has_col = true;
        std::copy(c, c + 3, p.col);
        q += n;
    }
    char word[16];
    while (std::sscanf(q, " %15s%n", word, &n) == 1) {
        q += n;
        if (std::strcmp(word, "wind") == 0 && std::sscanf(q, " %f %f%n", &p.wind[0], &p.wind[1], &n) == 2) {
            q += n;
        } else if (std::strcmp(word, "box") == 0 &&
                   std::sscanf(q, " %f %f %f %f %f %f%n", &p.lo[0], &p.lo[1], &p.lo[2], &p.hi[0], &p.hi[1], &p.hi[2], &n) == 6) {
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
            break;
        }
    }
    return true;
}
bool parse_emit(const char* line, Emit& e) {
    char kind[8] = {};
    int at = 0;
    const int got = std::sscanf(line, "emit %7s %d %f %f %f %f %f %f %f %f%n", kind, &e.o_class, &e.off[0], &e.off[1], &e.off[2], &e.col[0],
                                &e.col[1], &e.col[2], &e.intensity, &e.radius, &at);
    const int k = kind_of(kind);
    if (got < 10 || k < 1 || k > 3) return false;
    e.moby = k == 3;
    e.shrub = k == 2;
    const char* q = line + at;
    int n = 0;
    if (std::sscanf(q, " %f%n", &e.flicker, &n) == 1) {
        q += n;
        if (std::sscanf(q, " %f%n", &e.down, &n) == 1) q += n;
    }
    e.down = std::clamp(e.down, 0.0f, 1.0f);
    if (float d[4]; std::sscanf(q, " aim %f %f %f %f%n", &d[0], &d[1], &d[2], &d[3], &n) == 4) {
        q += n;
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > 1e-6f) {
            for (int i = 0; i < 3; ++i) e.aim[i] = d[i] / len;
            e.cone = std::clamp(d[3], 0.0f, 179.0f);
        }
    }
    if (int j = -1; e.moby && std::sscanf(q, " joint %d%n", &j, &n) == 1) {
        e.joint = std::max(j, -1);
        q += n;
    }
    parse_tail(q, e.id, e.has_was, e.was);
    return true;
}
bool parse_surface(const char* line, Surface& out) {
    {
        Surface s;
        char kind[8] = {};
        const int got = std::sscanf(line, "emissive %7s %d tex %d %f %f", kind, &s.o_class, &s.tex, &s.strength, &s.threshold);
        const int k = kind_of(kind);
        if (got >= 3 && k >= 0 && s.tex >= 0) {
            s.kind = k;
            s.strength = std::clamp(s.strength, 0.0f, 4.0f);
            s.threshold = std::clamp(s.threshold, 0.0f, 1.0f);
            out = s;
            return true;
        }
    }
    Surface s;
    char kind[8] = {}, type[16] = {};
    float a[3] = {0.0f, 0.0f, 0.0f};
    int at = 0;
    const int got = std::sscanf(line, "material %7s %d tex %d %15s%n %f %f %f", kind, &s.o_class, &s.tex, type, &at, &a[0], &a[1], &a[2]);
    const int k = kind_of(kind), ty = got >= 4 ? material_type(type) : -1;
    if (k < 0 || s.tex < 0 || ty < 0) return false;
    s.kind = k;
    s.type = ty;
    const MatParam* mp = material_params(ty);
    for (int i = 0; i < 3; ++i) s.p[i] = mp[i].name == nullptr ? 0.0f : std::clamp(got >= 5 + i ? a[i] : mp[i].def, mp[i].lo, mp[i].hi);
    if (ty == MAT_EMISSIVE) {  // ("material ... emissive [strength] [threshold]": the emissive line's numbers)
        s.strength = s.p[0];
        s.threshold = s.p[1];
    } else if (const char* g = at > 0 ? std::strstr(line + at, " glow ") : nullptr; g != nullptr && ty != MAT_LAVA) {  // (lava glows by itself)
        float gs = 0.0f, gt = 0.0f;
        const int n = std::sscanf(g, " glow %f %f", &gs, &gt);
        if (n >= 1) {
            s.glow = std::clamp(gs, 0.0f, 4.0f);
            s.glow_threshold = n >= 2 ? std::clamp(gt, 0.0f, 1.0f) : 0.0f;
        }
    }
    if (const char* g = at > 0 && ty == MAT_METAL && k == 3 ? std::strstr(line + at, " pixel ") : nullptr; g != nullptr) {  // (with Per-Pixel Lighting)
        float r = 0.0f, st = 0.0f, coat = 0.0f;
        if (std::sscanf(g, " pixel %f %f %f", &r, &st, &coat) >= 2) {
            s.px_rough = std::clamp(r, mp[0].lo, mp[0].hi);
            s.px_strength = std::clamp(st, mp[1].lo, mp[1].hi);
            s.px_coat = std::clamp(coat, 0.0f, 1.0f);
        }
    } else if (const char* h = at > 0 && ty == MAT_METAL && k == 3 ? std::strstr(line + at, " leather ") : nullptr; h != nullptr) {
        float r = 0.0f, st = 0.0f;
        if (std::sscanf(h, " leather %f %f", &r, &st) == 2) {
            s.hide_rough = std::clamp(r, mp[0].lo, mp[0].hi);
            s.hide_strength = std::clamp(st, mp[1].lo, mp[1].hi);
        }
    }
    out = s;
    return true;
}
bool parse_remove(const char* line, Remove& r) {
    char word[32] = {}, kind[16] = {}, name[64] = {};
    int at = 0;
    if (std::sscanf(line, "remove %31s%n", word, &at) != 1) return false;
    r.word = word;
    const char* q = line + at;
    auto target = [&](const char* s) {  // "id <name>" or a place
        if (std::sscanf(s, " id %63s", name) == 1) r.id = name;
        else if (std::sscanf(s, " %f %f %f", &r.at[0], &r.at[1], &r.at[2]) == 3) r.has_at = true;
        else return false;
        return true;
    };
    if (r.word == "light") return target(q);
    if (r.word == "emit") {
        if (std::sscanf(q, " %15s %d%n", kind, &r.surface.o_class, &at) != 2) return false;
        r.surface.kind = kind_of(kind);
        if (r.surface.kind < 1 || r.surface.kind > 3) return false;
        char more[2];
        q += at;
        return std::sscanf(q, " %1s", more) != 1 || more[0] == '#' || target(q);
    }
    if (r.word == "emissive" || r.word == "material") {
        if (std::sscanf(q, " %15s %d tex %d", kind, &r.surface.o_class, &r.surface.tex) != 3) return false;
        r.surface.kind = kind_of(kind);
        return r.surface.kind >= 0;
    }
    if (r.word == "particles") return std::sscanf(q, " %15s", kind) == 1 && (r.n = particle_kind_of(kind)) >= 0;
    if (r.word == "noauto" || r.word == "interior_set") return std::sscanf(q, " %d", &r.n) == 1;
    if (r.word == "interior") {
        Interior& b = r.box;
        if (std::sscanf(q, " %f %f %f %f %f %f", &b.lo[0], &b.lo[1], &b.lo[2], &b.hi[0], &b.hi[1], &b.hi[2]) != 6) return false;
        for (int i = 0; i < 3; ++i)
            if (b.lo[i] > b.hi[i]) std::swap(b.lo[i], b.hi[i]);
        return true;
    }
    return r.word == "sun" || r.word == "sky" || r.word == "rain" || r.word == "sun_rays" || r.word == "sun_rays_strength";
}

// a number as short as it reads back the same (%.3f's, its trailing zeros dropped)
std::string num(float v) {
    char b[64];
    std::snprintf(b, sizeof b, "%.3f", static_cast<double>(v));
    std::string s(b);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}
template <class... A>
std::string fmt(const char* f, A... a) {
    char b[512];
    std::snprintf(b, sizeof b, f, a...);
    return b;
}
double d(float v) { return static_cast<double>(v); }

std::string line_of(const Light& l, bool exact = false) {
    return fmt(exact ? "light %.9g %.9g %.9g  %.9g %.9g %.9g  %.9g %.9g %.9g %d" : "light %.3f %.3f %.3f  %.3f %.3f %.3f  %.3f %.3f %.3f %d",
               d(l.pos[0]), d(l.pos[1]), d(l.pos[2]), d(l.col[0]), d(l.col[1]), d(l.col[2]), d(l.intensity), d(l.radius), d(l.flicker),
               l.on ? 1 : 0) +
           tail(l.id, l.has_was, l.was, exact);
}
int emit_kind(const Emit& e) {
    return e.moby ? 3 : e.shrub ? 2 : 1;
}
std::string line_of(const Emit& e, bool exact = false) {
    std::string s = fmt(exact ? "emit %s %d  %.9g %.9g %.9g  %.9g %.9g %.9g  %.9g %.9g %.9g  %.9g"
                              : "emit %s %d  %.3f %.3f %.3f  %.3f %.3f %.3f  %.3f %.3f %.3f  %.2f",
                        kKinds[emit_kind(e)], e.o_class, d(e.off[0]), d(e.off[1]), d(e.off[2]), d(e.col[0]), d(e.col[1]), d(e.col[2]),
                        d(e.intensity), d(e.radius), d(e.flicker), d(e.down));
    if (e.cone > 0.0f)
        s += fmt(exact ? "  aim %.9g %.9g %.9g %.9g" : "  aim %.3f %.3f %.3f %.1f", d(e.aim[0]), d(e.aim[1]), d(e.aim[2]), d(e.cone));
    if (e.moby && e.joint >= 0) s += "  joint " + std::to_string(e.joint);
    return s + tail(e.id, e.has_was, e.was, exact);
}
std::string line_of(const Surface& s, bool exact = false) {
    if (s.type == MAT_EMISSIVE)
        return fmt(exact ? "emissive %s %d tex %d  %.9g %.9g" : "emissive %s %d tex %d  %.2f %.2f", kind_name(s.kind), s.o_class, s.tex,
                   d(s.strength), d(s.threshold));
    std::string out = fmt("material %s %d tex %d %s", kind_name(s.kind), s.o_class, s.tex, material_name(s.type));
    const MatParam* mp = material_params(s.type);
    for (int i = 0; i < 3; ++i)
        if (mp[i].name != nullptr) out += fmt(exact ? " %.9g" : " %g", d(s.p[i]));
    if (s.type == MAT_METAL && s.px_rough >= 0.0f) { // (a line turned into another type keeps its numbers: not written)
        out += fmt(exact ? "  pixel %.9g %.9g" : "  pixel %g %g", d(s.px_rough), d(s.px_strength));
        if (s.px_coat > 0.0f) out += fmt(exact ? " %.9g" : " %g", d(s.px_coat));
    } else if (s.type == MAT_METAL && s.hide_rough >= 0.0f) {
        out += fmt(exact ? "  leather %.9g %.9g" : "  leather %g %g", d(s.hide_rough), d(s.hide_strength));
    }
    if (s.glow > 0.0f && s.type != MAT_LAVA) out += fmt(exact ? "  glow %.9g %.9g" : "  glow %.2f %.2f", d(s.glow), d(s.glow_threshold));
    return out;
}
std::string line_of(const Particles& p) {
    std::string s = std::string("particles ") + kPart[std::clamp(p.kind, 0, kPartKinds - 1)] + " " + num(p.density);
    if (p.has_col) s += "  " + num(p.col[0]) + " " + num(p.col[1]) + " " + num(p.col[2]);
    if (p.wind[0] != 0.0f || p.wind[1] != 0.0f) s += "  wind " + num(p.wind[0]) + " " + num(p.wind[1]);
    if (p.gust != 0.0f) s += "  gust " + num(p.gust);
    if (p.has_box) {
        s += "  box";
        for (float v : {p.lo[0], p.lo[1], p.lo[2], p.hi[0], p.hi[1], p.hi[2]}) s += " " + num(v);
    }
    if (p.src_lava) s += "  source lava";
    if (p.rise != 0.0f) s += "  rise " + num(p.rise);
    if (p.keep) s += "  keep";
    return s;
}
std::string line_of(const Interior& b) {
    return fmt("interior %.1f %.1f %.1f  %.1f %.1f %.1f", d(b.lo[0]), d(b.lo[1]), d(b.lo[2]), d(b.hi[0]), d(b.hi[1]), d(b.hi[2]));
}
std::string line_of(const SunTurn& s) { return fmt("sun %.1f %.1f", d(s.az), d(s.el)); }
std::string line_of(const Sky& s) { return fmt("sky %.2f %.2f %.2f", d(s.rgb[0]), d(s.rgb[1]), d(s.rgb[2])); }
std::string line_of(const SunRaysOff& s) { return s.off ? "sun_rays off" : "sun_rays on"; }
std::string line_of(const SunRaysStrength& s) { return fmt("sun_rays_strength %.2f", d(s.k)); }
std::string line_of(const Rain& s) { return s.on ? "rain on" : "rain off"; }
std::string line_of(const NoAuto& s) { return "noauto " + std::to_string(s.o_class); }
std::string line_of(const InteriorSet& s) { return "interior_set " + std::to_string(s.n); }
std::string line_of(const std::monostate&) { return {}; }
std::string line_of(const Remove& r) {
    std::string s = "remove " + r.word;
    if (r.word == "emit" || r.word == "emissive" || r.word == "material") s += fmt(" %s %d", kind_name(r.surface.kind), r.surface.o_class);
    if (r.word == "emissive" || r.word == "material") s += " tex " + std::to_string(r.surface.tex);
    if (r.word == "particles") s += std::string(" ") + particle_kind_name(r.n);
    if (r.word == "noauto" || r.word == "interior_set") s += " " + std::to_string(r.n);
    if (r.word == "interior") s += line_of(r.box).substr(std::strlen("interior"));
    if (!r.id.empty()) s += " id " + r.id;
    else if (r.has_at) s += fmt(" %.3f %.3f %.3f", d(r.at[0]), d(r.at[1]), d(r.at[2]));
    return s;
}

// the same values (where they were read aside)
bool same(const Light& a, const Light& b) {
    return eq3(a.pos, b.pos) && eq3(a.col, b.col) && a.intensity == b.intensity && a.radius == b.radius && a.flicker == b.flicker && a.on == b.on &&
           a.id == b.id && a.has_was == b.has_was && (!a.has_was || eq3(a.was, b.was));
}
bool same(const Emit& a, const Emit& b) {
    return a.moby == b.moby && a.shrub == b.shrub && a.o_class == b.o_class && eq3(a.off, b.off) && eq3(a.col, b.col) && a.intensity == b.intensity &&
           a.radius == b.radius && a.flicker == b.flicker && a.down == b.down && a.joint == b.joint && a.cone == b.cone &&
           (a.cone == 0.0f || eq3(a.aim, b.aim)) && a.id == b.id && a.has_was == b.has_was && (!a.has_was || eq3(a.was, b.was));
}
bool same(const Surface& a, const Surface& b) {
    return a.kind == b.kind && a.o_class == b.o_class && a.tex == b.tex && a.strength == b.strength && a.threshold == b.threshold && a.type == b.type &&
           eq3(a.p, b.p) && a.glow == b.glow && a.glow_threshold == b.glow_threshold &&
           a.px_rough == b.px_rough && a.px_strength == b.px_strength && a.px_coat == b.px_coat &&
           a.hide_rough == b.hide_rough && a.hide_strength == b.hide_strength;
}
bool same(const Particles& a, const Particles& b) {
    return a.kind == b.kind && a.density == b.density && a.has_col == b.has_col && (!a.has_col || eq3(a.col, b.col)) && a.wind[0] == b.wind[0] &&
           a.wind[1] == b.wind[1] && a.gust == b.gust && a.src_lava == b.src_lava && a.rise == b.rise && a.has_box == b.has_box &&
           (!a.has_box || (eq3(a.lo, b.lo) && eq3(a.hi, b.hi))) && a.keep == b.keep;
}
bool same(const Interior& a, const Interior& b) { return eq3(a.lo, b.lo) && eq3(a.hi, b.hi); }

bool near_place(const std::vector<std::vector<float>>& places, const float at[3]) {  // (written with three decimals: the same to the last one)
    return std::any_of(places.begin(), places.end(), [&](const std::vector<float>& p) {
        return std::fabs(p[0] - at[0]) < 0.0011f && std::fabs(p[1] - at[1]) < 0.0011f && std::fabs(p[2] - at[2]) < 0.0011f;
    });
}
bool same_surface(const Surface& a, const Surface& b) { return a.kind == b.kind && a.o_class == b.o_class && a.tex == b.tex; }

// the entry's line of one value ("sun", ...), else ""
std::string single_word(const Entry& e) {
    if (std::holds_alternative<SunTurn>(e)) return "sun";
    if (std::holds_alternative<Sky>(e)) return "sky";
    if (std::holds_alternative<Rain>(e)) return "rain";
    if (std::holds_alternative<SunRaysOff>(e)) return "sun_rays";
    if (std::holds_alternative<SunRaysStrength>(e)) return "sun_rays_strength";
    return {};
}

// what identifies a light's or an emit's line across layers
void name_line(Look::Line& ln, const auto& x, const float at[3]) {
    if (!x.id.empty()) ln.ids.push_back(x.id);
    ln.places.push_back({at[0], at[1], at[2]});
}

// Does the later layer's line `by` take the place of `line`?
bool replaces(const Look::Line& by, const Look::Line& line) {
    const Entry &a = by.entry, &b = line.entry;
    auto by_name = [&](const std::string& id, bool has_was, const float was[3]) {
        return (!id.empty() && std::find(line.ids.begin(), line.ids.end(), id) != line.ids.end()) || (has_was && near_place(line.places, was));
    };
    if (const auto* x = std::get_if<Light>(&a)) return std::holds_alternative<Light>(b) && by_name(x->id, x->has_was, x->was);
    if (const auto* x = std::get_if<Emit>(&a)) {
        const auto* y = std::get_if<Emit>(&b);
        return y != nullptr && emit_kind(*x) == emit_kind(*y) && x->o_class == y->o_class && by_name(x->id, x->has_was, x->was);
    }
    if (const auto* x = std::get_if<Surface>(&a)) return std::holds_alternative<Surface>(b) && same_surface(*x, std::get<Surface>(b));
    if (const auto* x = std::get_if<Particles>(&a)) return std::holds_alternative<Particles>(b) && x->kind == std::get<Particles>(b).kind;
    if (const auto* x = std::get_if<Interior>(&a)) return std::holds_alternative<Interior>(b) && same(*x, std::get<Interior>(b));
    if (const auto* x = std::get_if<NoAuto>(&a)) return std::holds_alternative<NoAuto>(b) && x->o_class == std::get<NoAuto>(b).o_class;
    if (const auto* x = std::get_if<InteriorSet>(&a)) return std::holds_alternative<InteriorSet>(b) && x->n == std::get<InteriorSet>(b).n;
    const std::string w = single_word(a);
    return !w.empty() && w == single_word(b);
}
bool removes(const Remove& r, const Look::Line& line) {
    const Entry& b = line.entry;
    auto target = [&] {
        if (!r.id.empty()) return std::find(line.ids.begin(), line.ids.end(), r.id) != line.ids.end();
        return !r.has_at || near_place(line.places, r.at);
    };
    if (r.word == "light") return std::holds_alternative<Light>(b) && target();
    if (r.word == "emit") {
        const auto* e = std::get_if<Emit>(&b);
        return e != nullptr && emit_kind(*e) == r.surface.kind && e->o_class == r.surface.o_class && target();
    }
    if (r.word == "emissive" || r.word == "material") return std::holds_alternative<Surface>(b) && same_surface(r.surface, std::get<Surface>(b));
    if (r.word == "particles") return std::holds_alternative<Particles>(b) && std::get<Particles>(b).kind == r.n;
    if (r.word == "noauto") return std::holds_alternative<NoAuto>(b) && std::get<NoAuto>(b).o_class == r.n;
    if (r.word == "interior_set") return std::holds_alternative<InteriorSet>(b) && std::get<InteriorSet>(b).n == r.n;
    if (r.word == "interior") return std::holds_alternative<Interior>(b) && same(std::get<Interior>(b), r.box);
    return r.word == single_word(b);
}
// the "remove" that keeps away what `line` had replaced
Remove remove_for(const Look::Line& line) {
    Remove r;
    r.word = single_word(line.entry);
    auto named = [&](const std::string& id, bool has_was, const float was[3]) {
        if (has_was) {
            r.has_at = true;
            std::copy(was, was + 3, r.at);
        } else {
            r.id = id;
        }
    };
    if (const auto* x = std::get_if<Light>(&line.entry)) {
        r.word = "light";
        named(x->id, x->has_was, x->was);
    } else if (const auto* e = std::get_if<Emit>(&line.entry)) {
        r.word = "emit";
        r.surface.kind = emit_kind(*e);
        r.surface.o_class = e->o_class;
        named(e->id, e->has_was, e->was);
    } else if (const auto* s = std::get_if<Surface>(&line.entry)) {
        r.word = s->type == MAT_EMISSIVE ? "emissive" : "material";
        r.surface = *s;
    } else if (const auto* p = std::get_if<Particles>(&line.entry)) {
        r.word = "particles";
        r.n = p->kind;
    } else if (const auto* b = std::get_if<Interior>(&line.entry)) {
        r.word = "interior";
        r.box = *b;
    } else if (const auto* o = std::get_if<NoAuto>(&line.entry)) {
        r.word = "noauto";
        r.n = o->o_class;
    } else if (const auto* i = std::get_if<InteriorSet>(&line.entry)) {
        r.word = "interior_set";
        r.n = i->n;
    }
    return r;
}
bool blank(const std::string& s) { return s.find_first_not_of(" \t") == std::string::npos; }
}  // namespace

bool same_look(const Surface& a, const Surface& b) {
    Surface c = b;
    c.kind = a.kind, c.o_class = a.o_class, c.tex = a.tex;
    return same(a, c);
}

const char* kind_name(int kind) { return kind >= 0 && kind < 5 ? kKinds[kind] : "?"; }
const char* material_name(int type) { return type >= 0 && type < MAT_COUNT ? kMats[type] : "?"; }
int material_type(const char* name) {
    for (int i = 0; i < MAT_COUNT; ++i)
        if (std::strcmp(name, kMats[i]) == 0) return i;
    return -1;
}
const MatParam* material_params(int type) { return kParams[std::clamp(type, 0, MAT_COUNT - 1)]; }
const char* particle_kind_name(int kind) { return kind >= 0 && kind < kPartKinds ? kPart[kind] : "?"; }

Entry parse_line(const std::string& text) {
    const char* line = text.c_str();
    if (line[0] == '#') return {};
    // (in the order rac1 tries them)
    if (float k = 1.0f; std::sscanf(line, "sun_rays_strength %f", &k) == 1) return SunRaysStrength{std::isfinite(k) ? std::clamp(k, 0.0f, 2.0f) : 1.0f};
    if (char w[8] = {}; std::sscanf(line, "sun_rays %7s", w) == 1) return SunRaysOff{std::strcmp(w, "off") == 0 || std::strcmp(w, "0") == 0};
    if (int c = 0; std::sscanf(line, "noauto %d", &c) == 1) return NoAuto{c};
    if (Particles p; parse_particles(line, p)) return p;
    if (Interior b; std::sscanf(line, "interior %f %f %f %f %f %f", &b.lo[0], &b.lo[1], &b.lo[2], &b.hi[0], &b.hi[1], &b.hi[2]) == 6) {
        for (int i = 0; i < 3; ++i)
            if (b.lo[i] > b.hi[i]) std::swap(b.lo[i], b.hi[i]);
        return b;
    }
    if (Emit e; parse_emit(line, e)) return e;
    if (Surface s; parse_surface(line, s)) return s;
    if (char w[8] = {}; std::sscanf(line, "rain %7s", w) == 1) return Rain{std::strcmp(w, "on") == 0 || std::strcmp(w, "1") == 0};
    if (Sky s; std::sscanf(line, "sky %f %f %f", &s.rgb[0], &s.rgb[1], &s.rgb[2]) == 3) {
        s.on = true;
        for (float& v : s.rgb) v = std::clamp(v, 0.0f, 2.0f);
        return s;
    }
    if (int n = 0; std::sscanf(line, "interior_set %d", &n) == 1) return InteriorSet{n};
    if (SunTurn s; std::sscanf(line, "sun %f %f", &s.az, &s.el) == 2) {
        s.on = true;
        s.el = std::clamp(s.el, 5.0f, 90.0f);
        return s;
    }
    Light l;
    int on = 1, at = 0, at9 = 0;
    const int got = std::sscanf(line, "light %f %f %f %f %f %f %f %f %f%n %d%n", &l.pos[0], &l.pos[1], &l.pos[2], &l.col[0], &l.col[1], &l.col[2],
                                &l.intensity, &l.radius, &l.flicker, &at9, &on, &at);
    if (got >= 9) {
        l.on = on != 0;
        parse_tail(line + (got >= 10 ? at : at9), l.id, l.has_was, l.was);
        return l;
    }
    if (Remove r; parse_remove(line, r)) return r;
    return {};
}

std::string format(const Entry& e) {
    return std::visit([](const auto& x) { return line_of(x); }, e);
}

void Look::read_layer(Layer& l, bool base, bool classes) {
    l.bytes.clear();
    l.lines.clear();
    std::ifstream in(l.file.path, std::ios::binary);
    l.exists = in.good() || l.file.text.has_value();
    if (!l.exists) return;
    if (in.good()) l.bytes.assign(std::istreambuf_iterator<char>(in), {});
    const std::string& from = l.file.text ? *l.file.text : l.bytes;  // (bytes: the file's still, so save() writes a text not saved yet)
    for (size_t at = 0; at < from.size();) {
        const size_t nl = from.find('\n', at);
        Line ln;
        ln.text = from.substr(at, nl == std::string::npos ? nl : nl - at);
        if (nl != std::string::npos) ln.end = "\n";
        while (!ln.text.empty() && ln.text.back() == '\r') {
            ln.text.pop_back();
            ln.end.insert(0, "\r");
        }
        at = nl == std::string::npos ? from.size() : nl + 1;
        ln.entry = parse_line(ln.text);
        if (base && std::holds_alternative<Remove>(ln.entry)) ln.entry = {};
        if (classes) {  // (every level's: the mobys' alone, the same class on every level)
            const auto* e = std::get_if<Emit>(&ln.entry);
            const auto* s = std::get_if<Surface>(&ln.entry);
            const auto* r = std::get_if<Remove>(&ln.entry);
            const bool ok = (e != nullptr && e->moby) || (s != nullptr && s->kind == 3) ||
                            (r != nullptr && (r->word == "emit" || r->word == "emissive" || r->word == "material") && r->surface.kind == 3);
            if (!ok) ln.entry = {};
        }
        if (std::holds_alternative<std::monostate>(ln.entry) && ln.text[0] != '#' && !blank(ln.text))
            notes.push_back(l.file.path + (classes ? ": a line not used (only moby emit / emissive / material lines are), kept as it is: "
                                                   : ": a line not understood, kept as it is: ") +
                            ln.text);
        if (const auto* x = std::get_if<Light>(&ln.entry)) name_line(ln, *x, x->pos);
        if (const auto* x = std::get_if<Emit>(&ln.entry)) name_line(ln, *x, x->off);
        l.lines.push_back(std::move(ln));
    }
    // an emissive line and a material line for the same texture: one entry, the material, with the emissive's strength and
    // threshold as its glow (a glow written on the material line itself wins; lava glows by itself)
    for (Line& e : l.lines) {
        const auto* es = std::get_if<Surface>(&e.entry);
        if (es == nullptr || es->type != MAT_EMISSIVE) continue;
        for (size_t j = 0; j < l.lines.size(); ++j) {
            auto* m = std::get_if<Surface>(&l.lines[j].entry);
            if (m == nullptr || m->type == MAT_EMISSIVE || m->type == MAT_LAVA || !same_surface(*m, *es)) continue;
            if (m->glow <= 0.0f) {
                m->glow = es->strength;
                m->glow_threshold = es->threshold;
            }
            e.folded_into = static_cast<int>(j);
            break;
        }
    }
}

std::vector<Look::Ref> Look::merge(std::vector<Layer>& stack) {
    std::vector<Ref> order;
    auto at = [&](const Ref& r) -> Line& { return stack[static_cast<size_t>(r.layer)].lines[static_cast<size_t>(r.line)]; };
    for (int k = 0; k < static_cast<int>(stack.size()); ++k) {
        Layer& l = stack[static_cast<size_t>(k)];
        for (int i = 0; i < static_cast<int>(l.lines.size()); ++i) {
            Line& ln = l.lines[static_cast<size_t>(i)];
            if (std::holds_alternative<std::monostate>(ln.entry) || ln.folded_into >= 0) continue;
            const auto* rm = std::get_if<Remove>(&ln.entry);
            const bool single = !single_word(ln.entry).empty();
            bool placed = false, found = false;
            for (size_t n = 0; n < order.size();) {
                Line& old = at(order[n]);
                const bool earlier = order[n].layer < k;
                if (!((earlier || single) && (rm != nullptr ? removes(*rm, old) : replaces(ln, old)))) {
                    ++n;
                    continue;
                }
                found = true;
                if (earlier) {
                    old.overridden = true;
                    ln.replaces = rm == nullptr;
                    ln.ids.insert(ln.ids.end(), old.ids.begin(), old.ids.end());
                    ln.places.insert(ln.places.end(), old.places.begin(), old.places.end());
                } else {  // (a second line of one value in the same file: the last one counts)
                    ln.replaces = ln.replaces || old.replaces;
                    old.folded_into = i;
                }
                if (rm == nullptr && !placed) {
                    order[n++] = Ref{k, i};
                    placed = true;
                } else {
                    order.erase(order.begin() + static_cast<ptrdiff_t>(n));
                }
            }
            if (rm == nullptr && !placed) order.push_back(Ref{k, i});
            const auto* x = std::get_if<Light>(&ln.entry);
            const auto* e = std::get_if<Emit>(&ln.entry);
            if (k > 0 && !found && (rm != nullptr || (x != nullptr && x->has_was) || (e != nullptr && e->has_was)))
                notes.push_back(l.file.path + (rm != nullptr ? ": nothing to remove: " : ": the light it replaces is not there, added: ") + ln.text);
        }
    }
    return order;
}

void Look::read(std::vector<File> level, std::vector<File> classes) {
    Look clear;
    clear.level_header = std::move(level_header);
    clear.classes_header = std::move(classes_header);
    *this = std::move(clear);
    auto load = [&](std::vector<File>& files, std::vector<Layer>& stack, bool cl) {
        for (File& f : files) {
            Layer l;
            l.file = std::move(f);
            read_layer(l, stack.empty(), cl);
            stack.push_back(std::move(l));
        }
    };
    load(classes, classes_, true);
    classes_order_ = merge(classes_);
    load(level, level_, false);
    for (const Layer& l : level_)
        for (const Line& ln : l.lines) folded += ln.folded_into >= 0 && std::holds_alternative<Surface>(ln.entry) ? 1 : 0;
    for (const Ref& r : merge(level_)) {
        Line& ln = level_[static_cast<size_t>(r.layer)].lines[static_cast<size_t>(r.line)];
        ln.live = true;
        auto add = [&](auto& list, auto x) {
            x.src = Src{false, r.layer, r.line};
            list.push_back(std::move(x));
        };
        if (const auto* x = std::get_if<Light>(&ln.entry)) add(lights, *x);
        else if (const auto* e = std::get_if<Emit>(&ln.entry)) add(emits, *e);
        else if (const auto* s = std::get_if<Surface>(&ln.entry)) add(surfaces, *s);
        else if (const auto* p = std::get_if<Particles>(&ln.entry)) add(particles, *p);
        else if (const auto* b = std::get_if<Interior>(&ln.entry)) add(interiors, *b);
        else if (const auto* n = std::get_if<InteriorSet>(&ln.entry)) interior_sets.push_back(n->n);
        else if (const auto* o = std::get_if<NoAuto>(&ln.entry)) noauto.push_back(o->o_class);
        else if (const auto* u = std::get_if<SunTurn>(&ln.entry)) sun = *u;
        else if (const auto* k = std::get_if<Sky>(&ln.entry)) sky = *k;
        else if (const auto* w = std::get_if<Rain>(&ln.entry)) rain = w->on;
        else if (const auto* f = std::get_if<SunRaysOff>(&ln.entry)) sun_rays_off = f->off;
        else if (const auto* t = std::get_if<SunRaysStrength>(&ln.entry)) sun_rays_strength = t->k;
    }
}

Look::Applied Look::apply_classes(const std::vector<int>& on_level) {
    Applied a;
    for (const Ref& r : classes_order_) {
        Line& ln = classes_[static_cast<size_t>(r.layer)].lines[static_cast<size_t>(r.line)];
        ln.live = false;
        const auto* e = std::get_if<Emit>(&ln.entry);
        const auto* s = std::get_if<Surface>(&ln.entry);
        if (e == nullptr && s == nullptr) continue;
        if (!std::binary_search(on_level.begin(), on_level.end(), e != nullptr ? e->o_class : s->o_class)) {
            ++a.skipped;
            continue;
        }
        if (e != nullptr) {  // (the level's own lines for the class win, all of the file's for it aside)
            if (std::any_of(emits.begin(), emits.end(), [&](const Emit& c) { return !c.global && c.moby && c.o_class == e->o_class; })) continue;
            Emit c = *e;
            c.global = true;
            c.src = Src{true, r.layer, r.line};
            emits.push_back(std::move(c));
            ++a.emits;
        } else {
            if (std::any_of(surfaces.begin(), surfaces.end(), [&](const Surface& c) { return !c.global && same_surface(c, *s); })) continue;
            Surface c = *s;
            c.global = true;
            c.src = Src{true, r.layer, r.line};
            surfaces.push_back(c);
            ++a.surfaces;
        }
        ln.live = true;
    }
    return a;
}

void Look::unapply_classes() {
    std::erase_if(emits, [](const Emit& c) { return c.global; });
    std::erase_if(surfaces, [](const Surface& c) { return c.global; });
    for (Layer& l : classes_)
        for (Line& ln : l.lines) ln.live = false;
}

std::string Look::edited_text(bool classes) const {
    Look copy = *this;
    std::string text;
    copy.save_stack(classes ? copy.classes_ : copy.level_, classes, &text);
    return text;
}

bool Look::save_stack(std::vector<Layer>& stack, bool classes, std::string* text) {
    auto write_line = [text](const Entry& entry) {
        if (text) {
            if (auto l = std::get_if<Light>(&entry)) return line_of(*l, true);
            if (auto e = std::get_if<Emit>(&entry)) return line_of(*e, true);
            if (auto s = std::get_if<Surface>(&entry)) return line_of(*s, true);
        }
        return format(entry);
    };
    auto comment = [text](const Line& line) -> std::string {
        const auto at = line.text.find('#');
        return text && at != std::string::npos ? line.text.substr(at) : "";
    };
    if (stack.empty()) return true;
    // (only a moby's line can be every level's)
    auto here = [&](const auto& x) {
        using T = std::decay_t<decltype(x)>;
        if constexpr (std::is_same_v<T, Emit>) return x.on && (x.global && x.moby) == classes;
        else if constexpr (std::is_same_v<T, Surface>) return (x.global && x.kind == 3) == classes;
        else if constexpr (std::is_same_v<T, Particles>) return x.on && !classes;
        else return !classes;
    };
    std::vector<bool> c_light(lights.size()), c_emit(emits.size()), c_surf(surfaces.size()), c_part(particles.size()), c_box(interiors.size()),
        c_set(interior_sets.size()), c_off(noauto.size());
    bool d_sun = false, d_sky = false, d_rain = false, d_rays = false, d_strength = false;  // (the values that have their line)
    bool ok = true;

    for (size_t k = 0; k < stack.size(); ++k) {
        Layer& l = stack[k];
        std::vector<Line> out;
        std::vector<int> moved(l.lines.size(), -1);  // (an old line's place in the new file)
        std::vector<bool> rewritten(l.lines.size());  // (edited or gone)
        // a line's entry as it is now in its list (the first one that came from it), or null
        auto claim = [&](auto& list, std::vector<bool>& claimed, size_t i) -> decltype(list.data()) {
            for (size_t n = 0; n < list.size(); ++n)
                if (!claimed[n] && list[n].src == Src{classes, static_cast<int>(k), static_cast<int>(i)} && here(list[n])) {
                    claimed[n] = true;
                    return &list[n];
                }
            return nullptr;
        };
        struct Relink { int* line; int to; };
        std::vector<Relink> relink;
        auto keep_line = [&](size_t i, Line ln) {
            moved[i] = static_cast<int>(out.size());
            out.push_back(std::move(ln));
        };
        // `now`: the value the line has to say (null: gone)
        auto put = [&](size_t i, const Entry* now, bool unchanged) {
            Line ln = l.lines[i];
            if (now != nullptr && unchanged) return keep_line(i, std::move(ln));
            rewritten[i] = true;
            if (now != nullptr) {
                const auto note = comment(ln);
                ln.text = write_line(*now);
                if (!note.empty()) ln.text += "  " + note;
                ln.entry = *now;
                return keep_line(i, std::move(ln));
            }
            if (!ln.replaces) {
                if (auto note = comment(ln); !note.empty()) {
                    Line kept;
                    kept.text = note;
                    kept.end = ln.end;
                    out.push_back(std::move(kept));
                }
                return;
            }
            const Remove r = remove_for(ln);
            Line rl;
            rl.text = format(r);
            rl.end = ln.end;
            rl.entry = r;
            out.push_back(std::move(rl));
        };
        auto listed = [&](size_t i, auto& list, std::vector<bool>& claimed, const auto& read) {
            auto* x = claim(list, claimed, i);
            if (x == nullptr) return put(i, nullptr, false);
            const Entry e = *x;
            put(i, &e, same(*x, read));
            relink.push_back({&x->src.line, moved[i]});
        };
        auto number = [&](size_t i, const std::vector<int>& list, std::vector<bool>& claimed, int v) {
            for (size_t n = 0; n < list.size(); ++n)
                if (!claimed[n] && list[n] == v) {
                    claimed[n] = true;
                    return put(i, &l.lines[i].entry, true);
                }
            put(i, nullptr, false);
        };
        for (size_t i = 0; i < l.lines.size(); ++i) {
            const Line& ln = l.lines[i];
            if (!ln.live) {  // (a comment, a line of a later layer's, of another level's class: as it is)
                keep_line(i, ln);
            } else if (const auto* x = std::get_if<Light>(&ln.entry)) {
                listed(i, lights, c_light, *x);
            } else if (const auto* e = std::get_if<Emit>(&ln.entry)) {
                listed(i, emits, c_emit, *e);
            } else if (const auto* s = std::get_if<Surface>(&ln.entry)) {
                listed(i, surfaces, c_surf, *s);
            } else if (const auto* p = std::get_if<Particles>(&ln.entry)) {
                listed(i, particles, c_part, *p);
            } else if (const auto* b = std::get_if<Interior>(&ln.entry)) {
                listed(i, interiors, c_box, *b);
            } else if (const auto* n = std::get_if<InteriorSet>(&ln.entry)) {
                number(i, interior_sets, c_set, n->n);
            } else if (const auto* o = std::get_if<NoAuto>(&ln.entry)) {
                number(i, noauto, c_off, o->o_class);
            } else if (const auto* u = std::get_if<SunTurn>(&ln.entry)) {
                const Entry now = sun;
                put(i, sun.on ? &now : nullptr, sun.az == u->az && sun.el == u->el);
                d_sun = true;
            } else if (const auto* y = std::get_if<Sky>(&ln.entry)) {
                const Entry now = sky;
                put(i, sky.on ? &now : nullptr, eq3(sky.rgb, y->rgb));
                d_sky = true;
            } else if (const auto* w = std::get_if<Rain>(&ln.entry)) {
                const Entry now = Rain{rain};
                put(i, rain || ln.replaces || w->on == rain ? &now : nullptr, w->on == rain);
                d_rain = true;
            } else if (const auto* f = std::get_if<SunRaysOff>(&ln.entry)) {
                const Entry now = SunRaysOff{sun_rays_off};
                put(i, sun_rays_off || ln.replaces || f->off == sun_rays_off ? &now : nullptr, f->off == sun_rays_off);
                d_rays = true;
            } else if (const auto* t = std::get_if<SunRaysStrength>(&ln.entry)) {
                const Entry now = SunRaysStrength{sun_rays_strength};
                put(i, sun_rays_strength != 1.0f || ln.replaces || t->k == sun_rays_strength ? &now : nullptr, t->k == sun_rays_strength);
                d_strength = true;
            }
        }
        // the lines said by another that was edited (an emissive by its material: the glow is on the material's line now)
        for (size_t i = l.lines.size(); i-- > 0;) {
            const int m = l.lines[i].folded_into;
            if (m < 0 || !rewritten[static_cast<size_t>(m)] || moved[i] < 0) continue;
            rewritten[i] = true;  // (and the ones it stood for)
            const int gone = moved[i];
            if (auto note = comment(out[static_cast<size_t>(gone)]); !note.empty()) {
                auto& line = out[static_cast<size_t>(gone)];
                line.text = note;
                line.entry = {};
                line.folded_into = -1;
                line.live = false;
                continue;
            }
            out.erase(out.begin() + gone);
            moved[i] = -1;
            for (int& v : moved) v -= v > gone ? 1 : 0;
            for (Relink& r : relink) r.to -= r.to > gone ? 1 : 0;
        }
        for (Line& ln : out)
            if (ln.folded_into >= 0) ln.folded_into = moved[static_cast<size_t>(ln.folded_into)];
        for (const Relink& r : relink) *r.line = r.to;
        if (classes) {
            std::erase_if(classes_order_, [&](const Ref& r) { return r.layer == static_cast<int>(k) && moved[static_cast<size_t>(r.line)] < 0; });
            for (Ref& r : classes_order_)
                if (r.layer == static_cast<int>(k)) r.line = moved[static_cast<size_t>(r.line)];
        }
        l.lines = std::move(out);
    }

    // the entries made since: to the base file, after its lines (the sun rays' under the sun; above(): the exception)
    Layer& base = stack[0];
    const std::string eol = base.lines.empty() || base.lines[0].end.empty() ? "\n" : base.lines[0].end;
    auto fresh = [&](Entry e) {
        if (!base.exists && base.lines.empty()) {  // (a file made: its header first)
            const std::string& h = classes ? classes_header : level_header;
            for (size_t at = 0, nl; at < h.size() && (nl = h.find('\n', at)) != std::string::npos; at = nl + 1) {
                Line c;
                c.text = h.substr(at, nl - at);
                c.end = eol;
                base.lines.push_back(std::move(c));
            }
        }
        if (!base.lines.empty() && base.lines.back().end.empty()) base.lines.back().end = eol;
        Line ln;
        ln.text = write_line(e);
        ln.end = eol;
        ln.entry = std::move(e);
        ln.live = true;
        return ln;
    };
    // a line put in: the entries after it a line further down
    auto insert = [&](size_t layer, size_t at, Line ln) {
        Layer& l = stack[layer];
        l.lines.insert(l.lines.begin() + static_cast<ptrdiff_t>(at), std::move(ln));
        auto shift = [&](auto& list) {
            for (auto& x : list)
                if (x.src.classes == classes && x.src.layer == static_cast<int>(layer) && x.src.line >= static_cast<int>(at)) ++x.src.line;
        };
        shift(lights);
        shift(emits);
        shift(surfaces);
        shift(particles);
        shift(interiors);
        if (classes)
            for (Ref& r : classes_order_)
                if (r.layer == static_cast<int>(layer) && r.line >= static_cast<int>(at)) ++r.line;
        for (Line& x : l.lines)
            if (x.folded_into >= static_cast<int>(at)) ++x.folded_into;
    };
    // a layer above the base may remove or replace what the new entry says: it goes after that line then, or it would be gone when read
    auto above = [&](const Entry& e) {
        Line ln;
        ln.text = write_line(e);
        ln.entry = e;
        ln.live = true;
        if (const auto* x = std::get_if<Light>(&e)) name_line(ln, *x, x->pos);
        if (const auto* x = std::get_if<Emit>(&e)) name_line(ln, *x, x->off);
        for (size_t k = stack.size(); k-- > 1;)
            for (size_t i = stack[k].lines.size(); i-- > 0;) {
                Line& by = stack[k].lines[i];
                const auto* rm = std::get_if<Remove>(&by.entry);
                if (!(rm != nullptr ? removes(*rm, ln) : replaces(by, ln))) continue;
                if (by.end.empty()) by.end = eol;
                ln.end = by.end;
                insert(k, i + 1, std::move(ln));
                return Ref{static_cast<int>(k), static_cast<int>(i) + 1};
            }
        return Ref{};
    };
    auto append = [&](Entry e) {
        if (const Ref r = above(e); r.layer >= 0) return r;
        Line ln = fresh(std::move(e));
        base.lines.push_back(std::move(ln));
        return Ref{0, static_cast<int>(base.lines.size()) - 1};
    };
    auto under_sun = [&](Entry e) {
        if (above(e).layer >= 0) return;
        Line ln = fresh(std::move(e));
        size_t at = base.lines.size();
        for (size_t i = 0; i < base.lines.size(); ++i)
            if (base.lines[i].live && std::holds_alternative<SunTurn>(base.lines[i].entry)) at = i + 1;
        while (at < base.lines.size() && (std::holds_alternative<SunRaysOff>(base.lines[at].entry) || std::holds_alternative<SunRaysStrength>(base.lines[at].entry))) ++at;
        insert(0, at, std::move(ln));
    };
    auto append_new = [&](auto& list, const std::vector<bool>& claimed) {
        for (size_t n = 0; n < list.size(); ++n)
            if (!claimed[n] && here(list[n])) {
                const Ref at = append(list[n]);
                list[n].src = Src{classes, at.layer, at.line};
                if (classes) classes_order_.push_back(at);
            }
    };
    if (!classes) {
        if (sun.on && !d_sun) append(sun);
        if (sun_rays_off && !d_rays) under_sun(SunRaysOff{true});
        if (sun_rays_strength != 1.0f && !d_strength) under_sun(SunRaysStrength{sun_rays_strength});
        for (size_t n = 0; n < interior_sets.size(); ++n)
            if (!c_set[n]) append(InteriorSet{interior_sets[n]});
    }
    append_new(emits, c_emit);
    if (!classes) {
        if (rain && !d_rain) append(Rain{true});
        if (sky.on && !d_sky) append(sky);
    }
    append_new(surfaces, c_surf);
    if (!classes) {
        append_new(interiors, c_box);
        for (size_t n = 0; n < noauto.size(); ++n)
            if (!c_off[n]) append(NoAuto{noauto[n]});
        append_new(lights, c_light);
        append_new(particles, c_part);
    }

    for (Layer& l : stack) {
        std::string bytes;
        for (const Line& ln : l.lines) bytes += ln.text + ln.end;
        if (text) {
            *text = std::move(bytes);
            return true;
        }
        if (bytes == l.bytes) continue;
        std::error_code ec;
        const std::filesystem::path p(l.file.path);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        f.close();
        if (!f) {
            notes.push_back(l.file.path + ": not written");
            ok = false;
            continue;
        }
        l.exists = true;
        l.bytes = std::move(bytes);
        notes.push_back(l.file.path + " written");
    }
    return ok;
}

bool Look::save() {
    const bool a = save_stack(level_, false);
    return save_stack(classes_, true) && a;
}

}  // namespace rac::look
