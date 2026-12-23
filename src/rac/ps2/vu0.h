// VU0 (hardware layer): its registers and 4 KB data memory -- the one register file the EE's
// macro-mode (COP2) code and the micro programs share --, its 4 KB micro memory filled by VIF0
// (MPG), and the micro programs started by VCALLMS / VCALLMSR beside the EE. The ported EE code
// runs a started program up to the point where it waits on the EE (a busy-wait on its integer
// registers: the EE's CTC2 releases it) or ends; the program is the uploaded code on the VU
// interpreter (ADR 0005) until a port is registered for it.
#pragma once
// (rac/ps2/vu0.h, stage A5: rac3's (56bb808) and rac1's (9ac87129), the same but rac3's vif0_send and run_to_mbit, which
// rac1's vu0.cpp does not define: RAC_KNOB_VU0_INTERLOCK 0. rac1's own header also brought its hot_inline.h: its forwarder
// keeps that include.)

#include <rac/ps2/ns.h>
#include <rac/ps2/vu_interpreter.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace RAC_PS2_NS::vu0 {

struct Vu0 {
    VUState st{};
    std::array<uint64_t, 512> micro{};
    VuMicroRun run;
    uint32_t cmsar0 = 0;
};

// (inline: the macro-mode helpers reach it for every operand)
namespace detail {
extern Vu0 g_instance;
}  // namespace detail
inline Vu0& global() { return detail::g_instance; }
// VIF0 DMA in source chain mode from `tadr` (tte: the tags carry VIF codes): MPG into the micro
// memory; NOP / STCYCL / FLUSH* without effect here.
void vif0_send_chain(uint32_t tadr, bool tte);
// (rac3's) VIF0's codes in a transfer's data (a normal-mode DMA, or a chain's), in order: MPG into the micro memory
void vif0_send(const std::vector<uint32_t>& words);
// VCALLMS / VCALLMSR: a program still running goes to its end first, then this one starts at
// micro address `addr` (and runs until it waits or ends).
void call(uint32_t addr);
// The running program up to its next wait on the EE or its end.
void run_until_blocked();
// (rac3's) The EE's interlocked COP2 transfer (QMFC2.I / CFC2.I / QMTC2.I / CTC2.I) meets a running program: it runs up to and
// through its next instruction with the M bit (the synchronisation point), or to its end
void run_to_mbit();
// The EE waits for the program's end (interlocked transfers, macro ops while it runs).
void drain();
inline bool running() { return global().run.running(); }  // (inline: every COP2 instruction of the EE code asks)
#if defined(RAC_PS2_VU0_RAC2)  // (RAC_KNOB_VU0_RAC2 1)
// (rac2's) VIF0's DMA data (codes and their data, in order; a code's data may continue in the next packet): STCYCL / STMOD /
// STMASK / STROW / STCOL, UNPACK into the data memory, MPG into the micro memory, MSCAL / MSCALF / MSCNT start a program.
void vif0_packet(const uint8_t* p, uint32_t n);
void vif0_packet_fresh(const uint8_t* p, uint32_t n);  // (the same, nothing pending)
// Testing (<PREFIX>VU0_REPLAY=<file>): the releases a run recorded (<PREFIX>VU0_RECORD=<file>:<skip>) run again, timed and checked;
// the game defines register_generated_programs (its generated ports' registration)
int replay_releases(const char* path);
// A count that changes whenever the micro memory may have (an MPG that changed a word, a port registered, a state put back)
uint64_t micro_gen();
// (testing, the port checker) VU0 and VIF0 as they are -- the registers, both memories, a running program, VIF0's registers
// and a code's pending data --, to be put back
struct Saved;
std::shared_ptr<Saved> save();
void restore(const Saved& s);
const Vu0& saved_vu(const Saved& s);  // (its VU0)
#endif
// Testing (<PREFIX>VU0_CHAIN=1): the hash of the VU0 state at the points where the program stopped (see vu0.cpp).
uint64_t chain_hash();
// Testing (<PREFIX>VU_FALLBACK=1): the programs that ran on the interpreter (no port for their code), per start and micro image (stderr).
void fallback_report();
// Registers the port of the micro program whose n instructions at micro address addr hash
// (fnv1a64 of their little-endian words) to hash: a program started inside that range while the
// code there matches runs as the port (runtime/vu/vu_native.h), else on the interpreter.
void register_program(uint32_t addr, uint32_t n, uint64_t hash, VuNativeStep step, const char* name);

}  // namespace RAC_PS2_NS::vu0
