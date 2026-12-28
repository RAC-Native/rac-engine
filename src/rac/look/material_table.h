// rac/look/material_table.h: the slots' table the materials' shaders read (light_glsl.h, material_glsl.h), made from a level's
// surfaces (look.h). A surface's slot is its place in the list + 1 (1 .. kMatSlots); 0: none; kMatPreviewSlot: an editor's preview.
// The game puts the slot of a draw's texture where its shader finds it (rac1: the texture word's top byte) and gives the table as a
// storage buffer: std430, `readonly buffer RacMatTable { vec4 uEmis[256]; vec4 uMat[256]; vec4 uMat2[256]; }`. From rac1-native's
// src/game/render/mrp_lighting.cpp (emissive_uniforms, material_uniforms, mrp_emissive_list).
#pragma once

#include <rac/look/look.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac::look {

constexpr int kMatPreviewSlot = 255;
constexpr int kMatSlots = 254;

struct MatTable {
    // [0]: x glowing surfaces on, y the point lights the game's own vertices have (sh_points_moby starts after them), z the mobys in the
    // lamps' shadows (their bias, 0 none), w the world in them; [slot]: the glow's strength and threshold, the material's type, w 1 the preview
    float emis[256][4];
    // [0]: Surface Detail (0 with no material), the clock (s), the rain, 1 the last frame's picture ready; [255]: z Grass, w 1 the picture
    // is this frame's; [slot]: the parameters a, b, c
    float mat[256][4];
    // the game's: [0] the hero (the grass), [255] the wind and the grass's reach, [251 .. 254] rac1's water reflections
    float mat2[256][4];
};
static_assert(sizeof(MatTable) == 12288);

struct MatOptions {
    int surface_detail = 0;    // 0 Off, 1 Low, 2 High (its reflections from the last frame's picture)
    bool glow = true;          // the glowing surfaces (emissive lines, a material's glow)
    int grass = 0;             // 0 Off, 1 Low, 2 High
    bool pixel_light = false;  // a metal's "pixel" numbers in place of its own
    bool rain = false;
    bool picture_ready = false, picture_this_frame = false;
    double seconds = 0.0;      // the clock (wrapped by the caller so that a float holds it: rac1's 60000 frames)
};

// Whether a surface has anything to draw with these options (else it is given no slot: the original's draw).
bool surface_drawn(const Surface& s, const MatOptions& o);

// The slot of a texture: the last line for it, among those drawn; 0 none.
int surface_slot(const std::vector<Surface>& surfaces, int kind, int o_class, int tex, const MatOptions& o);

// Surfaces that look the same share one slot: a level's limit is then kMatSlots different looks, however many lines it has. `list` is
// what fill_material_table takes in place of the surfaces, `slot` each surface's slot (0: past the limit, `dropped` of them). The
// options play no part: a surface not drawn (surface_drawn) keeps its slot here and the game gives its draws 0, as ever. Made again when
// a surface is added, removed or changed in any number: a changed one leaves the slot it shared.
struct SharedSlots {
    std::vector<Surface> list;
    std::vector<std::uint8_t> slot;
    size_t dropped = 0;
};
SharedSlots share_slots(const std::vector<Surface>& surfaces);

struct MatUse {
    bool any = false;      // a material (not only what glows)
    bool picture = false;  // one that wants the last frame's picture (puddle, water, lava, a polished metal)
    bool water = false;
};
// emis and mat filled from the list (its first kMatSlots); emis[0].y, z, w and mat2 are left at 0 for the game.
MatUse fill_material_table(const std::vector<Surface>& surfaces, const MatOptions& o, MatTable& out);

// The reflections' sky colour of a level: its file's, else a light, slightly blue grey.
void reflection_sky(const Sky& sky, float out[3]);

}  // namespace rac::look
