// A level's core (docs/formats/level-core.md): the index (core_index), the VRAM image (gs_ram) and the assets
// (core_data), from the level's primary file. After rac2-native-game's src/formats/level_core (Going Commando's layout,
// which RAC3 keeps; the differences are in the doc). Host code: the setup's export, the dev tools.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac::formats {

// A class record of the index: its data's offset in core_data (0: none in this level), its id (o_class), its texture
// remap (the class's local texture -> an index into its kind's texture table; 0xff none). Shrubs' records have 16 more
// bytes (`extra`).
struct ClassRecord {
    std::uint32_t offset = 0;
    std::uint32_t id = 0;
    std::uint32_t word2 = 0, word3 = 0;  // (+0x08, +0x0c)
    std::array<std::uint8_t, 16> textures{};
    std::array<std::uint8_t, 16> extra{};  // (shrubs: +0x20..+0x2f)
};

// A texture record (16 bytes): the texels' offset from the texel base, the size, the mip levels, the palette's and the
// later mips' 256-byte pages of gs_ram
struct TextureRecord {
    std::uint32_t texels = 0;
    std::uint16_t width = 0, height = 0;
    std::uint16_t levels = 0;   // 0 none in this level's data, 1 mip 0, 2 mips 0 and 1, 3 and mip 2 in gs_ram, 4 and mip 3 there too
    std::uint16_t palette = 0;  // (256-byte page of gs_ram)
    std::uint16_t mip2 = 0;     // (256-byte page of gs_ram; 0xffff none)
    std::uint16_t word3_hi = 0; // (mip 3's page, as mip2; 0xffff none: only the first game's textures have it)
};

// What the level puts in VRAM: the format (0 CT32, 0x13 T8), the size, the offset in the gs_ram blob, its destination
struct GsRamEntry {
    std::uint32_t psm = 0;
    std::uint16_t width = 0, height = 0;
    std::uint32_t offset = 0;
    std::uint32_t dest = 0;
};

enum class TextureKind : int { Tfrag, Moby, Tie, Shrub, Particle, Effect, Count };
const char* texture_kind_name(TextureKind k);

// How the texels of a file lie: row by row, or (Deadlocked's, all but the mips gs_ram holds) as a T8 picture lies in the GS's memory when it
// is sent as a CT32 one of half its sides, which is how that game sends them
enum class TexelOrder : std::uint8_t { Rows, Blocks };
// w x h texels, put in rows
std::vector<std::uint8_t> in_rows(const std::uint8_t* texels, std::size_t w, std::size_t h, TexelOrder order);

struct LevelCore {
    TexelOrder texels = TexelOrder::Rows;  // (the caller's to set, parse_level_core leaves it: Deadlocked's are Blocks)
    // A later mip whose page no gs_ram_table entry of its size starts at: false, the texture ends there; true (the caller's to set too:
    // the first game's, which sends gs_ram to the GS as it is and finds a mip by its page alone), its bytes are read at the page
    bool mips_by_page = false;
    int level = 0;
    std::vector<std::uint8_t> index, gs_ram, data;  // (decompressed)
    std::vector<GsRamEntry> gs_ram_table;
    std::uint32_t tfrags = 0, occlusion = 0, sky = 0, collision = 0;  // (offsets in data: index +0x08..+0x14)
    std::vector<ClassRecord> moby_classes, tie_classes, shrub_classes;
    std::array<std::vector<TextureRecord>, static_cast<int>(TextureKind::Count)> textures;
    std::uint32_t texel_base = 0;                      // +0x60
    std::uint32_t particle_bank = 0, effect_bank = 0;  // +0x64, +0x68 (offsets in data)
};

// The core's fields read from its three blobs, which the game has put in `out` (index, gs_ram, data: each game's level container
// keeps them at its own places) with its `level`; `stored` is core_data's size in the file. False, with `error`, when the data is
// not as expected.
bool parse_level_core(LevelCore& out, std::uint32_t stored, std::string& error);

// A texture decoded: its palette (256 CT32 colours as stored: CSM1's order, the GS's alpha 0..0x80; rac1's MRPT keeps
// it so) and its mips (T8 indices, linear: 0 and 1 from core_data, then those gs_ram holds). No mips: a texture whose
// texels are not in this level's data.
struct Texture {
    std::uint32_t index = 0;
    std::uint32_t width = 0, height = 0;
    std::array<std::uint32_t, 256> palette{};
    std::vector<std::vector<std::uint8_t>> mips;
};
// The palette's colour of T8 index i (CSM1: i's bits 3 and 4 swapped)
inline std::uint32_t palette_colour(const Texture& t, std::uint32_t i) {
    return t.palette[(i & 0xe7u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1)];
}
bool decode_texture(const LevelCore& core, const TextureRecord& t, Texture& out, std::string& error);
// A particle's or an effect's texture (index +0x50 / +0x58, 16 bytes each, from their banks at +0x64 / +0x68): a
// particle's (palette, 0, texels, side), an effect's (palette, texels, width, height); T8, one mip
bool decode_bank_texture(const LevelCore& core, TextureKind kind, std::size_t index, Texture& out, std::string& error);

}  // namespace rac::formats
