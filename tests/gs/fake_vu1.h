#pragma once
// docs/gs.md G2a: one fake VU1 for both replicas' VIF1 walks (rac2's through its vu1:: stubs, the engine's through rac::gs::Vif1), so
// that the walk's data routing is what is compared. UNPACK (0x60..0x7f) takes NUM quadwords and writes them into its 16 KB of memory
// at IMM's quadword; MSCAL / MSCALF (0x14 / 0x15) kick the quadwords last unpacked at IMM as PATH1 GIF data, the program's start IMM;
// MSCNT (0x17) the last program's again; MPG (0x4a) takes NUM x 8 bytes; STROW / STCOL 16, STMASK 4; the rest none.
#include <cstdint>
#include <cstring>

struct FakeVu1 {
    uint8_t mem[16384] = {};
    uint32_t len[1024] = {};
    uint32_t last = 0;
    static uint32_t num(uint32_t code) {
        const uint32_t n = (code >> 16) & 0xff;
        return n == 0 ? 256 : n;
    }
    uint32_t data_bytes(uint32_t code) const {
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd >= 0x60) return num(code) * 16;
        if (cmd == 0x4a) return num(code) * 8;
        if (cmd == 0x30 || cmd == 0x31) return 16;
        if (cmd == 0x20) return 4;
        return 0;
    }
    template <class Kick>
    void command(uint32_t code, const uint8_t* data, Kick&& kick) {
        const uint32_t cmd = (code >> 24) & 0x7f, at = code & 0x3ff;
        if (cmd >= 0x60) {
            const uint32_t n = num(code);
            for (uint32_t k = 0; k < n; ++k) std::memcpy(mem + ((at + k) & 0x3ff) * 16, data + 16 * k, 16);
            len[at] = n;
        } else if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) {
            const uint32_t s = cmd == 0x17 ? last : at;
            last = s;
            const uint32_t q = len[s] < 1024 - s ? len[s] : 1024 - s;
            if (q != 0) kick(mem + s * 16, q, s);
        }
    }
};
