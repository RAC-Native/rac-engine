// tests/formats: the engine's decoders (rac::formats, rac::mrpw, the ps2 group world) against a game's own copies, on every level
// of its disc. Built twice by run.sh: with OWN, the game's files; without, the engine's. Both print one hash a line; the lines
// must be the same.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <formats/level_container.h>
#if defined(OWN)
#include <formats/level_core.h>
#include <formats/mrp_textures.h>
#include <formats/world_mrp.h>
#include <mrp/world_assets.h>
#include <mrp/world_mrp.h>
#include <runtime/vu/vu1.h>
namespace F = GAME_NS::formats;
#else
#include <rac/formats/level_core.h>
#include <rac/formats/mrp_textures.h>
#include <rac/formats/wad_lz.h>
#include <rac/ps2/vu1.h>
#include <rac/ps2/world_images.h>
#include <rac/ps2/world_kick.h>
namespace F = rac::formats;
// the container's WAD LZ is the engine's here (its own wad_lz.cpp is not linked)
namespace GAME_NS::formats {
bool is_wad_lz(const std::uint8_t* b, std::size_t n) { return rac::formats::is_wad_lz(b, n); }
bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out) { return rac::formats::wad_lz_decompress(b, n, out); }
}  // namespace GAME_NS::formats
#endif
namespace G = GAME_NS::formats;
namespace W = GAME_NS::mrpw;

namespace {
std::uint64_t h = 0;
void add(const void* p, std::size_t n) {
    const auto* b = static_cast<const std::uint8_t*>(p);
    for (std::size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
}
template <class T> void num(T v) { add(&v, sizeof v); }
template <class T> void vec(const std::vector<T>& v) { num(v.size()), add(v.data(), v.size() * sizeof(T)); }
void start() { h = 0xcbf29ce484222325ull; }
void say(const char* what, int level, std::size_t n) { std::printf("%s %d: %zu %016llx\n", what, level, n, static_cast<unsigned long long>(h)); }
std::vector<std::uint8_t> file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

bool core_of(const G::LevelFiles& files, F::LevelCore& c, std::string& error) {
#if defined(OWN)
    return F::read_level_core(files, c, error);
#else
    c = F::LevelCore{};
    c.level = files.level;
    return G::primary_range(files, G::PrimaryRange::CoreIndex, c.index, error) && G::primary_range(files, G::PrimaryRange::GsRam, c.gs_ram, error) &&
           G::primary_range(files, G::PrimaryRange::CoreData, c.data, error) &&
           F::parse_level_core(c, files.ranges[static_cast<int>(G::PrimaryRange::CoreData)].size, error);
#endif
}

void level(const G::Disc& disc, int l, const std::string& tmp) {
    std::string error;
    G::LevelFiles files;
    if (disc.level_entry(l).level_sector == 0 || !G::read_level_files(disc, l, files, error)) return;
    F::LevelCore c;
    const bool ok = core_of(files, c, error);
    start(), num(ok), vec(c.index), vec(c.gs_ram), vec(c.data);
    num(c.tfrags), num(c.occlusion), num(c.sky), num(c.collision), num(c.texel_base), num(c.particle_bank), num(c.effect_bank);
    for (const auto& e : c.gs_ram_table) num(e.psm), num(e.width), num(e.height), num(e.offset), num(e.dest);
    for (const auto* v : {&c.moby_classes, &c.tie_classes, &c.shrub_classes})
        for (const auto& k : *v) num(k.offset), num(k.id), num(k.word2), num(k.word3), add(k.textures.data(), 16), add(k.extra.data(), 16);
    say(ok ? "core" : "core (refused)", l, c.moby_classes.size() + c.tie_classes.size() + c.shrub_classes.size());
    if (!ok) return;
    std::vector<F::Texture> all;
    start();
    for (int k = 0; k < static_cast<int>(F::TextureKind::Count); ++k)
        for (std::size_t i = 0; i < c.textures[static_cast<std::size_t>(k)].size(); ++i) {
            F::Texture t;
            const bool bank = k >= static_cast<int>(F::TextureKind::Particle);
            num(bank ? F::decode_bank_texture(c, static_cast<F::TextureKind>(k), i, t, error) : F::decode_texture(c, c.textures[static_cast<std::size_t>(k)][i], t, error));
            all.push_back(std::move(t));
        }
    std::vector<F::Texture> back;
    num(F::write_textures(tmp, all, error)), num(F::read_textures(tmp, back, error));
    vec(file(tmp));
    for (const auto& t : back) {
        num(t.index), num(t.width), num(t.height), add(t.palette.data(), 1024);
        for (const auto& m : t.mips) vec(m);
    }
    say("textures", l, back.size());
}

void world(const std::string& dir, int l, const std::string& tmp) {
    W::World w;
    if (!W::load_world(dir, l, w)) return;
    start();
    for (const auto& s : w.shrubs)
        for (const auto& p : s.packets) vec(p.vif), vec(p.image), vec(W::shrub_written(p));
    for (const auto& t : w.ties)
        for (const auto& p : t.packets) vec(p.data), vec(p.vif);
    for (const auto& t : w.tfrags)
        for (const auto& i : t.lods) vec(i.image), vec(i.written);
    num(W::write_world(tmp, w)), vec(file(tmp));
    say("world", l, w.shrubs.size() + w.ties.size() + w.tfrags.size());
    // the CPU reference: every tfrag's images drawn, the view and the pass's constants made up (the same for both)
    static GAME_NS::vu1::Vu1 vu;
    auto* mem = reinterpret_cast<std::uint8_t*>(&vu.st.mem);
    std::size_t kicks = 0;
    start();
    for (const auto& t : w.tfrags)
        for (int lod = 0; lod < 3; ++lod) {
            const auto& image = t.lods[static_cast<std::size_t>(lod)].image;
            std::memset(mem, 0, 0x4000);
            std::memcpy(mem, image.data(), image.size() < 0x2900 ? image.size() : 0x2900);
            for (int i = 0; i < 16 + 60; ++i) {
                const float v = static_cast<float>((i * 37) % 64) * 0.125f + 0.5f;
                std::memcpy(mem + (i < 16 ? 5 * 16 + 4 * i : 0x290 * 16 + 4 * (i - 16)), &v, 4);
            }
            static const std::uint32_t at[3] = {0x006, 0x008, 0x00e};
            for (int b = 0; b < (lod == 2 ? 2 : 1); ++b) {
                std::vector<W::Kicked> out;
                num(b != 0 ? W::tfrag_b_kick(mem, 0, out, true) : W::tfrag_kick(mem, 0, at[lod], out, true));
                for (const auto& k : out) vec(k.q), vec(k.part), vec(k.clip), vec(k.hp), ++kicks;
            }
        }
    num(W::g_tfrag_counts.vertices), num(W::g_tfrag_counts.morphed), num(W::g_tfrag_counts.fixed), num(W::g_tfrag_counts.adc);
    say("tfrag kicks", l, kicks);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return 2;  // <iso> <the game's assets/generated/mrp/world> <a file to write to>
    G::Disc disc;
    std::string error;
    if (!disc.open(argv[1], error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    for (int l = 0; l < G::kLevelSlots; ++l) level(disc, l, argv[3]), world(argv[2], l, argv[3]);
    std::filesystem::remove(argv[3]);
}
