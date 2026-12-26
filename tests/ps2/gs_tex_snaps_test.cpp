// The texture snapshots' bound (the rac3 form's Gs::snaps_trim): with small limits (run.sh sets TEX_SNAPS and TEX_SNAPS_MB) every
// texture asked for is the memory's, texel by texel, however many snapshots were forgotten since; an image held stays as it was;
// and what is alive stays under the limits. The levels stood in for (set_absent_levels), under TEX_ABSENT_PX texels, the same way:
// each the next level's texels repeated.
#include <rac/core/env.h>
#include <rac/ps2/gs_emu.h>
#include <rac/ps2/vu1.h>

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include <cstdint>

// what gs_emu.cpp calls of the VU1 and the hardware for a packet of the game's, none of it here
namespace RAC_PS2_NS {
void hw_gs_finish() {}
std::string disc_boot_elf_path() { return {}; }
namespace vu1 {
thread_local uint32_t g_last_start = 0;
Vu1& vu1_global() { std::abort(); }
uint32_t vif_data_bytes(const Vu1&, uint32_t) { std::abort(); }
bool vif1_command(Vu1&, uint32_t, const uint8_t*, const KickSink&) { std::abort(); }
}  // namespace vu1
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;

namespace {
using Image = std::shared_ptr<const gs::TexImage>;

// `rows` rows of 64 CT32 pixels sent to the block `bp` (host to local), as the game's uploads
void upload(gs::Gs& g, uint32_t bp, uint32_t rows, std::mt19937_64& rnd) {
    g.write_reg(0x50, static_cast<uint64_t>(bp) << 32 | 1ull << 48);
    g.write_reg(0x51, 0);
    g.write_reg(0x52, 64ull | static_cast<uint64_t>(rows) << 32);
    g.write_reg(0x53, 0);
    for (uint32_t i = 0; i < 32 * rows; ++i) g.write_reg(0x54, rnd());
}
uint64_t tex0_of(uint32_t tbp, uint32_t tbw, uint32_t psm, uint32_t tw, uint32_t th, uint32_t cbp) {
    return tbp | static_cast<uint64_t>(tbw) << 14 | static_cast<uint64_t>(psm) << 20 | static_cast<uint64_t>(tw) << 26 | static_cast<uint64_t>(th) << 30 | 1ull << 34 |
           static_cast<uint64_t>(cbp) << 37;
}
int differ(const gs::Gs& g, uint64_t tex0, uint64_t texa, const gs::TexImage& m) {
    int n = 0;
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x) n += m.px[static_cast<size_t>(y) * static_cast<size_t>(m.w) + static_cast<size_t>(x)] != g.texel(tex0, texa, x, y);
    return n;
}

// triangles whose texture's first level the game did not load (its base 0): stood in for by the second's texels
int absent(gs::Gs& g, std::mt19937_64& rnd) {
    const size_t px = static_cast<size_t>(std::atoll(std::getenv(RAC_ENV("TEX_ABSENT_PX"))));
    g.set_absent_levels(true);
    const uint64_t texa = 0x80ull | 0x80ull << 32;
    int wrong = 0, asked = 0;
    size_t most = 0;
    std::vector<std::weak_ptr<const gs::TexImage>> seen;
    std::vector<std::pair<Image, std::vector<uint32_t>>> held;
    const auto kick = [&](uint32_t mip) {
        const uint64_t tex0 = tex0_of(0, 1, 0x00, 6, 6, 0);  // (64 x 64; the second level 32 x 32 at block 64 (1 + mip))
        g.reset_frame();
        g.write_reg(0x3b, texa);
        g.write_reg(0x1a, 1);  // (the mode from PRIM)
        g.write_reg(0x00, 3 | 1 << 4);
        g.write_reg(0x06, tex0);
        g.write_reg(0x14, 1ull << 2 | 2ull << 6);
        g.write_reg(0x34, 64 * (1 + mip) | 1ull << 14);
        for (uint64_t i = 0; i < 3; ++i) g.write_reg(0x05, i * 16 | (i & 1) * 16 << 16);
        const gs::Primitive& p = g.primitives().back();
        const Image a = p.tex, next = p.mip_tex[0];
        ++asked;
        bool ok = a != nullptr && a->absent && a->w == 64 && a->h == 64 && next->w == 32 && next->h == 32;
        for (size_t i = 0; ok && i < 64 * 64; ++i) ok = a->px[i] == g.texel(p.mip_tex0[0], texa, static_cast<int>(i % 64 / 2), static_cast<int>(i / 64 / 2));
        wrong += ok ? 0 : 1;
        bool known = false;
        for (const auto& w : seen) known = known || w.lock() == a;
        if (!known) seen.push_back(a);
        if (ok && asked % 100 == 1) held.emplace_back(a, a->px);
        g.reset_frame();
    };
    for (uint32_t round = 0; round < 4; ++round)
        for (uint32_t k = 0; k < 100; ++k) {
            if (k % 3 == 0) upload(g, 64 * (1 + k), 32, rnd);  // (another picture there: a stand-in of its own, the old one never asked for again)
            kick(k), kick(k / 2);
            size_t n = 0;
            std::erase_if(seen, [&](const auto& w) {
                const Image m = w.lock();
                n += m != nullptr ? m->px.size() : 0;
                return m == nullptr;
            });
            most = std::max(most, n);
        }
    for (const auto& [m, q] : held) wrong += m->px != q ? 1 : 0;
    const bool ok = wrong == 0 && most <= px + (held.size() + 3) * 64 * 64;
    std::printf("levels stood in for: %d asked for, %d differ; at most %zu texels alive (%zu allowed, %zu pictures held): %s\n", asked, wrong, most, px, held.size(), ok ? "ok" : "BAD");
    return ok ? 0 : 1;
}
}  // namespace

int main() {
    const size_t most = static_cast<size_t>(std::atoll(std::getenv(RAC_ENV("TEX_SNAPS"))));
    const size_t bytes = static_cast<size_t>(std::atoll(std::getenv(RAC_ENV("TEX_SNAPS_MB")))) << 20;
    auto gp = std::make_unique<gs::Gs>();
    gs::Gs& g = *gp;
    std::mt19937_64 rnd(1);
    for (uint32_t p = 0; p < 512; ++p) upload(g, 32 * p, 32, rnd);  // (the whole memory)
    const uint64_t texa = 0x80ull | 0x80ull << 32;
    std::vector<std::weak_ptr<const gs::TexImage>> seen;
    std::vector<std::pair<Image, std::vector<uint32_t>>> held;
    size_t asked = 0, wrong = 0, most_alive = 0, most_bytes = 0;
    // what the snapshots alone keep (nothing else holds an image but `held`)
    auto measure = [&] {
        size_t n = 0, b = 0;
        std::erase_if(seen, [&](const auto& w) {
            const Image m = w.lock();
            if (m == nullptr) return true;
            ++n, b += m->px.size() * 4;
            return false;
        });
        most_alive = std::max(most_alive, n), most_bytes = std::max(most_bytes, b);
    };
    auto ask = [&](uint64_t tex0) {
        const Image m = g.texture_at_kick(tex0, texa);
        ++asked;
        wrong += differ(g, tex0, texa, *m) != 0 ? 1 : 0;
        bool known = false;
        for (const auto& w : seen) known = known || w.lock() == m;
        if (!known) seen.push_back(m);
        return m;
    };
    // a CT32 picture written to between its uses (its image made again in its earlier ones: the spares counted too), kept in use while
    // the others come and go
    std::vector<Image> bigs;  // (its last three, as the primitives not drawn yet hold them: a new image each time)
    const uint64_t big = tex0_of(0x2000, 4, 0x00, 8, 8, 0);
    for (uint32_t round = 0; round < 6; ++round) {
        for (uint32_t k = 0; k < 120; ++k) {  // (as many again each round: forgotten and asked for once more)
            static constexpr uint32_t kPsm[] = {0x13, 0x14, 0x00, 0x02};
            const uint64_t t = tex0_of(64 * k, 2, kPsm[k % 4], 5 + k % 3, 5 + k % 2, 0x3000 + 4 * (k % 32));
            const Image m = ask(t);
            if (round == 0 && k % 16 == 0) held.emplace_back(m, m->px);
            if (k % 5 == 0) {
                upload(g, 0x2000 + 32 * (k % 32), 8, rnd);
                bigs.push_back(ask(big));
                if (bigs.size() > 3) bigs.erase(bigs.begin());
            }
            if (k % 40 == 0) upload(g, 64 * static_cast<uint32_t>(rnd() % 120), 32, rnd);  // (a texture of the others' changed)
            measure();
        }
    }
    for (const auto& [m, px] : held) wrong += m->px != px ? 1 : 0;
    const int bad = absent(g, rnd);
    // (the ones held are alive beside the snapshots; a snapshot made last goes past a limit by itself)
    const bool ok = wrong == 0 && most_alive <= most + held.size() + 12 && most_bytes <= bytes + (3u << 20);
    std::printf("texture snapshots: %zu asked for, %zu differ; at most %zu images alive (%zu snapshots allowed), %zu KB (%zu allowed): %s\n", asked, wrong, most_alive, most,
                most_bytes >> 10, bytes >> 10, ok ? "ok" : "BAD");
    return ok && bad == 0 ? 0 : 1;
}
