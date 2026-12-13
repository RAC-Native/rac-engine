// rac/ps2/iop_ram.h (stage A5): rac3's (56bb808) and rac1's, the same but iop_ram_reset (rac3's)
// The IOP's 2 MB of RAM on the host: what the EE puts there by SIF DMA (sceSifSetDma) and the
// host IOP modules (src: runtime/iop) read and answer from.
#pragma once
#include <rac/ps2/ns.h>

#include <cstdint>

namespace RAC_PS2_NS {

constexpr uint32_t kIopRamSize = 0x200000;
uint8_t* iop_ram();  // kIopRamSize bytes, zeroed at start
void iop_ram_reset();  // (rac3's; not with RAC_KNOB_SIF_FULL 0)

}  // namespace RAC_PS2_NS
