#pragma once
// rac/script/wasm_meter.h — a module made countable: every loop's head calls an empty function added at the module's end, so
// the interpreter passes its call hook (m3_Yield, wasm_host.cpp) once an iteration as it does once a call, and the host can
// end a call that goes on too long. The count is the module's own, not the clock's: the same calls stop at the same step on
// every machine. The added function comes last, so no index in the module moves.
#include <cstdint>
#include <string>
#include <vector>

namespace rac::script {

// `wasm` rewritten in place (left as it is when it has no loop). False, and why, when it is no module or uses an instruction
// this does not know (SIMD, threads: the interpreter has neither).
bool meter_loops(std::vector<std::uint8_t>& wasm, std::string& why);

}  // namespace rac::script
