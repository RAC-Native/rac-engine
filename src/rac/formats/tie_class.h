// A tie class as RAC2, RAC3 and Deadlocked keep it: per detail its packets, each its vertices in its lists' order (singles, duals,
// morphing singles, morphing duals), which is the order of an instance's colours, and its strips with the texture each draws with;
// and the recipes by which an instance's own colours become its vertices'. After rac2-native-game's src/formats/tie_class and
// src/native/tie_mesh. (Ratchet & Clank 1's classes are another layout.)
//
// Read from the level's core on the disc or from the game's memory, where the load has made the class's offsets addresses: `base` is
// what they count from, the class's own place on the disc, 0 in memory (`data` then starts at address 0). Host code.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rac::formats {

// How a texture is sampled where it is used, from the registers its user keeps
struct TextureUse {
    std::uint8_t clamp = 0;   // bit 0: across, bit 1: down
    std::uint8_t levels = 4;  // how many of its mips are its own
};
struct TieVertex {
    std::array<std::int16_t, 3> pos{};    // in 1024ths of the placement's unit
    std::array<std::int16_t, 3> morph{};  // what the next detail's shape adds to it
    std::array<std::int16_t, 3> stq{};    // in 4096ths; q 0: 1
};
struct TieStrip {
    std::uint8_t texture = 0;              // the class's local texture
    std::vector<std::uint16_t> vertices;   // in the packet's, one after another
};
struct TiePacket {
    std::vector<TieVertex> vertices;
    std::vector<TieStrip> strips;
};
inline constexpr std::uint16_t kTieSpecialColour = 511;  // in place of it, a colour the class gives (+0x3c has 0x10: at +0x4c) to the instances that take it (+0x1e has 2)
inline constexpr std::uint16_t kTieNoColour = 0xffff;    // (a mix of these: black)
// The colour (of[0] + of[1] + of[2] + of[3]) / 4, each channel cut down: one colour four times, (a + b) / 2, (3a + b) / 4, ...
struct TieMix {
    std::array<std::uint16_t, 4> of{kTieNoColour, kTieNoColour, kTieNoColour, kTieNoColour};  // in order
    bool operator<(const TieMix& o) const { return of < o.of; }
};
struct TieClass {
    std::array<std::vector<TiePacket>, 3> details;
    std::array<float, 3> distances{};
    float scale = 0;
    std::array<float, 4> bounds{};
    std::vector<TextureUse> textures;  // how the class's local textures are sampled (which ones they are: its ClassRecord)
    // an instance's colours
    std::uint32_t colours = 0;  // the instance's own
    std::vector<TieMix> mixes;  // the class's distinct ones
    // by detail, the packets' vertices in their order, each packet's up to a multiple of four: the index of a mix
    std::array<std::vector<std::uint32_t>, 3> colour_of;
};
// From `count` register writes of 16 bytes (the value, the register) at `at`
TextureUse texture_use(std::span<const std::uint8_t> data, std::size_t at, std::size_t count);
// The class at `at` of `data`. False, with why, when it is not as expected (nothing in it is to be drawn)
bool read_tie_class(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, TieClass& out, std::string& error);
// A mix of the instance's colours (R G B A, 0x80 = 1.0); `special`: what takes kTieSpecialColour's place; null: the instance's own
std::uint32_t mixed(const TieMix& m, std::span<const std::uint32_t> own, const std::uint32_t* special);

}  // namespace rac::formats
