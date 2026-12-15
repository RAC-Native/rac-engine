// tests/formats: the order a disc's texels are read in (rac::formats::TexelOrder), on every level: a picture is smooth in its own order and
// rough in the other, so the level's textures together tell which it is. Same bytes as the game's own reader is not enough: both can be wrong
#include <formats/level_container.h>
#include <rac/formats/level_core.h>
#include <rac/formats/sky.h>
#include <rac/formats/wad_lz.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace F = rac::formats;
namespace G = GAME_NS::formats;
namespace GAME_NS::formats {
bool is_wad_lz(const std::uint8_t* b, std::size_t n) { return rac::formats::is_wad_lz(b, n); }
bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out) { return rac::formats::wad_lz_decompress(b, n, out); }
}  // namespace GAME_NS::formats

namespace {
struct Sum {
    double difference = 0;  // between neighbours, of 255
    std::size_t texels = 0, small = 0;
    double mean() const { return texels != 0 ? difference / static_cast<double>(texels) : 0; }
};
void add(const F::Texture& t, Sum& s) {
    for (std::size_t m = 0; m < t.mips.size(); ++m) {
        const std::size_t w = t.width >> m, h = t.height >> m;
        if (m < 2 && (w % 16 != 0 || h % 16 != 0)) ++s.small;
        for (std::size_t y = 0; y + 1 < h; ++y)
            for (std::size_t x = 0; x + 1 < w; ++x, ++s.texels) {
                const std::uint32_t a = F::palette_colour(t, t.mips[m][y * w + x]), b = F::palette_colour(t, t.mips[m][y * w + x + 1]), c = F::palette_colour(t, t.mips[m][(y + 1) * w + x]);
                for (int i = 0; i < 24; i += 8) {
                    const int v = static_cast<int>(a >> i & 255);
                    s.difference += (std::abs(v - static_cast<int>(b >> i & 255)) + std::abs(v - static_cast<int>(c >> i & 255))) / 6.0;
                }
            }
    }
}
Sum all(F::LevelCore& k, F::TexelOrder order, bool sky) {
    Sum s;
    std::string error;
    k.texels = order;
    std::vector<F::Texture> pictures;
    if (sky) {
        if (k.sky != 0 && F::read_sky_textures(k.data, k.sky, pictures, error, order))
            for (const F::Texture& t : pictures) add(t, s);
        return s;
    }
    for (int kind = 0; kind < static_cast<int>(F::TextureKind::Count); ++kind)
        for (std::size_t i = 0; i < k.textures[static_cast<std::size_t>(kind)].size(); ++i) {
            F::Texture t;
            const bool bank = kind >= static_cast<int>(F::TextureKind::Particle);
            if (bank ? F::decode_bank_texture(k, static_cast<F::TextureKind>(kind), i, t, error) : F::decode_texture(k, k.textures[static_cast<std::size_t>(kind)][i], t, error)) add(t, s);
        }
    return s;
}
}  // namespace

// <iso> <rows|blocks>: what the game's are
int main(int argc, char** argv) {
    G::Disc disc;
    std::string error;
    if (argc < 3 || !disc.open(argv[1], error)) return std::printf("%s\n", error.c_str()), 1;
    const bool blocks = std::string_view(argv[2]) == "blocks";
    const F::TexelOrder own = blocks ? F::TexelOrder::Blocks : F::TexelOrder::Rows, other = blocks ? F::TexelOrder::Rows : F::TexelOrder::Blocks;
    int levels = 0, wrong = 0;
    std::size_t small = 0;
    double most = 0;
    for (int l = 0; l < 100; ++l) {
        G::LevelFiles files;
        F::LevelCore k;
        k.level = l;
        if (disc.level_entry(l).level_sector == 0 || !G::read_level_files(disc, l, files, error)) continue;
        if (!G::primary_range(files, G::PrimaryRange::CoreIndex, k.index, error) || !G::primary_range(files, G::PrimaryRange::GsRam, k.gs_ram, error) ||
            !G::primary_range(files, G::PrimaryRange::CoreData, k.data, error) ||
            !F::parse_level_core(k, static_cast<std::uint32_t>(files.ranges[static_cast<int>(G::PrimaryRange::CoreData)].size), error))
            continue;
        ++levels;
        for (const bool sky : {false, true}) {
            const Sum a = all(k, own, sky), b = all(k, other, sky);
            if (a.texels == 0) continue;
            small += a.small;
            most = std::max(most, b.mean() != 0 ? a.mean() / b.mean() : 1.0);
            if (a.mean() >= b.mean()) ++wrong, std::printf("level %d's %s: %.2f between neighbours, %.2f in the other order\n", l, sky ? "sky" : "textures", a.mean(), b.mean());
        }
    }
    std::printf("the texels' order: %d levels, %d not smoother in it, at most %.2f of the other's difference; %zu pictures with no blocks\n", levels, wrong, most, small);
    return levels == 0 || wrong != 0;
}
