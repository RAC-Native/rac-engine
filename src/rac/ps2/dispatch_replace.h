#pragma once
#include <rac/ps2/dispatch.h>

namespace RAC_PS2_NS {
// Startup only, after registering translations. Replace an exact overlay entry,
// retaining its exchange mask. A missing entry returns null and stays absent.
TrFn dispatch_replace_tr(uint32_t addr, int overlay, TrFn replacement);
}  // namespace RAC_PS2_NS
