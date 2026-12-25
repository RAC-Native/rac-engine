// tests/look/material_test.cpp: the slots' table of the materials (rac/look/material_table.h).
#include <rac/look/material_table.h>

#include <cmath>
#include <cstdio>

using namespace rac::look;

namespace {
int g_failed = 0, g_checks = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed, std::printf("FAILED: %s\n", what);
}
bool is(const float* v, float x, float y, float z, float w) { return v[0] == x && v[1] == y && v[2] == z && v[3] == w; }
Surface line(const char* text) {
    const Entry e = parse_line(text);
    const auto* s = std::get_if<Surface>(&e);
    check(s != nullptr, text);
    return s != nullptr ? *s : Surface{};
}
}  // namespace

int main() {
    const std::vector<Surface> L = {
        line("emissive tfrag 0 tex 4 1.5 0.25"),                         // 1
        line("material tie 7 tex 1 metal 0.5 1.2"),                      // 2
        line("material moby 12 tex 0 metal 0.45 1  pixel 0.2 1.1 0.5"),  // 3
        line("material tfrag 0 tex 5 lava 1.3 0.15 0.4  glow 2 0.1"),    // 4
        line("material tie 7 tex 1 wet 0.6 0.4  glow 2 0.1"),            // 5: the same texture as 2, later
        line("material tfrag 0 tex 9 grass 0.05 18 0.6"),                // 6
        line("material moby 12 tex 1 metal 1 0.4  leather 0.42 0.9"),    // 7
    };
    MatOptions off;
    MatOptions low;
    low.surface_detail = 1;
    low.seconds = 2.5;
    low.rain = true;
    MatTable t;

    // Off: what glows keeps its slot, a material without a glow has none
    check(surface_slot(L, 0, 0, 4, off) == 1, "an emissive line's slot, Surface Detail Off");
    check(surface_slot(L, 3, 12, 0, off) == 0, "a metal's, Off");
    check(surface_slot(L, 0, 0, 5, off) == 0, "lava's, Off");
    check(surface_slot(L, 1, 7, 1, off) == 5, "a wet surface that glows, Off");
    // On: the last line for a texture; grass by its own option
    check(surface_slot(L, 1, 7, 1, low) == 5, "the last line wins");
    check(surface_slot(L, 3, 12, 0, low) == 3, "a moby's metal");
    check(surface_slot(L, 0, 0, 9, low) == 0, "grass, its option Off");
    MatOptions grass = low;
    grass.grass = 1;
    check(surface_slot(L, 0, 0, 9, grass) == 6, "grass, Low");
    check(surface_slot(L, 2, 0, 4, low) == 0 && surface_slot(L, 0, 1, 4, low) == 0 && surface_slot(L, 0, 0, 3, low) == 0, "no line, no slot");

    MatUse u = fill_material_table(L, low, t);
    check(u.any && u.picture && !u.water, "what the list uses");
    check(is(t.emis[0], 1, 0, 0, 0) && is(t.mat[0], 1, 2.5f, 1, 0), "the options");
    check(is(t.emis[1], 1.5f, 0.25f, 0, 0) && is(t.mat[1], 0, 0, 0, 0), "an emissive line");
    check(is(t.emis[2], 0, 0, MAT_METAL, 0) && is(t.mat[2], 0.5f, 1.2f, 0, 0), "a metal");
    check(is(t.mat[3], 0.45f, 1, 0, 0), "a metal's own numbers without the light per pixel");
    check(is(t.mat[7], 1, 0.4f, 0, 0), "leather: a plain metal without the light per pixel");
    check(is(t.emis[4], 0, 0, MAT_LAVA, 0) && is(t.mat[4], 1.3f, 0.15f, 0.4f, 0), "lava glows by itself");
    check(is(t.emis[5], 2, 0.1f, MAT_WET, 0) && is(t.mat[5], 0.6f, 0.4f, 0, 0), "a material's glow");
    check(t.emis[kMatPreviewSlot][3] == 1.0f, "the preview");
    low.pixel_light = true;
    fill_material_table(L, low, t);
    check(is(t.mat[3], 0.2f, 1.1f, 1.5f, 0), "\"pixel\": the smooth normal's metal and its coat");
    check(is(t.mat[7], 1, 0.4f, -0.42f, 0.9f), "\"leather\": the metal's own numbers, then the hide's below 0");
    {
        const std::string text = format(L[6]);
        check(text == "material moby 12 tex 1 metal 1 0.4  leather 0.42 0.9", "a leather line written as it was read");
        check(line(text.c_str()).hide_rough == L[6].hide_rough && line(text.c_str()).hide_strength == L[6].hide_strength, "and read again");
        check(line("material tie 7 tex 1 metal 1 0.4  leather 0.42 0.9").hide_rough < 0.0f, "a moby's only");
        check(line("material moby 12 tex 1 metal 1 0.4  leather 0.42").hide_rough < 0.0f, "both numbers or none");
        const Surface both = line("material moby 12 tex 1 metal 1 0.4  pixel 0.2 1  leather 0.42 0.9");
        check(both.px_rough == 0.2f && both.hide_rough < 0.0f, "\"pixel\" wins");
        for (Surface s : {L[6], line("material moby 12 tex 1 metal 1 0.4  pixel 0.2 1 0.5")}) {  // (the menu's type turned from metal to puddle)
            s.type = MAT_PUDDLE, s.p[0] = 0.4f, s.p[1] = 0.3f, s.p[2] = 0.6f;
            fill_material_table({s}, low, t);
            check(is(t.mat[1], 0.4f, 0.3f, 0.6f, 0), "another type keeps its own numbers");
            check(format(s) == "material moby 12 tex 1 puddle 0.4 0.3 0.6", "and is written without the metal's");
        }
    }
    {
        const Surface g = line("material moby 5 tex 2 glass");
        check(g.type == MAT_GLASS && g.p[0] == 1.0f && g.p[1] == 0.12f, "glass: its own numbers when the line has none");
        check(format(g) == "material moby 5 tex 2 glass 1 0.12", "and written");
        fill_material_table({g}, low, t);
        check(is(t.emis[1], 0, 0, MAT_GLASS, 0) && is(t.mat[1], 1, 0.12f, 0, 0), "glass in the table");
    }
    fill_material_table({L[0]}, low, t);
    check(t.mat[0][0] == 0.0f, "no material: Surface Detail 0 in the shaders");
    off.glow = false;
    fill_material_table(L, off, t);
    check(t.emis[0][0] == 0.0f && t.mat[0][0] == 0.0f, "all off");

    // more lines than slots
    std::vector<Surface> many(300, L[1]);
    for (int i = 0; i < 300; ++i) many[static_cast<size_t>(i)].tex = i;
    fill_material_table(many, low, t);
    check(surface_slot(many, 1, 7, 253, low) == 254 && surface_slot(many, 1, 7, 254, low) == 0, "254 slots");

    float sky[3];
    reflection_sky(Sky{}, sky);
    check(sky[0] == 0.52f && sky[2] == 0.68f, "the default sky");
    reflection_sky(Sky{true, {0.1f, 0.2f, 0.3f}}, sky);
    check(sky[1] == 0.2f, "a level's sky");
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
