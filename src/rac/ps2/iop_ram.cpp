#include <rac/ps2/iop_ram.h>
#include <rac/core/env.h>
#if !defined(RAC_KNOB_SIF_FULL)
#define RAC_KNOB_SIF_FULL 1
#endif

#include <vector>

namespace RAC_PS2_NS {

uint8_t* iop_ram() {
    static std::vector<uint8_t> ram(kIopRamSize, 0);
    return ram.data();
}

#if RAC_KNOB_SIF_FULL
void iop_ram_reset() {
    uint8_t* r = iop_ram();
    for (uint32_t i = 0; i < kIopRamSize; ++i) r[i] = 0;
}
#endif

}  // namespace RAC_PS2_NS
