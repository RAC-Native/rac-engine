// MAXx .. MINIw with the broadcast register as the destination too: every lane is worked out with the lane as it was before.
#include <rac/ps2/vu_interpreter.h>

#include <cstdio>

using namespace RAC_PS2_NS;

int main() {
    int fails = 0;
    static VUState s;
    for (uint32_t fn = 0x10; fn < 0x18; ++fn)
        for (uint32_t dest = 1; dest < 16; ++dest)
            for (int bigger = 0; bigger < 2; ++bigger) {  // (vf1's lanes over vf2's, or under)
                float want[4];
                const uint32_t bc = fn & 3;
                for (uint32_t l = 0; l < 4; ++l) {
                    s.vf[1].f[l] = static_cast<float>(l + 1) + (bigger != 0 ? 10.0f : 0.0f);
                    s.vf[2].f[l] = static_cast<float>(l + 5);
                }
                for (uint32_t l = 0; l < 4; ++l) {
                    const float a = s.vf[1].f[l], b = s.vf[2].f[bc];
                    want[l] = ((dest >> (3 - l)) & 1) == 0 ? s.vf[2].f[l] : (fn < 0x14 ? a > b : a < b) ? a : b;
                }
                execute_cop2_instruction(s, 0x4a000000u | dest << 21 | 2u << 16 | 1u << 11 | 2u << 6 | fn, nullptr, false);  // vf2 = op(vf1, vf2.bc)
                for (uint32_t l = 0; l < 4; ++l)
                    if (s.vf[2].f[l] != want[l]) {
                        std::printf("FAIL %s%c dest %x lane %u: %g, not %g\n", fn < 0x14 ? "MAX" : "MINI", "xyzw"[bc], dest, l, static_cast<double>(s.vf[2].f[l]),
                                    static_cast<double>(want[l]));
                        ++fails;
                    }
            }
    std::printf("vu_minmax: %d failed\n", fails);
    return fails != 0;
}
