// tests/texel_order/unpack_test.cpp: the loops that unpack textures give what a texel at a time gives, byte for byte: the GS replica's
// decode of every format (Gs::decode_fast against Gs::texel, and the bytes it says it read), a level's layers and their mips
// (MeshBuilder::texels). `unpack_test time`: how long they take, too.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#ifdef __clang__
#pragma clang diagnostic ignored "-Wkeyword-macro"
#endif
#define private public  // (the bytes a decode read)
#include <rac/gs/gs_replica.h>
#undef private
#include <rac/level/mesh_builder.h>

namespace {
using rac::gs::Gs;
using rac::gs::TexImage;
int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) ++g_failed, std::printf("[unpack] FAILED: %s\n", what);
}
bool g_time = false;
template <class F>
void timed(const char* what, const F& f) {
    if (!g_time) return;
    double best = 1e30;
    for (int i = 0; i < 200; ++i) {
        const auto t = std::chrono::steady_clock::now();
        f();
        best = std::min(best, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count());
    }
    std::printf("[unpack] %s: %.1f us\n", what, best);
}

void gs_decodes() {
    std::mt19937 rng(5);
    const auto g = std::make_unique<Gs>();
    for (std::size_t i = 0; i < rac::gs::kVram; ++i) g->vram()[i] = static_cast<std::uint8_t>(rng());
    constexpr std::uint32_t kFormats[] = {0x00, 0x01, 0x02, 0x0a, 0x13, 0x14, 0x1b, 0x24, 0x2c}, kCluts[] = {0x0, 0x2, 0xa};
    int done = 0;
    for (const std::uint32_t psm : kFormats)
        for (int n = 0; n < 120; ++n) {
            const std::uint32_t tw = n < 81 ? static_cast<std::uint32_t>(n % 9) : rng() % 9, th = n < 81 ? static_cast<std::uint32_t>(n / 9) : rng() % 9;
            // (some at the memory's end, past which it goes on at its start; some narrower than the texture)
            const std::uint32_t tbp = n % 3 == 0 ? 0x3fff - rng() % 64 : rng() % 0x4000, tbw = n % 5 == 0 ? rng() % 3 : std::max(1u, (1u << tw) / 64) + rng() % 2;
            const std::uint64_t tex0 = tbp | std::uint64_t{tbw} << 14 | std::uint64_t{psm} << 20 | std::uint64_t{tw} << 26 | std::uint64_t{th} << 30 | std::uint64_t{1} << 34 |
                                       std::uint64_t{rng() % 0x4000} << 37 | std::uint64_t{kCluts[n % 3]} << 51;
            const std::uint64_t texa = (rng() & 0xff) | std::uint64_t{rng() % 2} << 15 | std::uint64_t{rng() & 0xff} << 32;
            TexImage fast;
            fast.w = 1 << tw, fast.h = 1 << th;
            fast.px.resize(std::size_t{1} << (tw + th));
            const auto read = [&](const auto& decode) {
                g->rd_track_ = true;
                for (int k = 0; k < 2; ++k) g->rd_lo_[k] = 0xffffffffu, g->rd_hi_[k] = 0;
                decode();
                g->rd_track_ = false;
                return std::pair(g->rd_lo_[0], g->rd_hi_[0]);
            };
            bool known = false;
            const auto range = read([&] { known = g->decode_fast(tex0, texa, fast); });
            std::vector<std::uint32_t> plain;
            const auto want = read([&] {
                for (int y = 0; y < fast.h; ++y)
                    for (int x = 0; x < fast.w; ++x) plain.push_back(g->texel(tex0, texa, x, y));
            });
            check(known && fast.px == plain, "a decode: the texels");
            check(range == want, "a decode: the bytes it read");
            ++done;
        }
    std::printf("[unpack] %d textures of the GS's formats\n", done);
    for (const auto& [psm, name] : {std::pair(0x13u, "T8 256 x 256"), std::pair(0x14u, "T4 256 x 256"), std::pair(0x00u, "CT32 256 x 256")}) {
        TexImage im;
        im.w = im.h = 256, im.px.resize(65536);
        timed(name, [&] { g->decode_fast(0x1000 | 4ull << 14 | std::uint64_t{psm} << 20 | 8ull << 26 | 8ull << 30 | 1ull << 34 | 0x2000ull << 37, 0x80, im); });
    }
}

// MeshBuilder::texels a texel at a time
std::vector<std::uint32_t> plain_texels(const rac::level::MeshBuilder& m, const rac::level::Textures& all) {
    namespace formats = rac::formats;
    const auto& a = m.arrays[0];
    std::vector<std::uint32_t> out;
    for (const auto& layer : a.layers) {
        std::vector<std::uint32_t> above;
        for (std::uint32_t l = 0; l < rac::level::MeshBuilder::mips_of(a.w, a.h); ++l) {
            const std::uint32_t w = a.w >> l, h = a.h >> l;
            std::vector<std::uint32_t> mip(std::size_t{w} * h, 0xff808080u);
            if (layer.kind != rac::level::kKinds) {
                const formats::Texture& t = all[layer.kind][layer.index];
                for (std::uint32_t y = 0; y < h; ++y)
                    for (std::uint32_t x = 0; x < w; ++x) {
                        std::uint32_t& to = mip[std::size_t{y} * w + x];
                        if (l < t.mips.size() && t.mips[l].size() >= mip.size()) {
                            const std::uint32_t p = formats::palette_colour(t, t.mips[l][std::size_t{y} * w + x]);
                            to = (p & 0xffffff) | std::min(255u, (p >> 24) * 2) << 24;
                            continue;
                        }
                        to = 0;
                        for (int c = 0; c < 32; c += 8) {
                            std::uint32_t sum = 2;
                            for (std::uint32_t q = 0; q < 4; ++q) sum += above[std::size_t{2 * y + (q >> 1)} * (a.w >> (l - 1)) + 2 * x + (q & 1)] >> c & 255;
                            to |= sum / 4 << c;
                        }
                    }
            }
            out.insert(out.end(), mip.begin(), mip.end());
            above = std::move(mip);
        }
    }
    return out;
}

void level_texels() {
    std::mt19937 rng(9);
    std::vector<std::uint32_t> got;
    int done = 0;
    for (const auto& [w, h] : {std::pair(1u, 1u), std::pair(2u, 8u), std::pair(16u, 4u), std::pair(32u, 32u), std::pair(24u, 12u), std::pair(64u, 128u), std::pair(256u, 256u)}) {
        std::vector<rac::formats::Texture> textures(5);
        rac::level::MeshBuilder m;
        m.arrays.push_back({w, h, {}});
        for (std::uint32_t i = 0; i < 5; ++i) {  // (with 1 to 5 of its mips in the file)
            auto& t = textures[i];
            t.width = w, t.height = h;
            for (std::uint32_t& p : t.palette) p = i == 4 ? (rng() % 2 != 0 ? 0xffffffffu : 0u) : static_cast<std::uint32_t>(rng());
            for (std::uint32_t l = 0; l <= i % 4; ++l)
                for (auto& mip = t.mips.emplace_back(std::size_t{w >> l} * (h >> l)); std::uint8_t& x : mip) x = static_cast<std::uint8_t>(rng());
            m.arrays[0].layers.push_back({rac::level::kTies, i});
            if (i == 2) m.arrays[0].layers.push_back({rac::level::kKinds, 0});
        }
        rac::level::Textures all;
        all[rac::level::kTies] = textures;
        m.texels(0, all, got);  // (into what the last one left)
        check(got == plain_texels(m, all), "a level's array of textures");
        done += static_cast<int>(m.arrays[0].layers.size());
        if (w == 256) {
            m.arrays[0].layers = {{rac::level::kTies, 0}};
            timed("a level's texture, 256 x 256, three mips made", [&] { m.texels(0, all, got); });
        }
    }
    std::printf("[unpack] %d layers of a level's arrays\n", done);
}
}  // namespace

int main(int argc, char** argv) {
    g_time = argc > 1 && std::string(argv[1]) == "time";
    gs_decodes();
    level_texels();
    std::printf("[unpack] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed != 0;
}
