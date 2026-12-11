#pragma once
#include <rac/ps2/ns.h>

#include <rac/ps2/vu_interpreter.h>
#include <vector>

namespace RAC_PS2_NS {

/**
 * vu_execute_xgkick
 * Parses the GIF tag at the given VU memory address and extracts GS primitives
 * from the packed data. Appends them to the provided vector.
 */
void vu_execute_xgkick(VUState& state, uint32_t addr, std::vector<GsPrimitive>& primitives);

} // namespace RAC_PS2_NS

