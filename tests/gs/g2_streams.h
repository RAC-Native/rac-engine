// docs/gs.md G2a / G2b: the GIF streams both tests feed (random scenes: uploads, state, primitives by PACKED, REGLIST and a VU
// program's triangle tags, local -> host transfers, FINISH). In an anonymous namespace: each test's own copy.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>
#include <utility>
#include <vector>

namespace {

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

}  // namespace
