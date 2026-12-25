// RAC_KNOB_EE_MMI_HALF's PMADDH and PINTEH by ee_exec_alu, against the EE Core Instruction Set Manual's tables written out here. Without the
// knob: refused as before, the registers left alone.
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
#if defined(RAC_PS2_EE_MMI_HALF) && RAC_PS2_EE_MMI_HALF
        // PMADDH: halfword i's product into LO's words 0, 1, HI's 0, 1, LO's 2, 3, HI's 2, 3; rd: LO 0, HI 0, LO 2, HI 2
        for (int i = 0; i < 8; ++i) {
            u128& acc = (i & 2) == 0 ? wlo : whi;
            const int at = (i & 1) + (i >= 4 ? 2 : 0);
            set_word(acc, at, word(acc, at) + static_cast<uint32_t>(static_cast<int32_t>(half(rs, i)) * half(rt, i)));
        }
        set_word(wd, 0, word(wlo, 0)), set_word(wd, 1, word(whi, 0)), set_word(wd, 2, word(wlo, 2)), set_word(wd, 3, word(whi, 2));
#endif
        t::ee_exec_alu(mmi(4, 5, 6, 0x10, 0x09), rs, rt, rd, lo, hi, sa);
        check(same(rd, wd) && same(lo, wlo) && same(hi, whi), "PMADDH");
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
