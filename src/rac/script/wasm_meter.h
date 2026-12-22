#pragma once
// rac/script/wasm_meter.h — a mod's WebAssembly with a step counter put in by the host (docs/modding.md, section 5): the
// time limit of a call, which wasm3 does not have. Before the interpreter sees the module, the host adds one exported mutable
// i64 global (kFuelExport) and, at the start of every function and of every loop's body, code that takes that piece's cost
// from it and traps (`unreachable`) when it drops below zero. A cost is the number of instructions the piece runs before the
// next check (a loop's body without the loops inside it, a function's body likewise), so the counter counts the module's
// instructions, more or less, the same on every machine: the limit is deterministic, a mod stops at the same point on every
// peer. Recursion is bounded by the interpreter's stack, a loop by the counter.
//
// The module is read with every length and count checked against its bytes; what the host cannot read whole, or an
// instruction it does not know (SIMD, threads, exceptions, GC), refuses the module. A module that names the counter itself (a
// global.set or global.get of an index past its own globals, an export of it, an export already called kFuelExport) is refused:
// the counter is the host's alone. No wasm3 here: tests/script checks it on its own.

#include <cstdint>
#include <string>
#include <vector>

namespace rac::script {

inline constexpr const char* kFuelExport = "__rac_fuel";

struct Metered {
    std::vector<std::uint8_t> wasm;  // the module with the counter
    std::uint32_t fuel_global = 0;   // the counter's global index
    std::uint32_t checks = 0;        // the checks put in (functions + loops)
};

// The module `in` with the counter, its first value `initial` (what the start function, if any, may use); false (`error`
// says why) when it is refused.
bool meter_module(const std::vector<std::uint8_t>& in, std::int64_t initial, Metered* out, std::string* error);

}  // namespace rac::script
