// rac/ps2/ee_callback.h (stage A5): rac3's (56bb808).
// The game's own functions the hardware layer calls back: an RPC's end function (rac/ps2/sif_rpc.h), an interrupt or
// DMA handler (runtime/kernel/ee_kernel.h). The runner is set by the game's side (src/game/dispatch.cpp: through the
// dispatcher; the oracle: in its interpreter while the original runs).
#pragma once
#include <rac/ps2/ns.h>

#include <cstdint>
#include <functional>

namespace RAC_PS2_NS {

// (fn: the EE function's address; a0 .. a2 its arguments)
using EeCallRunner = std::function<void(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2)>;
void ee_set_call_runner(EeCallRunner runner);
const EeCallRunner& ee_call_runner();
// Runs `fn` through the runner (nothing, with a message, when none is set).
void ee_call_back(uint32_t fn, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0);

}  // namespace RAC_PS2_NS
