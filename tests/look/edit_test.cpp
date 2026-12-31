#include <rac/look/edit.h>

#include <cfenv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace rac::look;
#define CHECK(test)                                                                                                                          \
    do {                                                                                                                                     \
        if (!(test)) {                                                                                                                       \
            std::cerr << __LINE__ << ": " #test "\n";                                                                                        \
            return 1;                                                                                                                        \
        }                                                                                                                                    \
    } while (false)

std::string bytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

int main() {
    const std::string path = "level03.txt", defaults = "classes.txt";
    const std::string strange = "# untouched\r\n\r\nwhat even is this?\nlight nope\nsun 15 46\r\n";
    const std::string world = strange + "light 1 2 3 1 0 0 1 5 .4 0 id abc # here\nmaterial moby 9 tex 1 wet\n# last";
    const std::string all = "emit moby 199 1 2 3 1 0 0 1 3\nstrange class\n";
    const std::string cls = all + "emissive moby 9 tex 1 .5 .3 # hidden\n";
    std::ofstream(path, std::ios::binary) << world;
    std::ofstream(defaults, std::ios::binary) << cls;
    std::fesetround(FE_TOWARDZERO);
    Document doc;
    doc.open({{"level", path}}, {{"all", defaults}}, {9});
    CHECK(!doc.dirty() && doc.lines().surfaces.size() == 2 && doc.preview().surfaces.size() == 1);
    auto& a = doc.lines();
    a.lights.clear();
    doc.changed();
    doc.undo();
    CHECK(a.lights.size() == 1 && !doc.dirty());
    a.lights[0].pos[0] = 62.1234567f;
    a.lights[0].on = true;
    a.lights[0].col[2] = .18765432f;
    auto& lamp = a.emits.emplace_back();
    lamp.moby = lamp.global = true;
    lamp.o_class = 9;
    lamp.flicker = .456789f;
    lamp.down = .8732105f;
    a.surfaces[0].glow = 1.234567f;
    a.surfaces[0].glow_threshold = .012345f;
    a.surfaces[0].p[0] = .91234567f;
    a.surfaces[1].strength = .7312345f;
    doc.changed();
    CHECK(doc.dirty() && bytes(path) == world && bytes(defaults) == cls);
    CHECK(doc.preview().lights[0].pos[0] == a.lights[0].pos[0]);
    CHECK(doc.save() && !doc.dirty());
    CHECK(bytes(path + ".bak") == world && bytes(defaults + ".bak") == cls);
    CHECK(bytes(path).starts_with(strange) && bytes(path).ends_with("# last"));
    CHECK(bytes(defaults).starts_with(all) && bytes(defaults).find("# hidden") != std::string::npos);
    CHECK(bytes(path).find("# here") != std::string::npos && bytes(path).find("emit ") == std::string::npos);
    CHECK(a.lights[0].on && a.lights[0].pos[0] == 62.1234567f && a.lights[0].col[2] == .18765432f);
    CHECK(a.emits.size() == 1 && a.emits[0].global && a.emits[0].down == .8732105f && a.emits[0].flicker == .456789f);
    CHECK(a.surfaces[0].p[0] == .91234567f && a.surfaces[0].glow == 1.234567f && a.surfaces[0].glow_threshold == .012345f);
    a.surfaces.erase(a.surfaces.begin());
    doc.changed();
    CHECK(doc.preview().surfaces[0].strength == .7312345f);
    CHECK(std::fegetround() == FE_TOWARDZERO);
    std::ofstream(path) << "external";
    CHECK(!doc.save() && bytes(path) == "external");
}
