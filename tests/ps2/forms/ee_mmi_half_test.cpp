// RAC_KNOB_EE_MMI_HALF through ee_exec_alu. Lane order from the EE Core Instruction Set Manual and
// PCSX2's MMI.cpp (PMSUBH, PREVH and PSLLH). Without the knob the instructions are refused.
#include <rac/ps2/ee_interpreter.h>

#include "check.h"

#include <cstring>
#include <random>

namespace t {
uint32_t hw_read32(uint32_t) { return 0; }
void hw_write32(uint32_t, uint32_t) {}
}  // namespace t

namespace {
using t::u128;
int16_t half(const u128& v, int i) { return static_cast<int16_t>((i < 4 ? v.lo : v.hi) >> (16 * (i & 3))); }
uint32_t word(const u128& v, int i) { return static_cast<uint32_t>((i < 2 ? v.lo : v.hi) >> (32 * (i & 1))); }
void set_half(u128& v, int i, int16_t x) {
    uint64_t& d = i < 4 ? v.lo : v.hi;
    d = (d & ~(0xffffull << (16 * (i & 3)))) | static_cast<uint64_t>(static_cast<uint16_t>(x)) << (16 * (i & 3));
}
void set_word(u128& v, int i, uint32_t x) {
    uint64_t& d = i < 2 ? v.lo : v.hi;
    d = (d & ~(0xffffffffull << (32 * (i & 1)))) | static_cast<uint64_t>(x) << (32 * (i & 1));
}
bool same(const u128& a, const u128& b) { return a.lo == b.lo && a.hi == b.hi; }
constexpr uint32_t mmi(uint32_t rs, uint32_t rt, uint32_t rd, uint32_t sa, uint32_t fn) { return 0x1cu << 26 | rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn; }
}  // namespace

int main() {
    std::mt19937_64 rng(3);
    auto reg = [&] {
        u128 v{rng(), rng()};
        if (rng() % 4 == 0) set_half(v, static_cast<int>(rng() % 8), INT16_MIN);
        return v;
    };
#if defined(RAC_PS2_EE_MMI_HALF) && RAC_PS2_EE_MMI_HALF
    const int runs = 100000;
#else
    const int runs = 1;
#endif
    for (int k = 0; k < runs && g_bad == 0; ++k) {
        const u128 rs = reg(), rt = reg(), lo0 = reg(), hi0 = reg(), rd0 = reg();
        u128 rd = rd0, lo = lo0, hi = hi0, wd = rd0, wlo = lo0, whi = hi0;
        uint64_t sa = 0;
        // Include the Orxon instruction (t1,t1,t0), both aliases and a discarded GPR result.
        constexpr uint32_t destinations[] = {9, 8, 0, 6};
        const uint32_t dest = destinations[k % 4];
        for (const uint32_t op : {0x10u, 0x14u}) {
            u128 lhs = rs, rhs = rt;
            rd = rd0;
            u128& out = dest == 9 ? lhs : dest == 8 ? rhs : rd;
            wd = out;
            lo = wlo = lo0;
            hi = whi = hi0;
#if defined(RAC_PS2_EE_MMI_HALF) && RAC_PS2_EE_MMI_HALF
            // Products 0,1,4,5 update LO and 2,3,6,7 update HI. Only the even products contribute to rd.
            for (int i = 0; i < 8; ++i) {
                u128& acc = (i & 2) == 0 ? wlo : whi;
                const int at = (i & 1) + (i >= 4 ? 2 : 0);
                const int64_t product = static_cast<int64_t>(half(rs, i)) * half(rt, i);
                set_word(acc, at, static_cast<uint32_t>(word(acc, at) + (op == 0x10 ? product : -product)));
            }
            wd = {};
            if (dest != 0) {
                set_word(wd, 0, word(wlo, 0)), set_word(wd, 1, word(whi, 0)), set_word(wd, 2, word(wlo, 2)), set_word(wd, 3, word(whi, 2));
            }
#endif
            t::ee_exec_alu(mmi(9, 8, dest, op, 0x09), lhs, rhs, out, lo, hi, sa);
            check(same(out, wd) && same(lo, wlo) && same(hi, whi), op == 0x10 ? "PMADDH" : "PMSUBH");
        }
        lo = wlo = lo0;
        hi = whi = hi0;
        rd = wd = rt;
#if defined(RAC_PS2_EE_MMI_HALF) && RAC_PS2_EE_MMI_HALF
        for (int i = 0; i < 8; ++i) set_half(wd, i, half(rt, i < 4 ? 3 - i : 11 - i));
#endif
        t::ee_exec_alu(mmi(0, 8, 8, 0x1b, 0x09), {}, rd, rd, lo, hi, sa);
        check(same(rd, wd) && same(lo, wlo) && same(hi, whi), "PREVH");
        const int shift = (k + 1) & 31;
        rd = wd = rt;
#if defined(RAC_PS2_EE_MMI_HALF) && RAC_PS2_EE_MMI_HALF
        for (int i = 0; i < 8; ++i) set_half(wd, i, static_cast<int16_t>(static_cast<uint16_t>(half(rt, i)) << (shift % 16)));
#endif
        t::ee_exec_alu(mmi(0, 25, 25, shift, 0x34), {}, rd, rd, lo, hi, sa);
        check(same(rd, wd) && same(lo, wlo) && same(hi, whi), "PSLLH");
        rd = wd = rd0, lo = wlo, hi = whi;
#if defined(RAC_PS2_EE_MMI_HALF) && RAC_PS2_EE_MMI_HALF
        // PINTEH: rt's even halfwords, rs's even halfwords in the odd places
        for (int i = 0; i < 8; i += 2) set_half(wd, i, half(rt, i)), set_half(wd, i + 1, half(rs, i));
#endif
        t::ee_exec_alu(mmi(4, 5, 6, 0x0a, 0x29), rs, rt, rd, lo, hi, sa);
        check(same(rd, wd) && same(lo, wlo) && same(hi, whi), "PINTEH");
    }
    return done(runs > 1 ? "ee_mmi_half" : "ee_mmi_half, the knob unset");
}
