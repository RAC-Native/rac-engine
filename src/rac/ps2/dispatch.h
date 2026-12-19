// rac/ps2/dispatch.h: a game's functions by their original address, and the host's hook points (rac3's and Deadlocked's
// src/game/dispatch.h, one: Deadlocked's hooks by image, rac3's level 1 addresses and observer). Group `dispatch`.
//
// The original's indirect calls (jalr through a function pointer in EE memory: constructors, callbacks, the entry of a
// level's code): the ported function registered under the original's address, or a TODO_PORT naming it.
#pragma once
#include <rac/ps2/ns.h>

#include <rac/ps2/ee_regs.h>

#include <cstdint>

namespace RAC_PS2_NS {

using PortedFn = void (*)();
constexpr int kAnyOverlay = -1;

// What the dispatcher asks of a game, which defines it (a constant: the generated units register their functions before main).
struct DispatchGame {
    // the overlay in memory at the start: the boot module's id (rac3 0; Deadlocked -2, its level 0 being the front end)
    int boot_overlay;
    // the game's $gp (the same as its common.h's GP)
    uint32_t gp;
    // the name of an overlay that is no level ("the boot module"); nullptr for a level's
    const char* (*front_name)(int overlay);
    // the overlay in memory changed: a game's level map, the folded levels' tables (fold_select, docs/codegen.md); nullptr: nothing
    void (*overlay_changed)(int overlay);
    // the address, in the overlay in memory, of what level 1 has at `level1_addr` (0: none): the ports and hooks written against
    // level 1's addresses; nullptr: every address is the overlay's own
    uint32_t (*address_here)(uint32_t level1_addr);
    // whether level 1's ports (port_hook, rac/ps2/orig_regs.h) run in `overlay`, not level 1; nullptr: in none
    bool (*level1_ports_in)(int overlay);
};
extern const DispatchGame kDispatchGame;

// Registers the port of the original function at `addr` (a function of no arguments the original calls by address);
// `overlay` as dispatch_register_tr's.
void dispatch_register(uint32_t addr, PortedFn fn, int overlay = kAnyOverlay);
// The original's jalr to `addr`.
void dispatch_call(uint32_t addr);
// The same where what follows depends on the call having run (the front end, a level's code): an unported target is a
// PORT_FRONTIER, the game's thread stops there.
void dispatch_call_ported(uint32_t addr);

// A function in the generators' uniform ABI (tools/codegen/mkall.py): every argument register whole and f0 in, v0 / f0 back.
using TrFn = eer::TrRet (*)(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                            uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);
// Registers a function in the uniform ABI under the original's address (the generated units register theirs). `overlay`:
// the code it belongs to (the boot module and each level put their own code at the same addresses): the boot module's id, N level
// N, kAnyOverlay the core (the same in every one).
// `xmask`: the registers (bit n: register n) the function hands back through the register exchange (eer::g_xr,
// tools/codegen/regflow.py); an indirect call gives the caller its own values back for the others, as the EE's one
// register file has them after a callee that leaves them alone.
void dispatch_register_tr(uint32_t addr, TrFn fn, int overlay = kAnyOverlay, uint32_t xmask = 0);
// The registers the function registered under `addr` (in the overlay in memory) hands back through the exchange (its
// `xmask`; 0 when none is registered): the host's check of a hand port compares those (src/host/port_check.h).
uint32_t dispatch_xmask(uint32_t addr);
// The overlay in EE memory now (the boot module's id (kDispatchGame), N level N): its functions are the ones an address calls.
void dispatch_set_overlay(int overlay);
int dispatch_overlay();
// The original's jalr to `addr` from generated code: the registered function (uniform first, then a ported function of
// no arguments), else a TODO_PORT that returns 0.
eer::TrRet dispatch_tr(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                       uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);

// The host's hook points in the generated code (tools/codegen/gen/hooks.txt): a call to such an address runs the host's
// function set for it, which gets the generated callee (`orig`) to run instead or as well, else the callee itself.
using HookFn = eer::TrRet (*)(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                              uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);
// `overlay`: the image whose code the point is in (kAnyOverlay: every image's; one image's own is found first).
void dispatch_set_hook(uint32_t addr, HookFn fn, int overlay = kAnyOverlay);
// The host's function set for `addr` in `overlay` (else every image's; nullptr: none): a hook installed over another calls
// it in turn (the observers' chains, src/mrp/frame_hooks.h).
HookFn dispatch_hook_of(uint32_t addr, int overlay = kAnyOverlay);
eer::TrRet dispatch_hook(uint32_t addr, TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                         uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);
// A hook point called from hand-written code (a hand port calling a pass the host hooks): the hook set for `addr`, else
// the generated function registered under it in the overlay in memory (a TODO_PORT returning 0 when there is none), as a
// generated caller's call there runs it; the exchange's registers the callee does not hand back are left as they were.
eer::TrRet dispatch_hook_call(uint32_t addr, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0, uint64_t t0 = 0, uint64_t t1 = 0,
                              uint64_t t2 = 0, uint64_t t3 = 0, float f0 = 0, float f12 = 0, float f13 = 0, float f14 = 0, float f15 = 0,
                              float f16 = 0, float f17 = 0, float f18 = 0, float f19 = 0);

// (host) An observer of the calls dispatch_tr makes, the original's jalr and a hand port's call by address: before (`after`
// false) and after each; it changes nothing of the game's state. nullptr: none.
using TrCallObserver = void (*)(uint32_t addr, uint64_t a0, bool after);
extern TrCallObserver g_tr_call_observer;

}  // namespace RAC_PS2_NS
