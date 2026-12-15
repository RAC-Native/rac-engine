// A shrub class as all four games keep it (RAC2's, RAC3's and Deadlocked's are read here; after rac2-native-game's src/formats/shrub_class):
// its vertices, each with one of the instance's 24 colours, and its strips with the texture each draws with. Host code.
#pragma once

#include <rac/formats/tie_class.h>

namespace rac::formats {

struct ShrubVertex {
    std::array<std::int16_t, 3> pos{};  // in 1024ths of the placement's unit
    std::array<std::int16_t, 3> stq{};  // in 4096ths; q 0: 1
    std::uint16_t colour = 0;
};
struct ShrubStrip {
    std::int32_t texture = -1;  // in the packet's; -1: what the packet before left
    std::vector<std::uint16_t> vertices;
};
struct ShrubPacket {
    std::vector<ShrubVertex> vertices;
    std::vector<ShrubStrip> strips;
    std::vector<TextureUse> textures;
    std::vector<std::uint8_t> names;  // which of the class's local textures each is (ClassRecord::textures has the level's)
};
struct ShrubClass {
    float scale = 0;
    std::array<float, 4> bounds{};
    std::vector<ShrubPacket> packets;
};
// As read_tie_class. In memory the names are the disc's no more: the load writes where each texture is in the GS's memory over them
bool read_shrub_class(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, ShrubClass& out, std::string& error);

}  // namespace rac::formats
