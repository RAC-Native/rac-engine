// A level's ground: chunks of triangles with three details, as all four games keep them. A chunk's details are lists of VIF codes that
// put its records in the memory of the program that draws it; here they are unpacked and read as what they are. Host code.
#pragma once

#include <rac/formats/tie_class.h>

namespace rac::formats {

struct TerrainRecord {
    std::array<std::int32_t, 3> pos{};  // in 1024ths, in the world
    std::uint16_t colour = 0;           // in the chunk's
    // a vertex a coarser detail lacks goes to the middle of two records it has
    std::uint8_t detail = 2;                 // the coarsest detail that has it
    std::array<std::uint16_t, 2> parents{};  // records (detail under 2)
};
struct TerrainVertex {
    std::uint16_t record = 0;
    float u = 0, v = 0;
};
struct TerrainStrip {
    std::int32_t texture = -1;            // in the chunk's
    std::vector<std::uint16_t> vertices;  // one after another
};
struct TerrainDetail {
    std::vector<TerrainRecord> records;
    std::vector<TerrainVertex> vertices;
    std::vector<TerrainStrip> strips;
};
struct TerrainChunk {
    std::array<TerrainDetail, 3> details;  // the nearest first
    std::vector<TextureUse> textures;
    std::vector<std::uint32_t> names;      // each one's place in the level's textures (on the disc: the load writes over them)
    std::uint32_t colours = 0;             // how many its records use
    std::uint32_t first_colour = 0;        // where they are, in `data`
};
// The chunks of the block at `at` (LevelCore::tfrags): +0 its table's place, from the block on the disc (`disc`), an address in memory;
// +4 their count. A chunk's data counts from the table on the disc, and is an address in memory
bool read_terrain(std::span<const std::uint8_t> data, std::size_t at, bool disc, std::vector<TerrainChunk>& out, std::string& error);
// One chunk: its 0x40-byte entry, its data
bool read_terrain_chunk(std::span<const std::uint8_t> data, std::size_t entry, std::size_t own, TerrainChunk& out, std::string& error);

}  // namespace rac::formats
