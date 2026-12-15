// rac/formats/sky.h: a level's sky (index +0x10) of RAC2, RAC3 and Deadlocked: its textures and its shells, after rac2-native-game's
// src/formats/sky.
#pragma once

#include <rac/formats/level_core.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rac::formats {

struct SkyCluster {
    std::array<float, 4> bounds{};
    std::vector<std::array<std::int16_t, 4>> vertices;  // x y z, alpha (0x80 = 1)
    std::vector<std::array<std::int16_t, 2>> st;        // 4096 = 1
    std::vector<std::array<std::uint8_t, 4>> triangles;  // three vertices, the texture
};
struct SkyShell {
    bool textured = true;     // not so: `st` is each vertex's colour, four bytes
    // (RAC3's, Deadlocked's) how it is turned and by how much more a frame, 0x8000 = half a turn; the game writes over them
    std::array<std::int16_t, 3> turn{}, speed{};
    std::vector<SkyCluster> clusters;
};
struct SkyModel {
    std::array<std::uint8_t, 4> colour{};
    std::int16_t clear_screen = 0;
    std::uint16_t sprites = 0;  // (counted, not read)
    std::vector<SkyShell> shells;
};

// What a shell's header holds: RAC2 its clusters and whether it has textures, its turning kept elsewhere; RAC3 and Deadlocked all of it
enum class SkyLayout { Rac2, Rac3 };
// The sky at `at` in `data`; its offsets count from `base`: its own place on the disc, 0 in the game's memory once it is loaded
bool read_sky(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, SkyLayout layout, SkyModel& out, std::string& error);
// Its textures, from the disc alone: the game writes over their records as it draws. One mip, the palette as Texture's
bool read_sky_textures(std::span<const std::uint8_t> data, std::size_t at, std::vector<Texture>& out, std::string& error, TexelOrder order = TexelOrder::Rows);

}  // namespace rac::formats
