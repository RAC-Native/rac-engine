#pragma once
// rac/moby/layout.h: what differs between the four games' mobys in their lists (docs/shared-moby.md): where the data is and the
// record's fields. One struct a game; mobys.h is written on them. A game derives its own from the one here to give the hooks and,
// when its data moves between levels (RAC1), at().
#include <rac/math/trig.h>
#include <rac/ps2/ee_memory.h>

#include <cstdint>

namespace RAC_PS2_NS::moby {

struct Hooks {
    static uint32_t at(uint32_t address) { return address; }
    // Deadlocked: a moby with +0x55 & 0xa0 was placed, its attached nodes follow (0x58a648, the game's)
    static void placed(uint32_t /*moby*/) {}
};

// The addresses are those of the levels docs/shared-moby.md names (NTSC).
//   kMobysPtr   holds the first moby (0x100 bytes each)
//   kGrid       64 x 64 cells of 16 units: u16 first block, u8 mobys, u8 blocks; the blocks (16 u16 each) at + 0x4000
//   kBlocksUsed a bit a block
//   kGroups     a list a group, u16 mobys, the last with bit 15; kLastGroup its highest number
//   kHitSlot    byte in the moby selecting its last hit (0xff when empty)
//   kHitTarget  moby address in the selected hit record
//   kWalk       a walk through a group: +0 the place in the list, +4 u16 the moby, +8 its address
struct Rac1 : Hooks {
    static constexpr unsigned kLayerCount = 6;
    static constexpr bool kStartEvents = false;
    static constexpr bool kExternalLayerOutput = false, kCheckChain = false;
    static constexpr uint32_t kUpdate = 0x74, kChainBytes = 0x700, kGroupMarks = 0xc80, kMarkBytes = 0x80;
    static constexpr bool kExcludeHidden = false, kResetLinks = false, kCheckHidden = false;
    static constexpr uint32_t kVariables = 0x78, kFixedBytes = 0x80;  // 24e8d8
    static constexpr bool kValidateClassId = false, kInheritClassFlags = false;  // 24ea04
    static constexpr uint32_t kClassData = 0x90, kAttachments = 0x84;  // 24ea7c
    using ReuseWord = uint64_t;
    static constexpr uint32_t kReuseFrame = 0x38;  // 24ebb0
    static constexpr bool kReclaimOnRetire = false;
    static constexpr bool kMarkEmptyTranslation = false;
    static constexpr int kGame = 1;
    static constexpr uint32_t kHitSlot = 0xa4, kHitTarget = 0x34;
    static constexpr bool kRefreshSequenceRoot = false, kResetBlendTime = false;
    using Trig = math::Trig<math::Programs::First>;
    static constexpr uint32_t kMobysPtr = 0x0015ffd8, kGrid = 0x0019b7e0, kBlocksUsed = 0x001ab7e0;
    static constexpr uint32_t kGroups = 0x001ab840, kLastGroup = 0x0015fff4, kWalk = 0x0016010c;
    static constexpr uint32_t kRootTable = 0x00196d00;  // the roots (below) of poses being blended
    // a moby's: its cells (x0, y0, x1, y1), its nodes, its children, how many, whether they live
    static constexpr uint32_t kCells = 0xa0, kNodes = 0x64, kChildren = 0x120, kChildCount = 0x138, kChildrenLive = 0x13c;
    static constexpr uint32_t kId = 0xac;  // (its number, kept in the record: RAC1 only)
    static constexpr uint32_t kAngles = 0x40, kRoot = 0xf0, kRootOf = 0x71, kAnim = 0x50, kMoves = 0xa8, kCollision = 0x94;
    static constexpr bool kMirrorKept = true;  // flag 0x8000 turns row 1 of a matrix kept by flag 0x100 too
};
struct Rac2 : Hooks {
    static constexpr unsigned kLayerCount = 6;
    static constexpr bool kStartEvents = false;
    static constexpr bool kExternalLayerOutput = false, kCheckChain = false;
    static constexpr uint32_t kUpdate = 0x64, kChainBytes = 0x780, kGroupMarks = 0xd00, kMarkBytes = 0x100;
    static constexpr bool kExcludeHidden = true, kResetLinks = false, kCheckHidden = false;
    static constexpr uint32_t kVariables = 0x68, kFixedBytes = 0x80;  // 305f88
    static constexpr bool kValidateClassId = true, kInheritClassFlags = false;  // 3060a4
    static constexpr uint32_t kClassData = 0x78, kAttachments = 0x70;  // 306174
    using ReuseWord = uint32_t;
    static constexpr uint32_t kReuseFrame = 0xa0;  // 306298
    static constexpr bool kReclaimOnRetire = false;
    static constexpr bool kMarkEmptyTranslation = false;
    static constexpr int kGame = 2;
    static constexpr uint32_t kHitSlot = 0xa8, kHitTarget = 0x38;
    static constexpr bool kRefreshSequenceRoot = true, kResetBlendTime = false;
    using Trig = math::Trig<math::Programs::First>;
    static constexpr uint32_t kMobysPtr = 0x001b255c, kGrid = 0x001def60, kBlocksUsed = 0x001faf60;
    static constexpr uint32_t kGroups = 0x001fb020, kLastGroup = 0x001b2578, kWalk = 0x001b2738;
    static constexpr uint32_t kRootTable = 0x001d9fc0;
    static constexpr uint32_t kCells = 0xa4, kNodes = 0x54, kChildren = 0x120, kChildCount = 0x148, kChildrenLive = 0x14c;
    static constexpr uint32_t kId = 0;
    static constexpr uint32_t kAngles = 0xf0, kRoot = 0x80, kRootOf = 0x61, kAnim = 0x40, kMoves = 0xac, kCollision = 0x98;
    static constexpr bool kMirrorKept = false;
};
struct Rac3 : Rac2 {
    static constexpr unsigned kLayerCount = 16;
    static constexpr bool kStartEvents = true;
    static constexpr bool kExternalLayerOutput = true, kCheckChain = true;
    static constexpr bool kExcludeHidden = true, kResetLinks = true, kCheckHidden = true;
    static constexpr uint32_t kFixedBytes = 0;  // 435edc: allocation size supplied by the caller
    static constexpr bool kInheritClassFlags = true;  // 436200
    static constexpr uint32_t kAllocation = 0x68;  // 436250
    static constexpr bool kReclaimOnRetire = true;  // 436250..4362b4
    static constexpr bool kMarkEmptyTranslation = true;  // 43b310, a packed zero becomes 1
    static constexpr int kGame = 3;
    static constexpr uint32_t kHitSlot = 0xa8, kHitTarget = 0x38;
    static constexpr bool kResetBlendTime = true;
    using Trig = math::Trig<math::Programs::Second>;
    static constexpr uint32_t kMobysPtr = 0x001e009c, kGrid = 0x00201de0, kBlocksUsed = 0x0021dde0;
    static constexpr uint32_t kGroups = 0x0021dea0, kLastGroup = 0x001e00d8, kWalk = 0x001e028c;
    static constexpr uint32_t kRootTable = 0x001fcbc0;
};
// (its animation is another: kAnim +0 the pose's root, +0x10 the blends over it)
struct Deadlocked : Rac2 {
    static constexpr int kGame = 4;
    static constexpr uint32_t kHitSlot = 0xa8, kHitTarget = 0x38;
    using Trig = math::Trig<math::Programs::Second>;
    static constexpr uint32_t kMobysPtr = 0x00222d14, kGrid = 0x0026ff20, kBlocksUsed = 0x0028bf20;
    static constexpr uint32_t kGroups = 0x0028bfe0, kLastGroup = 0x00222d60, kWalk = 0x00222de0;
    static constexpr uint32_t kRootTable = 0;
    static constexpr uint32_t kNodes = 0x5c, kMoves = 0x94;
};

}  // namespace RAC_PS2_NS::moby
