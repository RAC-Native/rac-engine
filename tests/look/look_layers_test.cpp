// tests/look/look_layers_test.cpp: levels of a base file and two mods' layers made up here, edited in place as an editor does and
// saved: read again they are the level that was edited, and saved again nothing changes.
#include <rac/look/look.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <cstdlib>

namespace fs = std::filesystem;
using namespace rac::look;

namespace {
int fails = 0;
using Rng = std::mt19937;
int upto(Rng& r, int n) { return static_cast<int>(r() % static_cast<unsigned>(n)); }
float half(Rng& r) { return 0.5f * static_cast<float>(upto(r, 41) - 20); }  // (exact in every line's decimals)

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
// the level as the game sees it, a line each; where the same things are listed in another order it is the same level but for the
// surfaces', the last of which wins (no two for one texture here)
std::vector<std::string> seen(const Look& l) {
    std::vector<std::string> v;
    const auto all = [&](const auto& list) { for (const auto& x : list) v.push_back(format(x)); };
    // (id and was say which line replaces which, not what is drawn)
    for (Light x : l.lights) x.id.clear(), x.has_was = false, v.push_back(format(x));
    for (Emit x : l.emits) x.id.clear(), x.has_was = false, v.push_back((x.global ? "every level's " : "") + format(x));
    all(l.surfaces), all(l.particles), all(l.interiors);
    for (int n : l.noauto) v.push_back("noauto " + std::to_string(n));
    for (int n : l.interior_sets) v.push_back("interior_set " + std::to_string(n));
    if (l.sun.on) v.push_back(format(l.sun));
    if (l.sky.on) v.push_back(format(l.sky));
    v.push_back(l.rain ? "rain" : "dry");
    v.push_back(format(SunRaysStrength{l.sun_rays_strength}) + (l.sun_rays_off ? " off" : ""));
    std::sort(v.begin(), v.end());
    return v;
}

std::string n3(Rng& r) { std::ostringstream o; o << " " << half(r) << " " << half(r) << " " << half(r); return o.str(); }
// a layer's file: a mod's lines name the base's things about half the time
std::string file(Rng& r, bool mod, bool classes) {
    std::ostringstream o;
    std::vector<std::string> used;  // (one line for a key in a file: two are the file's own doing)
    const auto once = [&](const std::string& k) { return std::find(used.begin(), used.end(), k) == used.end() && (used.push_back(k), true); };
    for (int i = 0, n = 3 + upto(r, 14); i < n; ++i) {
        // (every level's classes apart: the level's last line for one gone, every level's come back, as they should)
        const std::string cls = std::to_string(upto(r, 3) + (classes ? 3 : 0)), id = " id n" + std::to_string(upto(r, 5)), kind = classes ? "moby" : upto(r, 2) != 0 ? "moby" : "tie";
        switch (upto(r, classes ? 4 : 13)) {
        case 0: if (once("emit" + kind + cls + id)) o << "emit " << kind << " " << cls << n3(r) << " 1 1 1 2 " << 1 + upto(r, 9) << " 0 0" << id << "\n"; break;
        case 1: {
            const std::string key = kind + " " + cls + " tex " + std::to_string(upto(r, 3));
            if (once(key)) o << (upto(r, 2) != 0 ? "emissive " + key + " 2 0.5" : "material " + key + " metal 0.5 1") << "\n";
            break;
        }
        case 2:
            if (mod && upto(r, 2) != 0) o << "remove emit " << kind << " " << cls << id << "\n";
            else if (mod) o << "remove material " << kind << " " << cls << " tex " << upto(r, 3) << "\n";
            break;
        case 3: o << "# a comment\n"; break;
        case 4: case 5: if (once("light" + id)) o << "light" << n3(r) << " 1 1 1 1 8 0 " << upto(r, 2) << id << "\n"; break;
        case 6: if (once("particles" + cls)) o << "particles " << particle_kind_name(upto(r, 3)) << " " << 1 + upto(r, 3) << "\n"; break;
        case 7: if (once("sun")) o << "sun " << 10 * upto(r, 30) << " " << 5 + upto(r, 80) << "\n"; break;
        case 8: if (once("rain")) o << "rain " << (upto(r, 2) != 0 ? "on" : "off") << "\n"; break;
        case 9: if (once("sky")) o << "sky 0.5 1 " << upto(r, 2) << "\n"; break;
        case 10: if (once("noauto" + cls)) o << "noauto " << cls << "\n"; break;
        case 11: if (mod) o << (upto(r, 2) != 0 ? "remove light" + id : "remove sun") << "\n"; break;
        default: if (once("strength")) o << "sun_rays_strength 0.5\n"; break;
        }
    }
    return o.str();
}

template <class T> void drop(Rng& r, std::vector<T>& v) { if (!v.empty()) v.erase(v.begin() + upto(r, static_cast<int>(v.size()))); }
template <class T> T* pick(Rng& r, std::vector<T>& v) { return v.empty() ? nullptr : &v[static_cast<size_t>(upto(r, static_cast<int>(v.size())))]; }

void edit(Rng& r, Look& l) {
    for (int i = 0, n = upto(r, 6); i < n; ++i) switch (upto(r, 18)) {
        case 0: if (auto* x = pick(r, l.lights)) x->pos[upto(r, 3)] = half(r); break;
        case 1: if (auto* x = pick(r, l.lights)) x->radius = static_cast<float>(1 + upto(r, 30)); break;
        case 2: drop(r, l.lights); break;
        case 3: { Light x; x.pos[0] = 100.0f + half(r); l.lights.push_back(x); break; }
        case 4: if (auto* x = pick(r, l.emits)) x->off[upto(r, 3)] = half(r); break;
        case 5: drop(r, l.emits); break;
        case 6: { Emit x; x.moby = true; x.o_class = 7; x.off[2] = half(r); l.emits.push_back(x); break; }
        case 7: if (auto* x = pick(r, l.surfaces)) x->type == MAT_EMISSIVE ? x->strength = 3.0f : x->p[0] = 0.25f; break;
        case 8: drop(r, l.surfaces); break;
        case 9: { Surface x; x.kind = 1; x.o_class = 50 + upto(r, 1000000); x.strength = 2.0f; l.surfaces.push_back(x); break; }
        case 10: if (auto* x = pick(r, l.particles)) x->density = 0.5f * static_cast<float>(1 + upto(r, 7)); break;
        case 11: drop(r, l.particles); break;
        case 12: l.sun = {upto(r, 2) != 0, 30.0f, 50.0f}; break;
        case 13: l.rain = !l.rain; break;
        case 14: l.sky.on = !l.sky.on; break;
        case 15: drop(r, l.noauto); break;
        case 16: { Particles x; x.kind = upto(r, 3); x.rise = 1.0f; l.particles.push_back(x); break; }  // (one a mod may have, or remove)
        default: {
            Surface x;
            x.kind = 3, x.o_class = upto(r, 6), x.tex = upto(r, 3), x.global = x.o_class > 2, x.strength = 4.0f;
            const auto there = [&](const Surface& o) { return o.kind == 3 && o.o_class == x.o_class && o.tex == x.tex; };
            if (std::none_of(l.surfaces.begin(), l.surfaces.end(), there)) l.surfaces.push_back(x);
            break;
        }
    }
}
}  // namespace

int main(int argc, char** argv) {
    const fs::path dir = fs::path(argc > 1 ? argv[1] : "scratch") / "layers";
    fs::create_directories(dir);
    const int only = argc > 2 ? std::atoi(argv[2]) : -1;
    const char* names[] = {"base", "mod1", "mod2"};
    for (int seed = 0; seed < 3000 && fails < 5; ++seed) {
        if (only >= 0 && seed != only) continue;
        Rng r(static_cast<unsigned>(seed));
        std::string before;
        const auto files = [&](bool classes) {
            std::vector<File> v;
            for (const char* n : names) v.push_back({n, (dir / ((classes ? "classes_" : "level_") + std::string(n))).string()});
            return v;
        };
        for (const bool classes : {false, true})
            for (size_t k = 0; k < 3; ++k) {
                const std::string text = file(r, k > 0, classes);
                std::ofstream(files(classes)[k].path, std::ios::binary) << text;
                before += "--- " + files(classes)[k].name + (classes ? " (every level's)\n" : "\n") + text;
            }
        const auto read = [&](Look& l) { l.read(files(false), files(true)); l.apply_classes({0, 1, 2, 3, 4, 5}); };
        Look l, again;
        read(l);
        const auto had = seen(l);
        edit(r, l);
        const auto want = seen(l);
        const auto bytes = [&] { std::string s; for (bool c : {false, true}) for (const File& f : files(c)) s += "--- " + f.name + "\n" + slurp(f.path); return s; };
        bool ok = l.save();
        const std::string after = bytes();
        read(again);
        const auto got = seen(again);
        std::string what;
        if (!ok || got != want) what = "read again it is another level";
        else if (again.save(); bytes() != after) what = "saved again it changes";
        else if (l.save(); bytes() != after) what = "the editor's saves it again another way";
        if (what.empty()) continue;
        ++fails;
        std::cout << "FAIL " << seed << ": " << what << "\n";
        const auto diff = [&](const char* say, const auto& a, const auto& b) {
            std::vector<std::string> d;
            std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(d));
            for (const auto& s : d) std::cout << "  " << say << ": " << s << "\n";
        };
        diff("edited away", had, want), diff("edited in", want, had), diff("lost", want, got), diff("come back", got, want);
        if (only >= 0) std::cout << before << "=== after\n" << after;
    }
    std::cout << (fails == 0 ? "look, layers: ok\n" : "failed\n");
    return fails != 0;
}
