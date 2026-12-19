// tests/formats/skies.cpp: every level's sky (rac/formats/sky.h) is read, each cluster's vertices lie in its sphere, its textures are there.
// With a dump of the game's memory, its level and the sky's place in it: the same as the disc's. Usage: skies <iso> [<level> <dump> <place>]
#include <formats/level_container.h>
#include <rac/formats/level_core.h>
#include <rac/formats/sky.h>
#include <rac/formats/wad_lz.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace G = GAME_NS::formats;
namespace F = rac::formats;
#ifndef OWN_WAD
namespace GAME_NS::formats {  // (the level container's own)
bool is_wad_lz(const std::uint8_t* b, std::size_t n) { return rac::formats::is_wad_lz(b, n); }
bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out) { return rac::formats::wad_lz_decompress(b, n, out); }
}  // namespace GAME_NS::formats
#endif

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    G::Disc disc;
    std::string error;
    if (!disc.open(argv[1], error)) return std::printf("%s\n", error.c_str()), 1;
    std::size_t levels = 0, none = 0, bad = 0, shells = 0, triangles = 0, textures = 0, sprites = 0, outside = 0, vertices = 0, no_texture = 0, plain = 0, turning = 0;
    for (int level = 0; level < 64; ++level) {
        G::LevelFiles files;
        F::LevelCore k;
        k.level = level;
        if (!G::read_level_files(disc, level, files, error) || !G::primary_range(files, G::PrimaryRange::CoreIndex, k.index, error) || !G::primary_range(files, G::PrimaryRange::GsRam, k.gs_ram, error) ||
            !G::primary_range(files, G::PrimaryRange::CoreData, k.data, error) || !F::parse_level_core(k, static_cast<std::uint32_t>(files.ranges[static_cast<int>(G::PrimaryRange::CoreData)].size), error))
            continue;
        ++levels;
        if (k.sky == 0) {
            ++none;
            continue;
        }
        F::SkyModel sky;
        std::vector<F::Texture> pictures;
        if (!F::read_sky(k.data, k.sky, k.sky, F::SkyLayout::Rac3, sky, error) || !F::read_sky_textures(k.data, k.sky, pictures, error)) {
            std::printf("level %d: %s\n", level, error.c_str());
            ++bad;
            continue;
        }
        textures += pictures.size(), sprites += sky.sprites, shells += sky.shells.size();
        for (const F::SkyShell& s : sky.shells) {
            plain += !s.textured, turning += s.speed != std::array<std::int16_t, 3>{};
            for (const F::SkyCluster& c : s.clusters) {
                triangles += c.triangles.size(), vertices += c.vertices.size();
                for (const auto& v : c.vertices) outside += std::hypot(v[0] / 1024.0f - c.bounds[0], v[1] / 1024.0f - c.bounds[1], v[2] / 1024.0f - c.bounds[2]) > c.bounds[3] * 1.02f;
                for (const auto& t : c.triangles) no_texture += s.textured && t[3] >= pictures.size() && (c.vertices[t[0]][3] != 0 || c.vertices[t[1]][3] != 0 || c.vertices[t[2]][3] != 0);
            }
        }
        if (argc >= 5 && std::atoi(argv[2]) == level) {
            std::ifstream f(argv[3], std::ios::binary);
            const std::vector<std::uint8_t> memory((std::istreambuf_iterator<char>(f)), {});
            F::SkyModel live;
            bool same = F::read_sky(memory, std::strtoul(argv[4], nullptr, 0), 0, F::SkyLayout::Rac3, live, error) && live.shells.size() == sky.shells.size();
            std::size_t differ = 0;
            for (std::size_t s = 0; same && s < live.shells.size(); ++s) {
                same = live.shells[s].textured == sky.shells[s].textured && live.shells[s].speed == sky.shells[s].speed && live.shells[s].clusters.size() == sky.shells[s].clusters.size();
                for (std::size_t c = 0; same && c < live.shells[s].clusters.size(); ++c) {
                    const F::SkyCluster &a = live.shells[s].clusters[c], &b = sky.shells[s].clusters[c];
                    differ += a.vertices != b.vertices || a.st != b.st || a.triangles != b.triangles;
                }
            }
            std::printf("level %d in memory: %s, %zu clusters differ\n", level, same ? "read" : "NOT READ", differ);
            bad += !same || differ != 0;
        }
    }
    std::printf("skies: %zu levels (%zu without), %zu not read; %zu shells (%zu without textures, %zu turning), %zu triangles, %zu textures, %zu sprites; %zu of %zu vertices outside their spheres, %zu triangles seen of no texture\n",
                levels, none, bad, shells, plain, turning, triangles, textures, sprites, outside, vertices, no_texture);
    return levels == 0 || bad != 0 || outside != 0;  // (level 33 of RAC3 names a texture it does not have)
}
