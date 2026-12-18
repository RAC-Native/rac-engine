// rac/ps2/iop_modules.h, group iop, rac3's form (acdd3f4; docs/a5.md "Groups")
// The IOP's modules as host servers (runtime/sif/sif_rpc.h): what the game's EE code asks of them over SIF RPC, answered
// at once. The IOP is not emulated; each server does what the EE can observe of its module's answer.
//
// The servers by id (the ids the game binds, docs/reversing/iop.md): 0x80000592..0x8000059c the CD / DVD (cdvdfsv),
// 0x80000400 the memory card (mcserv), 0x80000100 / 0x80000101 the pad (padman), 0x80000001 / 0x80000003 /
// 0x80000006 the IOP's file, heap and module loading services, 0x123456 / 0x123457 the sound driver (989snd), 0x11 the
// game's own module. RAC3_SIF_LOG=1 prints every call.
#pragma once

#include <rac/ps2/ns.h>
#include <memory>

namespace RAC_PS2_NS {

// Registers every module's server (a fresh IOP: once at start, and by the oracle).
void iop_modules_start();
// (Deadlocked) Before iop_modules_start: the IOP kernel's heap (0x80000003) and loadfile (0x80000006) servers answer, for a game
// that loads its own IOP modules (each a host server: the load does nothing). Off (rac3): both unmodelled.
void iop_modules_set_loader(bool on);

// The IOP's own time (docs/decisions.md, decision 15): what the EE asks of the IOP that takes time on the PS2 (a read of
// the disc through the sound driver) is queued, and done when the IOP's time moves on: when the EE lets time pass (its
// delay loops and DelayThread, src/game/lib/libhw.h; later the vsyncs). Never inside the call that asked for it: the EE
// sees it in flight, as on the PS2.
void iop_advance();
bool iop_busy();  // work queued
// A vsync of the game: the IOP's 1/60 s (the sound driver's streams play on)
void iop_vsync();

// The modules' state as a whole (the oracle puts it back before each run of a case).
struct IopState;
std::shared_ptr<IopState> iop_state_save();
void iop_state_restore(const std::shared_ptr<IopState>& s);

}  // namespace RAC_PS2_NS
