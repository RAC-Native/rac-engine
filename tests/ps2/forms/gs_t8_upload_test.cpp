// gs_emu=rac3's T8 uploads: the rows by byte shuffles (t8_run_simd: SSE4.1, or sse2neon on AArch64) against the pixel by pixel loop, from
// the same memory: its bytes, the range and the count of changed pixels, the transfer's position. The .cpp included: both are its own.
#include <rac/ps2/forms/gs_emu/rac3/gs_emu.cpp>

#include "check.h"

#include <random>

namespace t {
void hw_gs_finish() {}  // (the game's hardware registers: ee_hw)
}  // namespace t

int main() {
    using namespace t::gs;
#if RAC_PS2_GS_T8_SIMD
    if (upload_t8_mode() == 0) {
        std::printf("[gs_t8_upload] this CPU has no SSE4.1: not checked\n");
        return 0;
    }
    std::mt19937 rng(11);
    std::vector<uint8_t> a(VRAM), b, data;
    for (uint8_t& v : a) v = static_cast<uint8_t>(rng());
    b = a;
    uint64_t changed = 0;
    for (int k = 0; k < 3000 && g_bad == 0; ++k) {
        const uint32_t dbp = rng() % 0x4000, dbw = rng() % 21, sx = rng() % (k % 4 == 0 ? 2048 : 200), sy = rng() % (k % 4 == 0 ? 2048 : 200);
        const uint32_t w = 1 + rng() % 300, h = 1 + rng() % 40;
        data.resize(static_cast<size_t>(w) * h);
        for (uint8_t& v : data) v = static_cast<uint8_t>(k % 3 == 0 ? rng() % 2 : rng());
        uint32_t ax = 0, ay = 0, bx = 0, by = 0;
        for (size_t at = 0; at < data.size();) {  // (the data in parts, as IMAGE tags cut it)
            const uint32_t n = std::min<uint32_t>(static_cast<uint32_t>(data.size() - at), 16 * (1 + rng() % 200));
            uint32_t alo = VRAM, ahi = 0, blo = VRAM, bhi = 0;
            uint64_t apx = 0, bpx = 0, ach = 0, bch = 0;
            for (int twice = 0; twice < (k % 5 == 0 ? 2 : 1); ++twice) {  // (the same bytes again: nothing changes)
                uint32_t x = ax, y = ay;
                upload_rows<T8>(a.data(), dbp, dbw, sx, sy, w, h, data.data() + at, n, x, y, alo, ahi, apx, ach, false);
                if (twice == (k % 5 == 0 ? 1 : 0)) ax = x, ay = y;
                x = bx, y = by;
                upload_rows<T8>(b.data(), dbp, dbw, sx, sy, w, h, data.data() + at, n, x, y, blo, bhi, bpx, bch, true);
                if (twice == (k % 5 == 0 ? 1 : 0)) bx = x, by = y;
            }
            check(alo == blo && ahi == bhi && apx == bpx && ach == bch && ax == bx && ay == by, "the range, the counts, the position");
            changed += ach;
            at += n;
        }
        if (k % 100 == 99) check(a == b, "the memory");
    }
    check(changed > 1000000, "the uploads change the memory");
    return done("gs_t8_upload");
#else
    check(upload_t8_mode() == 0, "a pixel at a time on this CPU");
    return done("gs_t8_upload, no byte shuffles on this CPU");
#endif
}
