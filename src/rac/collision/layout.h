#pragma once
// rac/collision/layout.h: what differs between the four games' collision routines (docs/shared-collision.md): where their data
// is, the moby record's fields, and the rules each game changed. One struct a game; collide.h is written on them. A game derives
// its own from the one here to give the hooks at the end (its joint posing above all) and, when its data moves between levels
// (RAC1), at().
#include <rac/ps2/ee_memory.h>

#include <cstdint>
#include <span>

namespace RAC_PS2_NS::collision {

// A contact, as the hit block keeps it (+0x18 .. +0x7f)
struct Hit {
    uint32_t moby = 0;   // +0x18: the moby (or 0: the level, or the hero's mesh)
    uint32_t flags = 0;  // +0x1c: 0x1000 | the triangle's flags, or minus the primitive's record
    float point[4]{}, pushed[4]{}, normal[4]{}, tri[3][4]{};  // +0x20, +0x30, +0x40, +0x50 .. +0x7f
};
// the parts a query writes (the others stay as they were)
enum HitPart : uint32_t { kHitMoby = 1, kHitFlags = 2, kHitPoint = 4, kHitPushed = 8, kHitNormal = 16, kHitTri = 32, kHitAll = 63 };

enum class Query { MobysInSphere, Sphere, Capsule, Segment };

// The hooks every game starts from: the data at the original's addresses
struct Hooks {
    static uint32_t at(uint32_t address) { return address; }
    // the joint positions of a moby's collision (`count` quadwords) left at the scratchpad's start and at `to` (the game's
    // routine: RAC1 0x2531e0, RAC2 0x30b358, RAC3 0x43c028; never called for Deadlocked). Returns $a3 as it leaves it (kept only
    // as the cache entry's second word, which nothing reads)
    static uint32_t pose(uint32_t /*moby*/, int32_t /*count*/, uint32_t /*to*/, uint32_t /*cursor*/) { return 0; }
    static void on_query(Query) {}
    // Host objects without their own grid id are tested after the cell's ids.
    static std::span<const uint32_t> extra_targets(Query, uint32_t, bool) { return {}; }
    // A hit handled by the host still counts, but leaves no contact in the ring.
    static bool consume_contact(uint32_t, const uint32_t*) { return false; }
    // the hit's parts, at the hit block `b`
    static void store_hit(uint32_t b, const Hit& h, uint32_t parts) {
        const auto quad = [](uint32_t a, const float v[4]) {
            for (uint32_t i = 0; i < 4; ++i) ee_write<float>(a + i * 4, v[i]);
        };
        if ((parts & kHitMoby) != 0) ee_write<uint32_t>(b + 0x18, h.moby);
        if ((parts & kHitFlags) != 0) ee_write<uint32_t>(b + 0x1c, h.flags);
        if ((parts & kHitPoint) != 0) quad(b + 0x20, h.point);
        if ((parts & kHitPushed) != 0) quad(b + 0x30, h.pushed);
        if ((parts & kHitNormal) != 0) quad(b + 0x40, h.normal);
        if ((parts & kHitTri) != 0)
            for (uint32_t i = 0; i < 3; ++i) quad(b + 0x50 + i * 0x10, h.tri[i]);
    }
    // `list`: of the mobys a sphere touches (mobys_in_sphere), ended by a 0
    static void list_put(uint32_t list, uint32_t i, uint32_t moby) { ee_write<uint32_t>(list + i * 4, moby); }
    static uint32_t list_get(uint32_t list, uint32_t i) { return ee_read<uint32_t>(list + i * 4); }
};

// The addresses are those of the levels docs/shared-collision.md names (NTSC; RAC2's $gp 0x1aeff0, RAC3's 0x1dc8b0, Deadlocked's
// 0x22597f): a game whose data is elsewhere in its other images maps each constant in at().
// The hit block (G::kHit): +0 the level's collision tree, +4 the joint cache's positions (8 x 0x800 bytes), +8 its keys, +0xc its
// next slot, +0x10 the query's number, +0x14 the contact ring's next slot, +0x18 the last hit (Hit).
struct Rac1 : Hooks {
    static constexpr int kGame = 1;
    static constexpr uint32_t kHit = 0x00173e40, kMobyList = 0x00177f00, kContacts = 0x00178100, kGrid = 0x0019b7e0;
    static constexpr uint32_t kMobysPtr = 0x0015ffd8, kHeroMeshPtr = 0x0015f618;  // (words that hold a pointer)
    static constexpr uint32_t kCollision = 0x94, kPrimsOff = 0x98, kStamp = 0x9c, kContactSlot = 0xa4, kPoseKey = 0xa8;  // a moby's
    static constexpr uint32_t kContactMoby = 0x34;  // a contact record's
};
struct Rac2 : Hooks {
    static constexpr int kGame = 2;
    static constexpr uint32_t kHit = 0x001bf900, kMobyList = 0x001c3980, kContacts = 0x001c3b80, kGrid = 0x001def60;
    static constexpr uint32_t kMobysPtr = 0x001b255c, kHeroMeshPtr = 0x001b2180;
    static constexpr uint32_t kTriList = 0x001c4b80;  // (the list itself: 64 entries)
    static constexpr uint32_t kCollision = 0x98, kPrimsOff = 0x9c, kStamp = 0xa0, kContactSlot = 0xa8, kPoseKey = 0xac;
    static constexpr uint32_t kContactMoby = 0x38;
};
struct Rac3 : Hooks {
    static constexpr int kGame = 3;
    static constexpr uint32_t kHit = 0x001eaa80, kMobyList = 0x001eeb00, kContacts = 0x001eed00, kGrid = 0x00201de0;
    static constexpr uint32_t kMobysPtr = 0x001e009c, kHeroMeshPtr = 0x001dfc80;
    static constexpr uint32_t kTriListPtr = 0x001dfc88;  // (a pointer to it: 512 entries)
    static constexpr uint32_t kCollision = 0x98, kPrimsOff = 0x9c, kStamp = 0xa0, kContactSlot = 0xa8, kPoseKey = 0xac;
    static constexpr uint32_t kContactMoby = 0x38;
};
struct Deadlocked : Hooks {
    static constexpr int kGame = 4;
    static constexpr uint32_t kHit = 0x00242340, kMobyList = 0x00247800, kContacts = 0x002423c0, kGrid = 0x0026ff20;
    static constexpr uint32_t kMobysPtr = 0x00222d14, kHeroMeshPtr = 0x00222be0;
    static constexpr uint32_t kTriListPtr = 0x00222be8;
    static constexpr uint32_t kCollision = 0x98, kPrimsOff = 0x9c, kStamp = 0xa0, kContactSlot = 0x2c, kPoseKey = 0;
    static constexpr uint32_t kContactMoby = 0x3c;
};

}  // namespace RAC_PS2_NS::collision
