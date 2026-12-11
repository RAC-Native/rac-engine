// (M26) The slow path's hand-off to the bridge guard (rac3's src/game/bridge/guard.h): once a guard is installed, ee_memory turns
// its inline paths off (the RAM's, the scratchpad's, a journal's seen pages), so that every access through ee_ram_ptr /
// ee_read / ee_write and the generated code's loads and stores reaches ee_ram_ptr_slow, which hands it to the guard after
// resolving it. Not installed (the default), the slow path tests one pointer and nothing else changes.
// A header of its own (not ee_memory.h, which every level unit includes).
#pragma once
// rac/ps2/ee_guard.h (A5): rac3's (56bb808). rac1's ee_memory (RAC_PS2_EE_SESSION) calls rac::verify's guard directly.

#include <rac/ps2/ns.h>
#include <rac/ps2/ee_types.h>

namespace RAC_PS2_NS {

// an access's kind: a read (ee_read), a write of `size` bytes (ee_write), or a host pointer taken (ee_ram_ptr: read or
// written through it, size 0)
enum class EeAccess : u8 { Read = 1, Write = 2, Pointer = 3 };
// `addr` resolved (RAM below 32 MB, the mirrors folded; the scratchpad at 0x70000000), `caller` ee_ram_ptr_slow's return
// address, `cfa` its call frame address
using EeGuardFn = void (*)(u32 addr, u32 size, EeAccess kind, const void* caller, const void* cfa);
// Installs the guard (once, before the host's other threads start; nullptr: none)
void ee_guard_install(EeGuardFn fn);
bool ee_guard_installed();

}  // namespace RAC_PS2_NS

