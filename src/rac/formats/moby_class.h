// A moby class as RAC2, RAC3 and Deadlocked keep it: per detail its triangles, by texture, over vertices that name the joints they follow.
// The class gives them as packets for the VU1, whose skinning program moves matrices about its memory and shares vertices between packets
// through a cache; here that is worked out once, so that a vertex stands by itself. After rac1-native-game's moby renderer and
// rac2-native-game's skinning reference. (Ratchet & Clank 1's packets are another layout.)
//
// Read from the level's core on the disc, an armor's or a gadget's file, or the game's memory (`base`: as tie_class.h). Host code.
#pragma once

#include <rac/formats/tie_class.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rac::formats {

struct MobyVertex {
    std::array<std::int16_t, 3> pos{};     // in 1024ths of the class's scale
    std::array<std::uint8_t, 2> normal{};  // two angles, in 256ths of a turn: moby_normal
    std::array<std::int16_t, 2> st{};      // in 4096ths
    std::array<std::uint8_t, 3> joint{};
    std::array<std::uint8_t, 3> weight{};  // in 256ths (one joint: not set)
    std::uint8_t joints = 0;               // how many of them; 0: what it follows is not known, its triangles are left out
    bool flat = false;                     // it takes the moby's flat colour in place of the light's
};
struct MobyPart {                        // the triangles of one texture, in the order they are drawn
    std::int32_t texture = -1;           // the class's local texture; -1: none (what was drawn before has it)
    TextureUse use;
    std::uint32_t packet = 0;            // the detail's packet they are of
    std::vector<std::uint32_t> indices;  // three a triangle, in the detail's vertices
};
struct MobyDetail {
    std::vector<MobyVertex> vertices;
    std::vector<MobyPart> parts;
    std::uint32_t left_out = 0;  // triangles
};
struct MobyClass {
    // high, low, the metal parts (their vertices are of another layout, not read: `metal` packets) and what some classes have past those
    std::array<MobyDetail, 4> details;
    std::uint32_t metal = 0;
    float scale = 0;
    std::array<float, 4> bounds{};
    std::uint32_t joints = 0;
};
// The class at `at` of `data`. False, with why. A class without geometry is read, its details empty
bool read_moby_class(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, MobyClass& out, std::string& error);
// An armor's mesh: its counts and its table alone, no scale nor bounds
bool read_moby_mesh(std::span<const std::uint8_t> data, MobyClass& out, std::string& error);
std::array<float, 3> moby_normal(std::array<std::uint8_t, 2> angles);

}  // namespace rac::formats
