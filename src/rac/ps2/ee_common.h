// rac/ps2/ee_common.h: the helpers every ported function uses, the same in rac3 and Deadlocked: the EE's loads and stores by their
// MIPS names (on EE memory, at the original's addresses), and a stack frame in EE memory for the buffers a function keeps on its
// stack. A game's common.h includes it and adds its own $gp (GP).
#pragma once

#include <rac/ps2/ee_memory.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace RAC_PS2_NS {

inline uint32_t lbu(uint32_t a) { return ee_read<uint8_t>(a); }
inline int32_t lb(uint32_t a) { return ee_read<int8_t>(a); }
inline uint32_t lhu(uint32_t a) { return ee_read<uint16_t>(a); }
inline int32_t lh(uint32_t a) { return ee_read<int16_t>(a); }
inline uint32_t lw(uint32_t a) { return ee_read<uint32_t>(a); }
inline uint64_t ld(uint32_t a) { return ee_read<uint64_t>(a); }
inline void sb(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
inline void sh(uint32_t a, uint32_t v) { ee_write<uint16_t>(a, static_cast<uint16_t>(v)); }
inline void sw(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }
inline void sd(uint32_t a, uint64_t v) { ee_write<uint64_t>(a, v); }

// orig: (helper) the EE stack: a function's stack frame (a generated function's prologue, a hand-written port's buffers
// it hands on by EE address) is a block taken from the top of EE RAM (the game's thread's stack, below 32 MB), freed in
// reverse order and cleared (no leftovers for an uninitialised read); ee_stack_ptr() is the current sp. One stack for
// the generated and the hand-written code: a generated callee's sp is its caller's.
inline uint32_t& ee_stack_ptr() {
    static uint32_t sp = 0x02000000u - 0x1000u;
    return sp;
}
inline uint32_t ee_stack_alloc(uint32_t n) { return ee_stack_ptr() -= (n + 15u) & ~15u; }
inline void ee_stack_free(uint32_t n) {
    const uint32_t m = (n + 15u) & ~15u;
    for (uint32_t i = 0; i < m;) {
        const uint32_t a = ee_stack_ptr() + i, k = std::min(m - i, 0x1000u - (a & 0xfffu));
        std::memset(ee_ram_ptr_write(a, k), 0, k);
        i += k;
    }
    ee_stack_ptr() += m;
}

// orig: (helper) sp written from a register (a generated function's alloca, `subu sp,sp,v0`, and its end, `move sp,s8`): the
// stack's top follows it, so that a callee's frame is not taken from the block the function made for itself (a callee's frame
// there, cleared at its end, left the block zero: a laser's beam drawn to the world's origin, RAC3's level 33); a block given
// back is cleared, as a frame is
inline void ee_stack_set(uint32_t sp) {
    uint32_t& top = ee_stack_ptr();
    while (top < sp) {
        const uint32_t k = std::min(sp - top, 0x1000u - (top & 0xfffu));
        std::memset(ee_ram_ptr_write(top, k), 0, k);
        top += k;
    }
    top = sp;
}

}  // namespace RAC_PS2_NS
