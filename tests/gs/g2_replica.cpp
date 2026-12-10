// docs/gs.md, G2: the engine's GS replica (rac::gs) against rac2's (rac2::gs, runtime/gs at the commit it was taken from), fed the
// same GIF data, compared byte for byte. Game-free: the streams are made here, at random from a seed, and cover the GIF's three
// formats (PACKED with every register form, REGLIST, IMAGE) on the three paths, uploads in every format the replica writes, the
// local -> host transfer, CLUTs (CT32 / CT16, CSM1), textures in every format with TEXA, mipmaps (MIPTBP1, LCM 0 / 1, MMIN), the
// primitive types, IIP, FST, CTXT, PRMODECONT, XYOFFSET, scissor, the alpha / destination alpha / depth tests, blending, fog,
// frames CT32 / CT24 / CT16 / CT16S and depth Z32 / Z24 / Z16 / Z16S.
//
// Each primitive is compared at its kick (type, the drawing state, the vertices bit for bit, the texture's and the mip levels'
// texels, the marks), then drawn by both rasters (gs_raster: render to texture seen by later kicks), the local memory compared
// after every transfer. Then the same with the runs of triangles batched (set_batch_runs), compared and not drawn.
//
// Built by tests/gs/run.sh against a git archive of rac2-native-game (never its checkout): rac2's files are not in this repository.
#include <rac/gs/gs_raster.h>
#include <rac/gs/gs_replica.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/gs/gs_raster.h>
#include <runtime/kernel/ee_memory.h>

#include "fake_vu1.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

FakeVu1& g2_rac2_vu();  // (rac2_stubs.cpp: rac2's VU1)

namespace {

namespace A = rac::gs;   // the engine's
namespace B = rac2::gs;  // rac2's

struct Fail {
    std::string what;
};
long g_fails = 0;
long g_prims = 0, g_tex = 0, g_mips = 0, g_checks = 0;
long g_packed = 0;
long g_chains = 0, g_tags = 0, g_skipped = 0;  // (PATH1 transfers fed while the replicas take their triangle tags at once)
std::string g_where;

void fail(const std::string& what) {
    if (++g_fails <= 20) std::fprintf(stderr, "g2: %s: %s\n", g_where.c_str(), what.c_str());
}

template <class T>
bool same_bits(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) == 0; }

bool same_state(const A::DrawState& a, const B::DrawState& b) {
    static_assert(sizeof(A::DrawState) == sizeof(B::DrawState));
    return std::memcmp(&a, &b, sizeof a) == 0;
}
bool same_vertex(const A::Vertex& a, const B::Vertex& b) {
    return same_bits(a.x, b.x) && same_bits(a.y, b.y) && a.z == b.z && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a &&
           same_bits(a.q, b.q) && same_bits(a.s, b.s) && same_bits(a.t, b.t) && same_bits(a.u, b.u) && same_bits(a.v, b.v) && a.fog == b.fog;
}
bool same_tex(const std::shared_ptr<const A::TexImage>& a, const std::shared_ptr<const B::TexImage>& b) {
    if ((a == nullptr) != (b == nullptr)) return false;
    if (a == nullptr) return true;
    ++g_tex;
    return a->w == b->w && a->h == b->h && a->px == b->px && a->id == b->id && a->prev == b->prev;
}

void compare(const A::Primitive& a, const B::Primitive& b) {
    ++g_prims;
    if (a.type != b.type) return fail("type " + std::to_string(a.type) + " / " + std::to_string(b.type));
    if (!same_state(a.st, b.st)) return fail("drawing state");
    if (a.v.size() != b.v.size()) return fail("vertex count");
    for (size_t i = 0; i < a.v.size(); ++i)
        if (!same_vertex(a.v[i], b.v[i])) return fail("vertex " + std::to_string(i));
    if (a.tex_frame != b.tex_frame || a.mip_lo != b.mip_lo || a.mip_n != b.mip_n || std::memcmp(a.mip_tex0, b.mip_tex0, sizeof a.mip_tex0) != 0)
        return fail("texture / mip levels");
    if (!same_tex(a.tex, b.tex)) return fail("texels");
    for (int l = 0; l < 3; ++l) {
        if (a.mip_tex[l] != nullptr) ++g_mips;
        if (!same_tex(a.mip_tex[l], b.mip_tex[l])) return fail("mip level " + std::to_string(l + 1) + " texels");
    }
    if (a.vu != b.vu || a.vu_start != b.vu_start || a.clip != b.clip) return fail("marks");
    // (rac2's marks with no game state set: all clear, as the engine's `marks`)
    if (a.marks != 0 || b.moby || b.sub != 0 || b.wide || b.fx != 0 || b.fx_id != 0) return fail("game marks");
}

// ---- the streams ----

struct Stream {
    std::vector<uint8_t> q;  // quadwords
    void u64(uint64_t lo, uint64_t hi) {
        for (int i = 0; i < 8; ++i) q.push_back(static_cast<uint8_t>(lo >> (8 * i)));
        for (int i = 0; i < 8; ++i) q.push_back(static_cast<uint8_t>(hi >> (8 * i)));
    }
    void w32(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { u64(a | static_cast<uint64_t>(b) << 32, c | static_cast<uint64_t>(d) << 32); }
    void tag(uint32_t nloop, bool eop, bool pre, uint32_t prim, uint32_t flg, uint32_t nreg, uint64_t regs) {
        u64(static_cast<uint64_t>(nloop & 0x7fff) | static_cast<uint64_t>(eop) << 15 | static_cast<uint64_t>(pre) << 46 |
                static_cast<uint64_t>(prim & 0x7ff) << 47 | static_cast<uint64_t>(flg & 3) << 58 | static_cast<uint64_t>(nreg & 15) << 60,
            regs);
    }
    size_t qwc() const { return q.size() / 16; }
};

struct Gen {
    std::mt19937_64 rng;
    explicit Gen(uint64_t seed) : rng(seed) {}
    uint32_t u(uint32_t n) { return n == 0 ? 0 : static_cast<uint32_t>(rng() % n); }
    bool p(uint32_t pct) { return u(100) < pct; }
    uint64_t bits(int n) { return n >= 64 ? rng() : rng() & ((1ull << n) - 1); }
    float f(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(u(1u << 20)) / static_cast<float>(1u << 20); }
};

// the GS registers
enum : uint32_t {
    PRIM = 0x00, RGBAQ = 0x01, ST = 0x02, UV = 0x03, XYZF2 = 0x04, XYZ2 = 0x05, TEX0_1 = 0x06, CLAMP_1 = 0x08, FOG = 0x0a, XYZF3 = 0x0c,
    XYZ3 = 0x0d, TEX1_1 = 0x14, XYOFFSET_1 = 0x18, PRMODECONT = 0x1a, PRMODE = 0x1b, TEXCLUT = 0x1c, MIPTBP1_1 = 0x34, TEXA = 0x3b,
    FOGCOL = 0x3d, SCISSOR_1 = 0x40, ALPHA_1 = 0x42, DTHE = 0x45, COLCLAMP = 0x46, TEST_1 = 0x47, PABE = 0x49, FBA_1 = 0x4a, FRAME_1 = 0x4c,
    ZBUF_1 = 0x4e, BITBLTBUF = 0x50, TRXPOS = 0x51, TRXREG = 0x52, TRXDIR = 0x53, FINISH = 0x61
};
const uint32_t kUpPsm[] = {0x00, 0x01, 0x02, 0x0a, 0x13, 0x14, 0x1b, 0x24, 0x2c};  // the formats an upload writes
const uint32_t kTexPsm[] = {0x00, 0x01, 0x02, 0x0a, 0x13, 0x14, 0x1b, 0x24, 0x2c};
const uint32_t kFbPsm[] = {0x00, 0x01, 0x02, 0x0a};
const uint32_t kZPsm[] = {0x30, 0x31, 0x32, 0x3a};

uint32_t bpp(uint32_t psm) {
    switch (psm) {
    case 0x00: return 32;
    case 0x01: return 24;
    case 0x02: case 0x0a: return 16;
    case 0x13: case 0x1b: return 8;
    default: return 4;
    }
}

// A+D writes, one tag
struct Ad {
    std::vector<std::pair<uint32_t, uint64_t>> w;
    void add(uint32_t r, uint64_t v) { w.emplace_back(r, v); }
    void emit(Stream& s) {
        if (w.empty()) return;
        s.tag(static_cast<uint32_t>(w.size()), false, false, 0, 0, 1, 0xe);
        for (auto& [r, v] : w) s.u64(v, r);
        w.clear();
    }
};

// an upload: BITBLTBUF / TRXPOS / TRXREG / TRXDIR by A+D, then IMAGE tags of the pixels (the data split over tags at random)
void upload(Gen& g, Stream& s, uint32_t dbp, uint32_t dbw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    Ad ad;
    ad.add(BITBLTBUF, static_cast<uint64_t>(dbp) << 32 | static_cast<uint64_t>(dbw) << 48 | static_cast<uint64_t>(psm) << 56);
    ad.add(TRXPOS, static_cast<uint64_t>(x) << 32 | static_cast<uint64_t>(y) << 48);
    ad.add(TRXREG, w | static_cast<uint64_t>(h) << 32);
    ad.add(TRXDIR, 0);
    ad.emit(s);
    const uint64_t bytes = (static_cast<uint64_t>(w) * h * bpp(psm) + 7) / 8;
    uint32_t qw = static_cast<uint32_t>((bytes + 15) / 16);
    while (qw != 0) {
        const uint32_t n = g.p(30) ? std::max(1u, g.u(qw) + 1) : qw;
        s.tag(n, false, false, 0, 2, 0, 0);
        for (uint32_t i = 0; i < n; ++i) s.u64(g.rng(), g.rng());
        qw -= n;
    }
}

// a scene: state, uploads, primitives
void scene(Gen& g, Stream& s, uint32_t k) {
    Ad ad;
    // textures and CLUTs uploaded at random places in the upper half of the memory (the frames and depth in the lower half)
    const int ups = static_cast<int>(g.u(3));
    for (int i = 0; i < ups; ++i) {
        const uint32_t psm = kUpPsm[g.u(9)];
        const uint32_t w = 1 + g.u(g.p(50) ? 16 : 80), h = 1 + g.u(g.p(50) ? 16 : 64);
        upload(g, s, 0x2000 + g.u(0x1800), 1 + g.u(4), psm, g.u(64), g.u(64), w, h);
    }
    if (g.p(50)) upload(g, s, 0x3800 + g.u(0x400), 1, g.p(50) ? 0x00 : 0x02, 0, 0, 16, g.p(50) ? 16 : 2);  // a CLUT
    // the frame and depth: context 1 or 2
    for (int ctx = 0; ctx < 2; ++ctx) {
        const uint32_t fpsm = kFbPsm[g.u(4)], zpsm = kZPsm[g.u(4)];
        ad.add(FRAME_1 + ctx, (g.u(8) * 32) | static_cast<uint64_t>(4) << 16 | static_cast<uint64_t>(fpsm) << 24 |
                                  (g.p(20) ? static_cast<uint64_t>(g.p(50) ? 0xff000000u : 0x00ff00ffu) << 32 : 0));
        ad.add(ZBUF_1 + ctx, (0x100 + g.u(8) * 32) | static_cast<uint64_t>(zpsm & 0xf) << 24 | static_cast<uint64_t>(g.p(15)) << 32);
        ad.add(XYOFFSET_1 + ctx, static_cast<uint64_t>((2048 - 128 + g.u(64)) * 16) | static_cast<uint64_t>((2048 - 128 + g.u(64)) * 16) << 32);
        ad.add(SCISSOR_1 + ctx, g.u(64) | static_cast<uint64_t>(128 + g.u(128)) << 16 | static_cast<uint64_t>(g.u(64)) << 32 |
                                    static_cast<uint64_t>(96 + g.u(128)) << 48);
        const uint32_t tpsm = kTexPsm[g.u(9)], tw = 1 + g.u(6), th = 1 + g.u(6);
        const uint64_t tex0 = (0x2000 + g.u(0x1800)) | static_cast<uint64_t>(1 + g.u(2)) << 14 | static_cast<uint64_t>(tpsm) << 20 |
                              static_cast<uint64_t>(tw) << 26 | static_cast<uint64_t>(th) << 30 | static_cast<uint64_t>(g.p(50)) << 34 |
                              static_cast<uint64_t>(g.u(4)) << 35 | static_cast<uint64_t>(0x3800 + g.u(0x400)) << 37 |
                              static_cast<uint64_t>(g.p(50) ? 0 : 2) << 51 | static_cast<uint64_t>(g.p(10)) << 55 |
                              static_cast<uint64_t>(g.u(4)) << 56 | static_cast<uint64_t>(g.p(50) ? 1 : 4) << 61;
        ad.add(TEX0_1 + ctx, tex0);
        const uint32_t mxl = g.p(40) ? 1 + g.u(3) : 0;
        ad.add(TEX1_1 + ctx, static_cast<uint64_t>(g.p(15)) | static_cast<uint64_t>(mxl) << 2 | static_cast<uint64_t>(g.u(2)) << 5 |
                                 static_cast<uint64_t>(g.u(6)) << 6 | static_cast<uint64_t>(g.u(2)) << 9 | static_cast<uint64_t>(g.u(4)) << 19 |
                                 static_cast<uint64_t>(g.bits(12)) << 32);
        ad.add(MIPTBP1_1 + ctx, (0x2000 + g.u(0x1800)) | static_cast<uint64_t>(1) << 14 | static_cast<uint64_t>(0x2000 + g.u(0x1800)) << 20 |
                                    static_cast<uint64_t>(1) << 34 | static_cast<uint64_t>(0x2000 + g.u(0x1800)) << 40 | static_cast<uint64_t>(1) << 54);
        ad.add(CLAMP_1 + ctx, g.u(4) | static_cast<uint64_t>(g.u(4)) << 2 | static_cast<uint64_t>(g.u(64)) << 4 | static_cast<uint64_t>(g.u(64)) << 14 |
                                  static_cast<uint64_t>(g.u(64)) << 24 | static_cast<uint64_t>(g.u(64)) << 34);
        ad.add(ALPHA_1 + ctx, g.u(3) | g.u(3) << 2 | g.u(3) << 4 | g.u(3) << 6 | static_cast<uint64_t>(g.u(256)) << 32);
        ad.add(TEST_1 + ctx, g.p(50) | g.u(8) << 1 | g.u(256) << 4 | g.u(4) << 12 | g.p(30) << 14 | g.p(50) << 15 | g.p(70) << 16 | g.u(4) << 17);
        ad.add(FBA_1 + ctx, g.p(20));
    }
    ad.add(TEXA, g.u(256) | static_cast<uint64_t>(g.p(50)) << 15 | static_cast<uint64_t>(g.u(256)) << 32);
    ad.add(FOGCOL, g.bits(24));
    ad.add(PABE, g.p(20));
    ad.add(COLCLAMP, g.p(80));
    ad.add(DTHE, g.p(10));
    ad.add(PRMODECONT, g.p(70));
    ad.add(PRMODE, g.bits(11) & ~7ull);
    if (g.p(20)) ad.add(TEXCLUT, g.u(4) | g.u(64) << 6 | static_cast<uint64_t>(g.u(64)) << 12);
    ad.emit(s);
    // primitives: by PACKED (the forms the VU programs and the EE's 2D use) or REGLIST
    const int runs = 1 + static_cast<int>(g.u(4));
    for (int r = 0; r < runs; ++r) {
        const uint32_t type = g.u(7), iip = g.p(70), tme = g.p(60), fge = g.p(20), abe = g.p(40), fst = g.p(40), ctxt = g.p(30);
        const uint32_t prim = type | iip << 3 | tme << 4 | fge << 5 | abe << 6 | g.p(10) << 7 | fst << 8 | ctxt << 9;
        const uint32_t nv = 1 + g.u(9);
        auto xy = [&](uint32_t c) { return (2048 - 128 + c) * 16 + g.u(16); };
        auto vx = [&] { return xy(128 + g.u(200)); };
        if (g.p(30)) {
            // a VU program's triangles: PACKED ST, RGBAQ, XYZF2 (0x412), a triangle list or strip (with runs and a sink on PATH1, made at
            // once: packed_tris), now and then a vertex with the no-kick bit
            const uint32_t vprim = (g.p(50) ? 3u : 4u) | (prim & ~7u);
            s.tag(nv + 2, false, true, vprim, 0, 3, 0x412);
            for (uint32_t v = 0; v < nv + 2; ++v) {
                const float a = g.f(-0.5f, 1.5f), b = g.f(-0.5f, 1.5f), c = g.p(5) ? 0.0f : g.f(0.002f, 2.0f);
                uint32_t ab, bb, cb;
                std::memcpy(&ab, &a, 4), std::memcpy(&bb, &b, 4), std::memcpy(&cb, &c, 4);
                s.w32(ab, bb, cb, 0);
                s.w32(g.u(256), g.u(256), g.u(256), g.u(256));
                s.w32(vx(), vx(), static_cast<uint32_t>(g.bits(24) << 4), (g.u(256) << 4) | (g.p(8) ? 1u << 15 : 0));
            }
        } else if (g.p(70)) {
            // PACKED: [RGBAQ, ST or UV, XYZF2 or XYZ2 (or 3: no kick), FOG, A+D, NOP] chosen per run
            std::vector<uint32_t> regs = {0x1, fst ? 0x3u : 0x2u, g.p(50) ? 0x4u : 0x5u};
            if (g.p(20)) regs.insert(regs.begin(), 0xa);
            if (g.p(10)) regs.insert(regs.begin(), 0xf);
            uint64_t rmask = 0;
            for (size_t i = 0; i < regs.size(); ++i) rmask |= static_cast<uint64_t>(regs[i]) << (4 * i);
            s.tag(nv, false, true, prim, 0, static_cast<uint32_t>(regs.size()), rmask);
            for (uint32_t v = 0; v < nv; ++v)
                for (uint32_t r2 : regs) {
                    const bool nokick = g.p(5);
                    switch (r2) {
                    case 0x1: s.w32(g.u(256), g.u(256), g.u(256), g.u(256)); break;  // (PACKED: Q is ST's)
                    case 0x2: {
                        const float a = g.f(-0.5f, 1.5f), b = g.f(-0.5f, 1.5f), c = g.p(10) ? 0.0f : g.f(0.002f, 2.0f);
                        uint32_t ab, bb, cb;
                        std::memcpy(&ab, &a, 4), std::memcpy(&bb, &b, 4), std::memcpy(&cb, &c, 4);
                        s.w32(ab, bb, cb, 0);
                        break;
                    }
                    case 0x3: s.w32(g.u(1024 * 16), g.u(1024 * 16), 0, 0); break;
                    case 0x4: s.w32(vx(), vx(), g.bits(24) << 4, (g.u(256) << 4) | (nokick ? 1u << 15 : 0)); break;
                    case 0x5: s.w32(vx(), vx(), static_cast<uint32_t>(g.bits(32)), nokick ? 1u << 15 : 0); break;
                    case 0xa: s.w32(0, 0, 0, g.u(256) << 4); break;
                    default: s.u64(g.rng(), g.rng()); break;
                    }
                }
        } else {
            // REGLIST: PRIM by the tag, then RGBAQ / ST / UV / XYZ2 / XYZF3 pairs (an odd count: its last half quadword padding)
            const uint64_t pick[] = {0x1, 0x2, 0x3, 0x5, 0x4, 0xc, 0xd, 0xa};
            std::vector<uint64_t> regs = {0x1, fst ? 0x3u : 0x2u, pick[3 + g.u(5)]};
            uint64_t rmask = 0;
            for (size_t i = 0; i < regs.size(); ++i) rmask |= regs[i] << (4 * i);
            s.tag(nv, false, true, prim, 1, static_cast<uint32_t>(regs.size()), rmask);
            std::vector<uint64_t> dw;
            for (uint32_t v = 0; v < nv; ++v)
                for (uint64_t r2 : regs) {
                    float a = g.f(-0.5f, 1.5f), b = g.f(-0.5f, 1.5f);
                    uint32_t ab, bb;
                    std::memcpy(&ab, &a, 4), std::memcpy(&bb, &b, 4);
                    switch (r2) {
                    case 0x1: { const float q = g.f(0.002f, 2.0f); uint32_t qb; std::memcpy(&qb, &q, 4); dw.push_back(g.bits(32) | static_cast<uint64_t>(qb) << 32); break; }
                    case 0x2: dw.push_back(ab | static_cast<uint64_t>(bb) << 32); break;
                    case 0x3: dw.push_back(g.u(1024 * 16) | static_cast<uint64_t>(g.u(1024 * 16)) << 16); break;
                    case 0x4: case 0xc: dw.push_back(vx() | static_cast<uint64_t>(vx()) << 16 | g.bits(24) << 32 | g.bits(8) << 56); break;
                    case 0xa: dw.push_back(g.bits(8) << 56); break;
                    default: dw.push_back(vx() | static_cast<uint64_t>(vx()) << 16 | g.bits(32) << 32); break;
                    }
                }
            if (dw.size() & 1) dw.push_back(0);
            for (size_t i = 0; i < dw.size(); i += 2) s.u64(dw[i], dw[i + 1]);
        }
    }
    // now and then a local -> host transfer of a frame's rectangle, and FINISH
    if (g.p(15)) {
        ad.add(BITBLTBUF, (g.u(8) * 32) | static_cast<uint64_t>(4) << 16 | static_cast<uint64_t>(kUpPsm[g.u(9)]) << 24);
        ad.add(TRXPOS, g.u(64) | static_cast<uint64_t>(g.u(64)) << 16);
        ad.add(TRXREG, (1 + g.u(32)) | static_cast<uint64_t>(1 + g.u(32)) << 32);
        ad.add(TRXDIR, 1);
    }
    if (g.p(10)) ad.add(FINISH, 0);
    ad.emit(s);
    (void)k;
}

struct Pair {
    A::Gs a;
    B::Gs b;
    std::vector<A::Primitive> pa;
    std::vector<B::Primitive> pb;
    bool draw = true;
    Pair(bool batch, bool draw_) : draw(draw_) {
        a.set_primitive_sink([this](A::Primitive& p) {
            if (draw) A::raster(a, p);
            pa.push_back(p);
        });
        b.set_primitive_sink([this](B::Primitive& p) {
            if (draw) B::raster(b, p);
            pb.push_back(p);
        });
        a.set_batch_runs(batch);
        b.set_batch_runs(batch);
    }
    // the same data to both, then the kicks compared in order (with a sink the primitives come during the call: a draws all of
    // its own first, then b; each raster sees its own memory only, so the order between them does not matter)
    void feed(const uint8_t* p, uint32_t qwc, int path) {
        const bool vu = path == 0;
        const uint32_t start = path == 1 ? B::Gs::kGifPath2 : path == 0 ? 0x1230 : 0;
        if (a.packed_ok() != b.packed_ok()) fail("packed_ok");
        if (vu && a.packed_ok()) ++g_packed;
        a.gif_kicked(p, qwc, vu, path == 1 ? A::Gs::kGifPath2 : start);
        b.gif_kicked(p, qwc, vu, start);
        compare_now();
    }
    void compare_now() {
        ++g_checks;
        if (pa.size() != pb.size()) fail("primitive count " + std::to_string(pa.size()) + " / " + std::to_string(pb.size()));
        for (size_t i = 0; i < pa.size() && i < pb.size(); ++i) compare(pa[i], pb[i]);
        pa.clear();
        pb.clear();
        if (std::memcmp(a.vram(), b.vram(), A::kVram) != 0) {
            size_t at = 0;
            while (a.vram()[at] == b.vram()[at]) ++at;
            fail("local memory, from byte " + std::to_string(at));
        }
        for (uint32_t r = 0; r < A::Gs::kRegs; ++r)
            if (a.reg(r) != b.reg(r)) {
                fail("register " + std::to_string(r));
                break;
            }
        if (a.finish_count() != b.finish_count() || a.generation() != b.generation()) fail("FINISH / generation");
        // a local -> host transfer: both read whole
        while (a.image_read_pending() || b.image_read_pending()) {
            uint8_t da[16 * 64], db[16 * 64];
            const uint32_t na = a.image_read_pending() ? a.read_image(da, 64) : 0, nb = b.image_read_pending() ? b.read_image(db, 64) : 0;
            if (na != nb || std::memcmp(da, db, 16 * na) != 0) {
                fail("local -> host transfer");
                break;
            }
            if (na == 0) break;
        }
    }
};


// ---- the VIF1 chain ----
// EE memory for both: rac2 reads it through ee_ram_ptr_read (its stubs' g_ram), the engine's through Hooks::ee. The skips: rac2's
// set_chain_skips (ranges without program starts: rac2 kicks those without the program's start, the engine's hook would give it),
// the engine's Hooks::chain_skip.
constexpr uint32_t kEe = 4u << 20;
std::vector<uint8_t> g_ee(kEe + (2u << 20), 0);  // (slack: a tag's data is read past its start without a bound, as rac2 does)

struct ChainHooks : A::Hooks {
    std::vector<std::pair<uint32_t, uint32_t>> skips;
    uint32_t tags = 0, ended = 0;
    const uint8_t* ee(uint32_t addr, uint32_t) override { return addr - 1u < kEe - 1 ? g_ee.data() + addr : nullptr; }
    bool chain_skip(uint32_t addr) override {
        for (auto& [a, b] : skips)
            if (addr >= a && addr <= b) return true;
        return false;
    }
    void chain_tag(A::Gs&, uint32_t, bool) override { ++tags; }
    void chain_end(A::Gs&) override {
        skips.clear();
        ++ended;
    }
};
struct EngineVu : A::Vif1 {
    FakeVu1 v;
    uint32_t data_bytes(uint32_t code) override { return v.data_bytes(code); }
    void command(uint32_t code, const uint8_t* data, const Kick& kick) override { v.command(code, data, kick); }
};

// a VIF stream of `n` pieces: DIRECT with a scene's GIF data, UNPACK of a scene's GIF data then MSCAL, NOP / MARK / FLUSH, STMASK,
// STROW, MPG
std::vector<uint8_t> vif_piece(Gen& g, uint32_t k) {
    std::vector<uint8_t> v;
    auto code = [&](uint32_t c) { for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(c >> (8 * i))); };
    auto align16 = [&] { while (v.size() % 16 != 12) code(0); };  // (a DIRECT's code at a quadword's last word: its data aligned)
    const uint32_t what = g.u(8);
    Stream s;
    if (what <= 1 || what == 6) scene(g, s, k);
    if (what == 0 && s.qwc() != 0 && s.qwc() < 4000) {
        align16();
        code(0x50000000u | static_cast<uint32_t>(s.qwc()));
        v.insert(v.end(), s.q.begin(), s.q.end());
    } else if (what == 1 && s.qwc() != 0 && s.qwc() <= 256) {
        const uint32_t at = g.u(1024 - static_cast<uint32_t>(s.qwc()) + 1);
        code(0x6c000000u | (static_cast<uint32_t>(s.qwc()) & 0xff) << 16 | at);
        v.insert(v.end(), s.q.begin(), s.q.end());
        code((g.p(80) ? 0x14000000u : 0x17000000u) | at);
    } else if (what == 6 && s.qwc() != 0 && s.qwc() <= 256) {
        // an UNPACK at a quadword's last word, no MSCAL: its data ends on a quadword (the tag's data may end there too); a later
        // piece's MSCAL or MSCNT kicks it
        align16();
        code(0x6c000000u | (static_cast<uint32_t>(s.qwc()) & 0xff) << 16 | g.u(4) * 256);
        v.insert(v.end(), s.q.begin(), s.q.end());
    } else if (what == 7) {
        code(g.p(50) ? 0x14000000u | g.u(4) * 256 : 0x17000000u);
    } else if (what == 2) {
        code(g.p(50) ? 0x07000000u | g.u(0x10000) : 0x11000000u);
    } else if (what == 3) {
        code(0x20000000u);
        code(static_cast<uint32_t>(g.rng()));
    } else if (what == 4) {
        code(0x30000000u);
        for (int i = 0; i < 4; ++i) code(static_cast<uint32_t>(g.rng()));
    } else {
        const uint32_t n = 1 + g.u(4);
        code(0x4a000000u | n << 16);
        for (uint32_t i = 0; i < 2 * n; ++i) code(static_cast<uint32_t>(g.rng()));
    }
    return v;
}

// A chain in EE memory: tags CNT / NEXT / REF / REFS / CALL (to a sub chain ending RET) / RET, ended by END or REFE or by `end`.
// Each tag's codes at 8 and 12: NOPs, or at 12 a DIRECT whose data is the tag's (the first quadwords). The rest of its data a stream.
struct Chain {
    uint32_t first = 0, end = 0;
    std::vector<std::pair<uint32_t, uint32_t>> skips;
};
Chain make_chain(Gen& g, uint32_t k) {
    std::fill(g_ee.begin(), g_ee.begin() + kEe, 0);
    uint32_t heap = 0x10000;  // (the tags' and data's room, upwards)
    auto room = [&](uint32_t bytes) {
        const uint32_t a = heap;
        heap += (bytes + 15) & ~15u;
        return a;
    };
    auto put_tag = [&](uint32_t at, uint32_t qwc, uint32_t id, uint32_t a, uint32_t c8, uint32_t c12) {
        const uint64_t lo = qwc | static_cast<uint64_t>(id) << 28 | static_cast<uint64_t>(a) << 32;
        std::memcpy(&g_ee[at], &lo, 8);
        std::memcpy(&g_ee[at + 8], &c8, 4);
        std::memcpy(&g_ee[at + 12], &c12, 4);
    };
    // a tag's data: a stream padded to quadwords; c12 a DIRECT over the first part when the stream starts with GIF data
    auto data_of = [&](uint32_t& c12) {
        std::vector<uint8_t> d;
        c12 = 0;
        if (g.p(30)) {
            Stream s;
            scene(g, s, k);
            if (s.qwc() != 0 && s.qwc() < 4000) {
                c12 = 0x50000000u | static_cast<uint32_t>(s.qwc());
                d = s.q;
            }
        }
        const int n = static_cast<int>(g.u(4));
        for (int i = 0; i < n; ++i) {
            auto p = vif_piece(g, k);
            d.insert(d.end(), p.begin(), p.end());
        }
        while (d.size() % 16 != 0) d.push_back(0);
        return d;
    };
    Chain c;
    const int tags = 2 + static_cast<int>(g.u(12));
    uint32_t at = room(16);
    c.first = at;
    for (int t = 0; t < tags; ++t) {
        uint32_t c12;
        std::vector<uint8_t> d = data_of(c12);
        const uint32_t qwc = static_cast<uint32_t>(d.size() / 16);
        const uint32_t c8 = g.p(20) ? 0x07000000u | g.u(0x10000) : 0;
        const bool last = t == tags - 1;
        const uint32_t kind = last ? (g.p(20) ? 99 : g.p(50) ? 7 : 0) : g.u(5);
        if (g.p(10)) c.skips.push_back({at, at});
        if (kind == 7 || kind == 99) {  // END: the data follows the tag (or the walk ends at `end`, no END)
            const uint32_t data = room(qwc * 16);
            std::memcpy(&g_ee[data], d.data(), d.size());
            put_tag(at, qwc, kind == 99 ? 1 : 7, 0, c8, c12);
            if (kind == 99) c.end = room(16);  // (a CNT, then `end`: the next tag's address)
            break;
        }
        if (kind == 0 || (last && kind == 0)) {  // REFE (last) or REF / REFS: the data elsewhere, the next tag after this one
            const uint32_t data = room(qwc * 16 + 4096) + 4096;
            std::memcpy(&g_ee[data], d.data(), d.size());
            put_tag(at, qwc, last ? 0 : (g.p(50) ? 3 : 4), data, c8, c12);
            if (last) break;
            at = room(16);
            continue;
        }
        if (kind == 1) {  // CNT: the data after the tag, the next tag after the data
            room(qwc * 16);
            std::memcpy(&g_ee[at + 16], d.data(), d.size());
            put_tag(at, qwc, 1, 0, c8, c12);
            at = room(16);
            continue;
        }
        if (kind == 2) {  // NEXT: the data after the tag, the next tag elsewhere
            room(qwc * 16);
            std::memcpy(&g_ee[at + 16], d.data(), d.size());
            const uint32_t next = room(16 + 256) + 256;
            put_tag(at, qwc, 2, next, c8, c12);
            at = next;
            continue;
        }
        // CALL: the data after the tag; a sub chain of a CNT then RET; back after the CALL's data
        room(qwc * 16);
        std::memcpy(&g_ee[at + 16], d.data(), d.size());
        const uint32_t sub = room(16);
        uint32_t s12;
        std::vector<uint8_t> sd = data_of(s12);
        room(sd.size());
        std::memcpy(&g_ee[sub + 16], sd.data(), sd.size());
        const uint32_t ret = room(16);
        put_tag(sub, static_cast<uint32_t>(sd.size() / 16), 1, 0, 0, s12);
        put_tag(ret, 0, 6, 0, 0, 0);
        put_tag(at, qwc, 5, sub, c8, c12);
        at = room(16);
        if (heap > kEe - (1u << 20)) break;
    }
    if (c.end == 0 && heap < kEe) {
        // (unterminated walks stop at a zero tag: REFE of nothing)
    }
    return c;
}

void run_chains(uint64_t seed, int chains) {
    Gen g(seed);
    rac2::ee_detail::g_ram = g_ee.data();
    rac2::ee_detail::g_read_last = kEe - 1;
    Pair pr(true, false);
    ChainHooks hk;
    EngineVu ev;
    pr.a.set_hooks(&hk);
    pr.a.set_vif1(&ev);
    g2_rac2_vu() = FakeVu1{};
    for (int k = 0; k < chains; ++k) {
        g_where = "chain seed " + std::to_string(seed) + " chain " + std::to_string(k);
        Chain c = make_chain(g, static_cast<uint32_t>(k));
        hk.skips = c.skips;
        std::vector<B::Gs::SkipRange> rs;
        for (auto& [a, b] : c.skips) rs.push_back({a, b, {}, 0, false});
        pr.b.set_chain_skips(rs);
        const uint64_t sk_a = pr.a.skipped_tags(), sk_b = pr.b.skipped_tags();
        if (g.p(50)) {
            A::Gs::ChainCapture cap;
            pr.a.capture_chain(c.first, c.end, cap);
            hk.skips = c.skips;  // (the walk on the capture asks again)
            pr.a.vif1_chain(cap);
        } else {
            pr.a.vif1_chain(c.first, c.end);
        }
        pr.b.vif1_chain(c.first, c.end);
        ++g_chains;
        g_tags += hk.tags;
        hk.tags = 0;
        if (pr.a.skipped_tags() - sk_a != pr.b.skipped_tags() - sk_b) fail("skipped tags");
        g_skipped += pr.a.skipped_tags() - sk_a;
        if (std::memcmp(ev.v.mem, g2_rac2_vu().mem, sizeof ev.v.mem) != 0) fail("VU1 memory");
        pr.compare_now();
        if (pr.a.gif_chain_end() != pr.b.gif_chain_end()) fail("gif_chain_end");
    }
}

void run(uint64_t seed, int scenes, bool batch) {
    Gen g(seed);
    Pair pr(batch, !batch);
    for (int k = 0; k < scenes; ++k) {
        g_where = std::string(batch ? "batched" : "drawn") + " seed " + std::to_string(seed) + " scene " + std::to_string(k);
        Stream s;
        scene(g, s, static_cast<uint32_t>(k));
        // handed over in pieces (a tag and its data may arrive in separate transfers), each on a path: PATH3 mostly, PATH2, a VU1 kick
        size_t at = 0;
        const size_t n = s.qwc();
        // (batched: the scene on PATH1 or PATH3, a VU program's kick or the GIF channel's -- PATH1 with whole triangle tags in one
        // transfer is packed_tris')
        const int path = batch && g.p(60) ? 0 : 2;
        while (at < n) {
            const size_t len = g.p(60) ? n - at : std::max<size_t>(1, g.u(static_cast<uint32_t>(n - at)) + 1);
            // (PATH3: a piece of a tag on another path would start that path's own tag; run_paths interleaves the paths)
            pr.feed(s.q.data() + 16 * at, static_cast<uint32_t>(len), path);
            at += len;
        }
        if (g.p(5)) {
            if (pr.a.gif_chain_end() != pr.b.gif_chain_end()) fail("gif_chain_end");
        }
    }
    // the display: both read their memory the same
    B::Pcrtc cb;
    A::Pcrtc ca;
    cb.pmode = ca.pmode = 1;
    cb.smode2 = ca.smode2 = 1;
    cb.dispfb1 = ca.dispfb1 = 4ull << 9;
    cb.display1 = ca.display1 = (2559ull << 32) | (447ull << 44);
    std::vector<uint32_t> ra, rb;
    int wa = 0, ha = 0, wb = 0, hb = 0;
    const bool oa = A::read_display(pr.a, ca, ra, wa, ha), ob = B::read_display(pr.b, cb, rb, wb, hb);
    if (oa != ob || wa != wb || ha != hb || ra != rb) fail("read_display");
}

// whole tags on each path, interleaved: each path's tag in progress kept apart
void run_paths(uint64_t seed, int scenes) {
    Gen g(seed);
    Pair pr(false, true);
    for (int k = 0; k < scenes; ++k) {
        g_where = "paths seed " + std::to_string(seed) + " scene " + std::to_string(k);
        Stream s[3];
        for (auto& st : s) scene(g, st, static_cast<uint32_t>(k));
        size_t at[3] = {0, 0, 0};
        for (;;) {
            int path = static_cast<int>(g.u(3));
            if (at[path] >= s[path].qwc()) {
                path = at[0] < s[0].qwc() ? 0 : at[1] < s[1].qwc() ? 1 : at[2] < s[2].qwc() ? 2 : -1;
                if (path < 0) break;
            }
            const size_t left = s[path].qwc() - at[path];
            const size_t len = std::max<size_t>(1, g.u(static_cast<uint32_t>(std::min<size_t>(left, 24))) + 1);
            pr.feed(s[path].q.data() + 16 * at[path], static_cast<uint32_t>(len), path);
            at[path] += len;
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    const int scenes = argc > 1 ? std::atoi(argv[1]) : 300;
    const int seeds = argc > 2 ? std::atoi(argv[2]) : 4;
    for (int sd = 1; sd <= seeds; ++sd) {
        run(static_cast<uint64_t>(sd), scenes, false);
        run(static_cast<uint64_t>(sd) * 7919, scenes, true);
        run_paths(static_cast<uint64_t>(sd) * 104729, scenes / 3);
        run_chains(static_cast<uint64_t>(sd) * 1299709, scenes / 2);
    }
    std::printf("g2: %ld VIF1 chains (%ld tags, %ld skipped) walked\n", g_chains, g_tags, g_skipped);
    std::printf("g2: %ld transfers (%ld on PATH1 with packed_tris), %ld primitives (%ld textures, %ld mip levels) compared: %s\n", g_checks,
                g_packed, g_prims, g_tex, g_mips,
                g_fails == 0 ? "the same" : (std::to_string(g_fails) + " differences").c_str());
    return g_fails == 0 ? 0 : 1;
}
