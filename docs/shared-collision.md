# The games' collision queries, one copy

Module `collision` (`src/rac/collision`, opt-in; needs `ps2` and `math`): the five routines every game asks the level and its mobys with. The
four games have the same code, at other addresses and with a few rules changed from game to game; here it is written once, as C++
on a description of the game (`layout.h`). It began as RAC1's hand-written port (its `src/game/collision/collide_*.cpp`).

| query | RAC1 level 0 | RAC2 level 1 | RAC3 level 1 | Deadlocked level 1 |
|---|---|---|---|---|
| `segment` | 0x1efc70 | 0x2d3c80 | 0x3f8448 | 0x53dc70 |
| `sphere` | 0x1f0d60 | 0x2d4ce0 | 0x3f9498 | 0x53ec88 |
| `capsule` (upright) | 0x1f19a0 | 0x2d59d0 | 0x3fa2d8 | 0x53faa8 |
| `mobys_in_sphere` | 0x1f2868 | 0x2d68b8 | 0x3fb1d0 | 0x5415a8 |
| `sphere_mesh` (the hero's mesh) | 0x1f3170 | 0x2d71e0 | 0x3fbaf8 | 0x542280 |

They are in every level's overlay at its own address: `tools/codegen/xmatch.py` or the folded levels' table gives the others.

## How a game takes it

`collision` in `RAC_GAME_MODULES`. The layouts are for the NTSC games; a game derives its own and gives the hooks it needs:

```cpp
#include <rac/collision/collide.h>

struct Layout : RAC_PS2_NS::collision::Rac3 {
    // the joint positions of the moby's collision, `count` quadwords at the scratchpad's start and at `to`
    static uint32_t pose(uint32_t moby, int32_t count, uint32_t to, uint32_t cursor);
};
using Collide = RAC_PS2_NS::collision::Collide<Layout>;
```

- `pose` is the game's own joint posing (RAC1 0x2531e0, RAC2 0x30b358, RAC3 0x43c028). It must be given; Deadlocked has none, its
  mobys keep their joints' matrices.
- `at(address)`: RAC1's data that moves between levels. `on_query(kind)`: called by every query that takes a number.
- `store_hit`, `list_put`, `list_get`: for a game that keeps the hit and the moby list in the host's memory (RAC1's collision
  state).
- In place of the recompiled routine: `$a0` (and `$a1` of the segment) point at the position, the flags, the moby to ignore and the
  contact record follow, the radius is `$f12`, the capsule's height `$f13`; the answer goes to `$v0`. The record is 11 words (RAC1 9).
- The game's rounding must be on (`ps2fpu::enter_ee_rounding`), as for all its code.

What the queries leave is the original's: the hit block, the list of mobys, the triangle list, the contact ring, the mobys' stamps and
slots, the joint cache. What they no longer touch: the scratchpad (but through `pose`, and for a segment of 80 level cells or more,
126 from RAC1 to RAC3), its DMA, VU0's registers. A caller still recompiled that reads one of those after a query needs looking at.

## What each game changed

| | RAC1 | RAC2 | RAC3 | Deadlocked |
|---|---|---|---|---|
| the sign of a moby's primitive mask | - | its triangles are off | the same | the same |
| primitive 3, a cylinder | upright | along the moby's own z | the same | the same |
| a second contact of the same moby | the stronger kept | flags merged | the same | the same |
| the sphere's radius | any | 10 units at most | the same | the same |
| flag 0x40 of the sphere: all it touches, as a list | - | triangles, 64 | triangles and primitives, 512 | the same |
| the centre deep in a primitive | - | - | the sphere answers at once | the sphere and the capsule |
| the hero's mesh | nearest | nearest | nearest, or a list of 64 | the same, flags always 0x100c |
| a triangle's flags | 0x10 both sides | the same | the same | 0x1000 both sides; 0x10 turned round, for triangles that skip unless asked |
| flag 0x2000 | - | - | - | not the mobys with triangles |
| joints | posed, 8 poses kept | the same | the same | the moby's matrices |
| a segment's crossings | 128 an axis | the same | the same | 79 an axis |

## How it is checked

`tests/collision` makes up a level tree, mobys with meshes, primitives and joints, and a hero's mesh, and asks 4,000 random queries a
game; their hash is the one recorded when the same test passed against the originals:

```sh
cmake -S tests/collision -B <build> && cmake --build <build> && ctest --test-dir <build>
<build>/collision_test 3 <image> <its EE address, hex> 100000 7   # against the game's own code (a level's code, or a RAM dump at 0)
```

The second form runs the original routine in the EE interpreter on the same memory and compares the answer, everything listed above
and the contact's registers (`vf25` .. `vf29`), which a later query may store. 2026-12-16: about
200,000 queries a game (two seeds, the levels of the first table), none differs; 30,000 more after the last change to the hooks.

Not compared: the fourth lanes the originals leave with an old register's value (outcodes, mostly; the engine writes 0, or the value
where RAC1's port follows it), the second word of a joint cache's key (nothing reads it), and queries so large that the originals run
off the scratchpad (a segment of 250 level cells, a sphere or a capsule that reaches more than 128 chunks). Joint posing is a stand-in in the
test: a game's own is its own to check. No game has run on it yet.

### Moby words owned by the host

A layout may supply `query_stamp(m)`, `set_query_stamp(m, value)` and
`pose_key(m)`. All four grid queries use the first two, and the joint cache
reads the whole key through the third. The default paths still read and
write EE words at `kStamp` and read `kPoseKey`. The accessor test hides
both offsets from the algorithms and checks the same query hash.

### Optional sources for an existing scene

A description can supply a `tree(address, used)` whose `cell(x, y, z)` returns the EE word and a pointer to a copy of
the chunk (`nullptr` to read the EE bytes). The word still determines length and order. The game owns validation and
invalidation. For a segment, `segment_vertices` can cache the transformed vertices using the query's transform, before
the bounds tests. `sphere_mesh_from` accepts a similar source for the hero mesh. The default paths read the EE data.

`contact_registers()` can refer to an existing set of persistent contact registers. `jointless` observes a primitive
without a pose for the game's diagnostic. Neither hook is required. The collision test also runs a layout with
the alternate sources and checks its results against the direct path.

When the pose routine spills the original cell list cursor, set `kPoseSavesCursor` on the layout.
The cursor advances by one eight-byte pair even at the last cell of a row. The collision test
compares every cursor with the interpreter's $t9 at 0x2531e0. The game saves it at scratchpad +0x3710.
Without this option existing pose callbacks receive their previous argument.
