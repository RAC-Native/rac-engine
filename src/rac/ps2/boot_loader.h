// rac/ps2/boot_loader.h: the boot ELF of rac3's and Deadlocked's discs, a small loader that unpacks the game's executable, kept
// compressed in its .rodata, and jumps to it: the same code at the same addresses in both (rac3's port, with its copies through the
// memory's own pointers). What follows the jump is the game's (its loader_entry). Group `boot_loader`.
#pragma once
#include <rac/ps2/ns.h>

#include <cstdint>

namespace RAC_PS2_NS {

// orig: 0x00800488 — unpacks the game (the WAD stream at 0x806080 into its .bss's end) and copies its records to their
// addresses; returns the game's entry point
uint32_t stub_unpack();
// orig: 0x00800160 — decompresses the WAD stream at `src` to `dst` (its input read through the scratchpad, by the
// toSPR DMA); returns the number of bytes written
uint32_t stub_wad_decompress(uint32_t src, uint32_t dst);

}  // namespace RAC_PS2_NS
