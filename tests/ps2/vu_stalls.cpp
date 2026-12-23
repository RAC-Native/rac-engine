// RAC_KNOB_VU_OPERAND_STALLS: random straight programs (FMAC, the flags' reads, DIV / SQRT / RSQRT / WAITQ, moves, loads, stores,
// integer ops) on Deadlocked's own interpreter and on the engine's with the knob: the same registers and memory. The engine's
// without it is run too: it must differ on some (the programs do meet the stalls).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
extern "C" void run_own(const uint64_t*, size_t, uint32_t*, uint8_t*);
extern "C" void run_on(const uint64_t*, size_t, uint32_t*, uint8_t*);
extern "C" void run_off(const uint64_t*, size_t, uint32_t*, uint8_t*);
int main() {
    std::mt19937 g(5);
    auto r = [&](uint32_t n) { return static_cast<uint32_t>(g() % n); };
    int differ = 0, off = 0;
    constexpr int kPrograms = 200000;
    for (int k = 0; k < kPrograms; ++k) {
        std::vector<uint64_t> prog;
        const uint32_t n = 8 + r(40);
        for (uint32_t i = 0; i < n + 2; ++i) {
            const uint32_t d = r(16) << 21, t = r(8) << 16, s = r(8) << 11, fd = (1 + r(7)) << 6;
            uint32_t u = 0x2ff;  // NOP
            if (r(4) != 0) {
                static const uint32_t fn[] = {0x00, 0x05, 0x08, 0x0e, 0x18, 0x1b, 0x1c, 0x20, 0x21, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f};
                static const uint32_t sp[] = {0x02, 0x0a, 0x10, 0x12, 0x14, 0x16, 0x1d, 0x1f, 0x28, 0x29, 0x2a, 0x2e};
                if (r(3) != 0) u = d | t | s | fd | fn[r(17)];
                else {
                    const uint32_t o = sp[r(12)];
                    u = (o == 0x1f || o == 0x2e ? 0xeu << 21 : d) | t | s | (o >> 2) << 6 | 0x3c | (o & 3);
                }
            }
            auto low2 = [&](uint32_t o, uint32_t hi) { return 0x80000000u | hi | t | s | (o >> 2) << 6 | 0x3c | (o & 3); };
            uint32_t l = 0x8000033c;  // (MOVE with no lane)
            switch (r(14)) {
                case 0: l = low2(0x38, r(16) << 21); break;             // DIV
                case 1: l = low2(0x39, r(4) << 23); break;              // SQRT
                case 2: l = low2(0x3a, r(16) << 21); break;             // RSQRT
                case 3: l = low2(0x3b, 0); break;                       // WAITQ
                case 4: l = low2(0x30, d); break;                       // MOVE
                case 5: l = low2(0x31, d); break;                       // MR32
                case 6: l = low2(0x3d, d); break;                       // MFIR
                case 7: l = low2(0x3c, r(4) << 21); break;              // MTIR
                case 8: l = d | t | s | r(64); break;                   // LQ
                case 9: l = 0x01u << 25 | d | t | s | r(64); break;     // SQ
                case 10: l = 0x04u << 25 | (1u << (21 + r(4))) | t | s | r(64); break;  // ILW
                case 11: l = 0x1au << 25 | t | s; break;                // FMAND
                case 12: l = 0x12u << 25 | r(4096); l = r(2) != 0 ? l : 0x16u << 25 | t | r(2048); break;  // FCAND / FSAND
                default: l = 0x80000000u | t | s | fd | (0x30 + r(2)); break;   // IADD / ISUB
            }
            if (i == n - 1) u |= 0x40000000;  // the E bit, its delay slot after it
            prog.push_back(static_cast<uint64_t>(u) << 32 | l);
        }
        uint32_t in[160] = {};
        for (int i = 0; i < 132; ++i) {
            const float f = (static_cast<float>(g() % 4001) - 2000.0f) / 64.0f;
            std::memcpy(&in[i], &f, 4);
        }
        in[0] = in[1] = in[2] = 0, in[3] = 0x3f800000;
        for (int i = 0; i < 8; ++i) in[132 + i] = g() & 0x00ff00ff;
        in[132] &= 0xffff0000;
        in[140] = in[141] = in[142] = in[143] = 0x3f800000;
        std::vector<uint8_t> m(16384), ma, mb, mc;
        for (auto& b : m) b = static_cast<uint8_t>(g() & 0x3f);
        uint32_t a[160], b[160], c[160];
        std::memcpy(a, in, sizeof in), std::memcpy(b, in, sizeof in), std::memcpy(c, in, sizeof in);
        ma = mb = mc = m;
        run_own(prog.data(), prog.size(), a, ma.data());
        run_on(prog.data(), prog.size(), b, mb.data());
        run_off(prog.data(), prog.size(), c, mc.data());
        if (std::memcmp(a, b, sizeof a) != 0 || ma != mb) {
            if (differ++ == 0)
                for (int i = 0; i < 160; ++i)
                    if (a[i] != b[i]) std::printf("program %d word %d: own %08x engine %08x\n", k, i, a[i], b[i]);
        }
        off += std::memcmp(b, c, sizeof b) != 0 || mb != mc;
    }
    std::printf("%d programs: %d differ from the game's own; without the knob %d differ\n", kPrograms, differ, off);
    return differ != 0 || off == 0;
}
