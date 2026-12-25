// rac::look: the same lists as rac1's reader, in the same order; files saved line by line; the mods' layers.
#include <rac/look/look.h>

#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>

#include "rac1_reference.h"

namespace fs = std::filesystem;
using rac::look::Look;
namespace {
int fails = 0, checks = 0, skipped = 0;
void check(bool ok, const std::string& what) {
    ++checks;
    if (ok) return;
    ++fails;
    std::cout << "FAIL: " << what << "\n";
}
std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void spit(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
bool f3(const float* a, const float* b) { return std::memcmp(a, b, 12) == 0; }

// the lists, field by field, in their order
// (`saved`: both read from a file written; an aim is made a unit again at each read, so rac1's, written once more than ours, may be
// one off in its last decimals)
std::string differ(const Look& n, bool saved = false) {
    auto same_aim = [&](const float* a, const float* b) {
        for (int k = 0; k < 3; ++k)
            if (a[k] != b[k] && !(saved && std::fabs(a[k] - b[k]) < 0.0021f)) return false;
        return true;
    };
    std::ostringstream o;
    auto size = [&](const char* w, size_t a, size_t b) {
        if (a != b) o << w << " " << a << " against rac1's " << b << "; ";
        return std::min(a, b);
    };
    auto bad = [&](const char* w, size_t i) { o << w << " " << i << "; "; };
    for (size_t i = 0; i < size("lights", n.lights.size(), ref::g_user.size()); ++i) {
        const auto& a = n.lights[i];
        const auto& b = ref::g_user[i];
        if (!f3(a.pos, b.pos) || !f3(a.col, b.col) || a.intensity != b.intensity || a.radius != b.radius || a.flicker != b.flicker || a.on != b.on) bad("light", i);
    }
    for (size_t i = 0; i < size("emits", n.emits.size(), ref::g_class_lights.size()); ++i) {
        const auto& a = n.emits[i];
        const auto& b = ref::g_class_lights[i];
        if (a.moby != b.moby || a.shrub != b.shrub || a.o_class != b.o_class || !f3(a.off, b.off) || !f3(a.col, b.col) || a.intensity != b.intensity ||
            a.radius != b.radius || a.flicker != b.flicker || a.down != b.down || a.on != b.on || a.joint != b.joint || !same_aim(a.aim, b.aim) || a.cone != b.cone ||
            a.global != b.global)
            bad("emit", i);
    }
    for (size_t i = 0; i < size("surfaces", n.surfaces.size(), ref::g_emissive_list.size()); ++i) {
        const auto& a = n.surfaces[i];
        const auto& b = ref::g_emissive_list[i];
        if (a.kind != b.kind || a.o_class != b.o_class || a.tex != b.tex || a.strength != b.strength || a.threshold != b.threshold || a.type != b.type ||
            !f3(a.p, b.p) || a.glow != b.glow || (a.glow > 0.0f && a.glow_threshold != b.glow_threshold) || a.px_rough != b.px_rough ||
            a.px_strength != b.px_strength || a.px_coat != b.px_coat || a.global != b.global)
            bad("surface", i);
    }
    for (size_t i = 0; i < size("particles", n.particles.size(), ref::g_particles.size()); ++i) {
        const auto& a = n.particles[i];
        const auto& b = ref::g_particles[i];
        if (a.kind != b.kind || a.density != b.density || a.has_col != b.has_col || !f3(a.col, b.col) || a.wind[0] != b.wind[0] || a.wind[1] != b.wind[1] ||
            a.gust != b.gust || a.src_lava != b.src_lava || a.rise != b.rise || a.has_box != b.has_box || !f3(a.lo, b.lo) || !f3(a.hi, b.hi) || a.keep != b.keep)
            bad("particles", i);
    }
    for (size_t i = 0; i < size("interiors", n.interiors.size(), ref::g_interiors.size()); ++i)
        if (!f3(n.interiors[i].lo, ref::g_interiors[i].lo) || !f3(n.interiors[i].hi, ref::g_interiors[i].hi)) bad("interior", i);
    if (n.interior_sets != ref::g_interior_sets) o << "interior sets; ";
    if (n.noauto != ref::g_user_noauto) o << "noauto; ";
    if (n.sun.on != ref::g_sun_file.on || n.sun.az != ref::g_sun_file.az || n.sun.el != ref::g_sun_file.el) o << "sun; ";
    if (n.sky.on != ref::g_sky_file || (n.sky.on && !f3(n.sky.rgb, ref::g_sky))) o << "sky; ";
    if (n.rain != ref::g_rain || n.sun_rays_off != ref::g_sun_rays_off || n.sun_rays_strength != ref::g_sun_rays_strength) o << "rain / rays; ";
    return o.str();
}
void read_both(Look& n, const fs::path& level, const fs::path& classes, const std::vector<int>& on) {
    ref::g_level_file = level.string();
    ref::g_classes_file = classes.string();
    ref::g_on_level = on;
    ref::user_load(1);
    n.read({{"shipped", level.string()}}, {{"shipped", classes.string()}});
    n.apply_classes(on);
}
std::vector<int> moby_classes(const std::string& text) {
    std::vector<int> v;
    std::istringstream in(text);
    for (std::string w, l; std::getline(in, l);) {
        int c = 0;
        if (std::sscanf(l.c_str(), "%*s moby %d", &c) == 1) v.push_back(c);
    }
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

// The same edits made to both, saved by both: rac1's reader finds the same lists in the two results.
template <class L, class E, class S, class P>
void edit(L& lights, E& emits, S& surf, P& parts, std::mt19937& r) {
    auto pick = [&](size_t n) { return static_cast<size_t>(r() % n); };
    if (!lights.empty()) lights[pick(lights.size())].intensity = 2.25f;
    if (lights.size() > 2) lights.erase(lights.begin() + static_cast<ptrdiff_t>(pick(lights.size())));
    typename L::value_type l;
    l.pos[0] = 12.5f;
    lights.push_back(l);
    if (!emits.empty()) emits[pick(emits.size())].radius = 3.5f;
    if (emits.size() > 2) emits.erase(emits.begin() + static_cast<ptrdiff_t>(pick(emits.size())));
    if (emits.size() > 1) emits[pick(emits.size())].on = false;
    for (auto& e : emits)
        if (e.moby && r() % 4 == 0) e.global = !e.global;
    if (!surf.empty()) surf[pick(surf.size())].glow = 0.75f;
    if (!surf.empty()) {
        auto& e = surf[pick(surf.size())];
        e.px_rough = 0.25f;
        e.px_coat = 0.5f;
    }
    if (surf.size() > 2) surf.erase(surf.begin() + static_cast<ptrdiff_t>(pick(surf.size())));
    for (auto& e : surf)
        if (e.kind == 3 && r() % 6 == 0) e.global = !e.global;
    typename S::value_type s;
    s.kind = 3;
    s.o_class = 7777;
    s.type = 1;
    s.p[0] = 0.5f;
    s.global = true;
    surf.push_back(s);
    if (!parts.empty()) parts[0].gust = 0.5f;
}
// every line as Save writes it: rac1's Save rounds every entry's numbers, edited or not, rac::look's only the edited ones
std::string rounded(const std::string& text) {
    std::istringstream in(text);
    std::string out;
    for (std::string l; std::getline(in, l);) {
        while (!l.empty() && l.back() == '\r') l.pop_back();
        const std::string w = rac::look::format(rac::look::parse_line(l));
        out += (w.empty() ? l : w) + "\n";
    }
    return out;
}
void against_rac1(const fs::path& dir, const std::string& level, const std::string& classes, const std::string& name, unsigned seed) {
    std::vector<int> on = moby_classes(classes);
    for (int half = 0; half < 2; ++half) {
        if (half == 1) std::erase_if(on, [](int c) { return c % 2 != 0; });
        const fs::path l = dir / "new/level.txt", c = dir / "new/classes.txt";
        spit(l, level);
        spit(c, classes);
        Look n;
        read_both(n, l, c, on);
        std::string d = differ(n);
        check(d.empty(), name + ": read: " + d);
        n.unapply_classes();
        ref::classes_unapply();
        n.apply_classes(on);
        ref::classes_apply();
        d = differ(n);
        check(d.empty(), name + ": every level's lines again: " + d);
        check(n.save() && slurp(l) == level && slurp(c) == classes, name + ": saved without an edit, not the same bytes");
        // the same edits. Not where classes.txt has an emissive line folded into its material: rac1 leaves that line in the file
        // when the material is deleted, and the glow comes back alone at the next read (rac::look takes both away: layers())
        bool folds = false;
        for (const auto& ln : n.classes_layers()[0].lines) folds = folds || ln.folded_into >= 0;
        if (folds) {
            ++skipped;
            continue;
        }
        const fs::path l2 = dir / "old/level.txt", c2 = dir / "old/classes.txt";
        for (const fs::path& p : {l, l2}) spit(p, rounded(level));
        for (const fs::path& p : {c, c2}) spit(p, rounded(classes));
        std::mt19937 r1(seed), r2(seed);
        read_both(n, l2, c2, on);
        n.read({{"", l.string()}}, {{"", c.string()}});
        n.apply_classes(on);
        edit(n.lights, n.emits, n.surfaces, n.particles, r1);
        edit(ref::g_user, ref::g_class_lights, ref::g_emissive_list, ref::g_particles, r2);
        n.sun_rays_off = ref::g_sun_rays_off = seed % 2 != 0;
        n.sun_rays_strength = ref::g_sun_rays_strength = 0.75f;
        n.rain = ref::g_rain = seed % 3 == 0;
        check(n.save(), name + ": save");
        ref::mrp_user_lights_save();
        const std::string once_l = slurp(l), once_c = slurp(c);
        check(n.save() && slurp(l) == once_l && slurp(c) == once_c, name + ": a second save changes the file");
        Look back;
        read_both(back, l2, c2, on);  // (what rac1 saved, read by rac1 ...)
        back.read({{"", l.string()}}, {{"", c.string()}});  // (... against what rac::look saved)
        back.apply_classes(on);
        d = differ(back, true);
        check(d.empty(), name + ": edited and saved, against rac1's own save: " + d);
        if (!d.empty()) std::cout << "=== ours\n" << slurp(l) << "=== every level's\n" << slurp(c) << "=== rac1's\n" << slurp(l2) << "=== every level's\n" << slurp(c2);
    }
}

std::string random_file(std::mt19937& r, bool classes) {
    const char* kinds[] = {"tie", "shrub", "moby", "tfrag", "surface", "tree"};
    const char* types[] = {"metal", "wet", "puddle", "lava", "water", "mud", "quicksand", "grass", "emissive", "gold"};
    const char* parts[] = {"dust", "ash", "embers", "fireflies", "motes", "rain", "snow", "fog"};
    auto num = [&] {
        char b[32];
        std::snprintf(b, sizeof b, r() % 3 != 0 ? "%.3f" : "%g", (static_cast<int>(r() % 4000) - 1000) / 300.0);
        return std::string(b);
    };
    auto nums = [&](int n) {
        std::string s;
        while (n-- > 0) s += " " + num();
        return s;
    };
    std::ostringstream o;
    const std::string eol = r() % 2 != 0 ? "\n" : "\r\n";
    for (int i = 0, n = 5 + static_cast<int>(r() % 30); i < n; ++i) {
        const std::string k = classes && r() % 5 != 0 ? "moby" : kinds[r() % 6];
        const std::string cls = " " + std::to_string(r() % 4), tex = " tex " + std::to_string(r() % 3);
        switch (r() % (classes ? 5 : 16)) {
        case 0: o << "emit " << k << cls << nums(8 + static_cast<int>(r() % 3)) << (r() % 3 == 0 ? " aim" + nums(4) : "") << (r() % 3 == 0 ? "  joint 4" : ""); break;
        case 1: o << "emissive " << k << cls << tex << nums(static_cast<int>(r() % 3)); break;
        case 2:
        case 3: o << "material " << k << cls << tex << " " << types[r() % 10] << nums(static_cast<int>(r() % 4)) << (r() % 3 == 0 ? "  pixel" + nums(1 + static_cast<int>(r() % 3)) : "") << (r() % 3 == 0 ? "  glow" + nums(1 + static_cast<int>(r() % 2)) : ""); break;
        case 4: o << (r() % 2 != 0 ? "# a comment, light 1 2 3" : ""); break;
        case 5:
        case 6: o << "light" << nums(9) << (r() % 4 != 0 ? " " + std::to_string(r() % 2) : ""); break;
        case 7: o << "light" << nums(5); break;
        case 8: o << "particles " << parts[r() % 8] << nums(1) << (r() % 2 != 0 ? nums(3) : "") << (r() % 2 != 0 ? " wind" + nums(2) : "") << (r() % 3 == 0 ? " source lava rise 1.5" : "") << (r() % 3 == 0 ? " box" + nums(6) : "") << (r() % 4 == 0 ? " keep" : ""); break;
        case 9: o << "sun" << nums(2); break;
        case 10: o << "sun_rays " << (r() % 2 != 0 ? "off" : "on"); break;
        case 11: o << "sun_rays_strength" << nums(1); break;
        case 12: o << "sky" << nums(3); break;
        case 13: o << "rain " << (r() % 2 != 0 ? "on" : "off"); break;
        case 14: o << "interior" << nums(6); break;
        default: o << (r() % 2 != 0 ? "noauto" : "interior_set") << cls; break;
        }
        if (i + 1 < n || r() % 4 != 0) o << eol;
    }
    return o.str();
}

void layers(const fs::path& dir) {
    const std::string base =
        "# the yard\nsun 10 40\nlight 1 2 3  1 1 1  1 8 0 1\nlight 4 5 6  1 1 1  1 8 0 1  id gate\nlight 7 8 9  1 1 1  1 8 0 1\n"
        "emit tie 5  0 0 1  1 1 1  1 4 0 0\nemit tie 5  0 0 2  1 1 1  1 4 0 0\nmaterial tie 5 tex 1 metal 0.5 1\nemissive tie 6 tex 0 1 0\n"
        "particles embers 1\nparticles embers 2  source lava\nparticles ash 1\nrain on\nnoauto 9\ninterior 0 0 0  5 5 5\n";
    const std::string a =
        "light 1.5 2 3  1 0 0  1 8 0 1  was 1 2 3\nlight 4 5 7  0 1 0  1 8 0 1  id gate\nlight 50 0 0  1 1 1  1 8 0 1  id mine\n"
        "emit tie 5  0 0 2.5  1 0 0  1 4 0 0  was 0 0 2\nemissive tie 5 tex 1 2 0\nparticles embers 3\nremove noauto 9\nrain off\nsun 90 30\n"
        "remove light 100 100 100\n";
    const std::string b = "light 9 9 9  0 0 1  1 8 0 1  was 1 2 3\nremove light 7 8 9\nremove light id mine\nremove emit tie 5\nremove interior 0 0 0 5 5 5\nremove material tie 6 tex 0\nremove sun\n";
    const fs::path pb = dir / "l/base.txt", pa = dir / "l/a.txt", p2 = dir / "l/b.txt", pc = dir / "l/classes.txt", pn = dir / "l/none.txt";
    const std::string classes = "emit moby 806  0 0 1  1 1 1  1 5 0 0\nmaterial moby 806 tex 0 metal 0.5 1\nemit moby 900  0 0 1  1 1 1  1 5 0 0\n";
    const std::string classes_a = "material moby 806 tex 0 wet\nremove emit moby 900\n";
    const fs::path pca = dir / "l/classes_a.txt";
    auto reset = [&] {
        spit(pb, base);
        spit(pa, a);
        spit(p2, b);
        spit(pc, classes);
        spit(pca, classes_a);
        fs::remove(pn);
    };
    reset();
    Look n;
    n.read({{"shipped", pb.string()}, {"none", pn.string()}, {"a", pa.string()}}, {{"shipped", pc.string()}, {"a", pca.string()}});
    const auto ap = n.apply_classes({806, 900});
    check(n.lights.size() == 4 && n.lights[0].pos[0] == 1.5f && n.lights[1].pos[2] == 7.0f && n.lights[2].pos[0] == 7.0f && n.lights[3].id == "mine", "a layer's lights, in the places of those they replace");
    check(n.emits.size() == 3 && n.emits[0].off[2] == 1.0f && n.emits[1].off[2] == 2.5f && n.emits[2].o_class == 806, "a layer's emit by its place; remove in every level's");
    check(n.surfaces.size() == 3 && n.surfaces[0].type == rac::look::MAT_EMISSIVE && n.surfaces[0].strength == 2.0f && n.surfaces[2].type == rac::look::MAT_WET, "emissive in the material's place");
    check(n.particles.size() == 2 && n.particles[0].density == 3.0f && n.particles[1].kind == rac::look::kPartAsh, "a layer's particles for all of the kind");
    check(!n.rain && n.noauto.empty() && n.sun.az == 90.0f && n.interiors.size() == 1, "one value lines and removes");
    check(ap.emits == 1 && ap.surfaces == 1, "every level's counted");
    check(n.notes.size() == 1 && n.notes[0].find("nothing to remove") != std::string::npos, "a remove of nothing said");
    check(n.save() && slurp(pb) == base && slurp(pa) == a && slurp(pc) == classes && slurp(pca) == classes_a && !fs::exists(pn), "layers saved without an edit");
    // edits go to the file an entry came from; one deleted that had replaced the base's becomes its remove
    n.lights[0].radius = 5.0f;
    n.lights[2].radius = 6.0f;
    n.lights.erase(n.lights.begin() + 1);
    n.surfaces.erase(n.surfaces.begin());
    n.sun.on = false;
    rac::look::Light l;
    n.lights.push_back(l);
    check(n.save(), "save with layers");
    const std::string sa = slurp(pa), sb = slurp(pb);
    check(sa.find("light 1.500 2.000 3.000  1.000 0.000 0.000  1.000 5.000 0.000 1  was 1.000 2.000 3.000\nremove light id gate\n") == 0, "the mod's file: " + sa);
    check(sa.find("remove emissive tie 5 tex 1\n") != std::string::npos && sa.find("remove sun\n") != std::string::npos, "removes for a surface and the sun");
    check(sb.find("light 1 2 3  1 1 1  1 8 0 1\nlight 4 5 6  1 1 1  1 8 0 1  id gate\nlight 7.000 8.000 9.000  1.000 1.000 1.000  1.000 6.000 0.000 1\n") != std::string::npos, "the base's file: " + sb);
    const std::vector<rac::look::Light> kept = n.lights;
    n.read({{"shipped", pb.string()}, {"none", pn.string()}, {"a", pa.string()}}, {});
    check(n.lights.size() == kept.size() && n.lights[0].radius == 5.0f && n.surfaces.size() == 1 && !n.sun.on, "read again after the save");
    // a second mod over the first: by the place the first one's light had in the base
    reset();
    n.read({{"shipped", pb.string()}, {"a", pa.string()}, {"b", p2.string()}}, {});
    check(n.lights.size() == 2 && n.lights[0].pos[0] == 9.0f && n.lights[1].id == "gate" && n.emits.empty() && n.interiors.empty() && n.surfaces.size() == 1 && !n.sun.on, "two layers");
    for (const std::string& s : n.notes) check(s.find("100 100 100") != std::string::npos, "unexpected: " + s);
    // a base has nothing below it
    spit(pb, "remove sun\nsun 1 10\n");
    n.read({{"shipped", pb.string()}}, {});
    check(n.sun.on && n.notes.size() == 1, "remove in a base file");
    // an emissive line folded into its material: both unchanged, or both gone, or one line with the glow
    const std::string pair = "emissive moby 5 tex 0  2.00 0.10\n# between\nmaterial moby 5 tex 0 metal 0.5 1\n";
    for (int what = 0; what < 3; ++what) {
        spit(pc, pair);
        n.read({}, {{"shipped", pc.string()}});
        n.apply_classes({5});
        check(n.surfaces.size() == 1 && n.surfaces[0].glow == 2.0f, "a fold");
        if (what == 1) n.surfaces.clear();
        if (what == 2) n.surfaces[0].p[0] = 0.25f;
        check(n.save() && slurp(pc) == (what == 0 ? pair : what == 1 ? "# between\n" : "# between\nmaterial moby 5 tex 0 metal 0.25 1  glow 2.00 0.10\n"), "a fold saved: " + slurp(pc));
    }
    // an editor's text in place of a layer's file, saved or not there yet
    const fs::path p0 = dir / "text0.txt", p1 = dir / "text1.txt";
    spit(p0, "light 1 2 3  1 1 1  1 8 0 1\n");
    fs::remove(p1);
    n.read({{"shipped", p0.string()}, {"mod", p1.string(), "sun 10 20\nlight 5 2 3  1 1 1  1 8 0 1 was 1 2 3\n"}}, {});
    check(n.lights.size() == 1 && n.lights[0].pos[0] == 5.0f && n.sun.on && !fs::exists(p1), "a layer's text");
    check(n.save() && slurp(p1) == "sun 10 20\nlight 5 2 3  1 1 1  1 8 0 1 was 1 2 3\n" && slurp(p0) == "light 1 2 3  1 1 1  1 8 0 1\n", "a layer's text saved");
    // a file that was not there
    n.level_header = "# made\n";
    n.read({{"shipped", pn.string()}}, {});
    check(n.save() && !fs::exists(pn), "nothing to say, no file");
    n.sun_rays_off = true;
    n.sun = {true, 5.0f, 20.0f};
    n.lights.push_back(l);
    check(n.save() && slurp(pn) == "# made\nsun 5.0 20.0\nsun_rays off\n" + rac::look::format(l) + "\n", "a file made: " + slurp(pn));
    const std::string made = slurp(pn);
    check(n.save() && slurp(pn) == made, "and saved again");
}
}  // namespace

int main(int argc, char** argv) {
    const fs::path dir = argc > 1 ? argv[1] : "scratch";
    std::mt19937 r(20261213);
    for (unsigned i = 0; i < 1500 && fails < 20; ++i) {
        const std::string level = random_file(r, false), classes = random_file(r, true);
        const int before = fails;
        against_rac1(dir, level, classes, "random " + std::to_string(i), i);
        if (fails != before) std::cout << "--- level\n" << level << "--- classes\n" << classes << "---\n";
    }
    layers(dir);
    if (argc > 2) {
        const std::string classes = slurp(fs::path(argv[2]) / "classes.txt");
        int files = 0;
        for (int i = 0; i <= 18; ++i) {
            char name[32];
            std::snprintf(name, sizeof name, "level%02d.txt", i);
            const std::string level = slurp(fs::path(argv[2]) / name);
            check(!level.empty(), std::string(name) + " not there");
            for (unsigned s = 0; s < 20; ++s) against_rac1(dir, level, classes, name, s);
            ++files;
        }
        std::cout << files << " levels of the game\n";
    }
    std::cout << (fails == 0 ? "all checks passed: " : "checks failed: ") << checks << " checks, " << fails << " failed (" << skipped << " files not edited: a fold in classes.txt)\n";
    return fails == 0 ? 0 : 1;
}
