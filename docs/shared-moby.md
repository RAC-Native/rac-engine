# The mobys in their lists, one copy

Module `moby` (`src/rac/moby`, opt-in; needs `ps2` and `math`): how the games keep their mobys in the level's grid, in groups and in
small sets, and the routine that gives every moving moby its matrix, its place and its cells. The four games have the same code at other
addresses; here it is one template on a description of the game (`layout.h`). It began as RAC1's hand-written port.

| | RAC1 level 0 | RAC2 level 1 | RAC3 level 1 | Deadlocked level 1 |
|---|---|---|---|---|
| `grid_move` | 250b20 | 308658 | 439330 | 58dc78 |
| `blocks_free`, `blocks_take` (its blocks) | 250a40, 250aa0 | 308578, 3085d8 | 439258, 4392b8 | 58dba0, 58dc00 |
| `group_first`, `group_next` | 2591d0, 2592b8 | 311658, 311740 | 442b10, 442bf8 | 592288, 592370 |
| `set_add`, `set_remove` | 25f780, 25f800 | 316250, 3162d0 | 448bd8, 448c50 | 597f80, 597ff8 |
| `node_unlink` | 24f608 | 3070c0 | 4373d8 | 587880 |
| `retire_children` | 262840 | 318df8 | 44b4b8 | 59afb8 |
| `place` | 250df8 | 308938 | 439610 | 58df58 |
| `place_kept` | 250f98 | 308ad8 | 4397b0 | - |
| `moby_is_class_0x47` | 211360 | 2b3c78 | 4ea1d8 | - |
| `moby_copy_hero_color` | 25d1b8 | 314d00 | 4475d0 | - |
| `moby_set_color_packed` | 2502d0 | 307ea8 | 4388e8 | - |
| `moby_set_color_hi` | 2502f0 | 307ec8 | 438908 | - |
| `moby_get_color_hi` | 250320 | 307ef8 | 438938 | - |
| `palette_blend` | 250350 | 307f28 | 438968 | - |
| `moby_chain_world_one` | 24f728 | 3072f0 | 437600 | - |
| `moby_chain_point` | 24f7c8 | 307390 | 437698 | - |
| `moby_joint_positions` | 24f850 | 307418 | 437780 | - |
| `moby_chain_world` | 24f8f0 | 3074b8 | 437818 | - |
| `moby_anim_time` | 24edc8 | 306448 | - | - |
| `moby_sphere_gap` | 250430 | L8 31f288 | L18 44aa78 (EE) | - |
| `moby_coll_flag8` | 259830 | 311e38 | 4435e8 | - |
| `hit_rec_init` | 259858 | 311e60 | 443610 | - |
| `hit_rec_direction` | 259888 | 311e90 | 443628 | - |
| `moby_take_hit` | 25a420 | 312b68 | 444358 | - |
| `moby_anim_frames` | 24ebc0 | 3062a8 | 436350 | - |
| `moby_seq_relocate` | 240658 | 2f4980 | 423db8 | - |
| `moby_anim_rec_start` | 24f3e0 | 306e90 | 437108 | - |
| `moby_set_anim` | 2577c8 | 310060 | 441ba0 | - |
| `moby_chain_matrices` | 253fa0 | 30c158 | 43ce28 | - |
| `moby_joint_positions_local` | 253e48 | 30c000 | 43ccd0 | - |
| `moby_pose_matrices_masked` | 254108 | 30c2c0 | 43cf90 (EE test only) | - |
| `moby_pose_eval` | 254b58 | 30cd20 | 43d9d8 (EE test only) | - |
| `moby_pose_capture` | 251ce8 | 309e40 | 43aaf8 (EE test only) | - |
| `moby_pose_blend` | 252990 | 30ab00 | 43b7d0 (EE test only) | - |
| `moby_pose_matrices` | 2531e0 | 30b358 | 43c028 (EE test only) | - |
| `moby_free_slots_count` | 24e7a8 | 305e58 | 435de0 | - |
| `moby_spawn` | 24e838 | 305ee8 | 435e70 | - |
| `moby_init` | 24e930 | 305fe0 | 435f98 | - |
| `moby_retire` | 24eb68 | 306250 | 436220 | - |
| `moby_pvar_word0` | 25c338 | 3148a0 | 440728 | - |
| `moby_pvar_word2` | 2603d0 | 316d00 | 449388 | - |
| `moby_hit_state` | 25c368 | 3148d0 | 445eb8 | - |
| `moby_group_set_bc` | L1 26e090 | 311598 | 442aa8 (L5 43b590) | - |
| `moby_group_set_state` | L1 26e0e0 | 3115e8 | - | - |
| `moby_group_count` | L1 26e008 | 311508 | - | - |
| `moby_list_hit_v` | 25a9f8 | 312d78 | 4445e0 | - |
| `moby_in_range_class_500` | 25e3b8 | 315368 | 447ca0 | - |
| `moby_not_crate_or_1f6` | 25e368 | 315318 | 447c40 | - |
| `moby_find_uid` | 2851c0 | 34f128 | 4a0230 | - |
| `place_by_matrix` | - | - | - | 58aed0 (58e0d8 jumps to it) |

They are in every level's overlay at its own address: `tools/codegen/xmatch.py` or the folded levels' table gives the others.

## How a game takes it

`moby` in `RAC_GAME_MODULES`. The layouts are for the NTSC games; a game whose data moves between levels (RAC1) derives its own with
`at()`:

```cpp
#include <rac/moby/mobys.h>
using Mobys = RAC_PS2_NS::moby::Mobys<RAC_PS2_NS::moby::Rac3>;

Mobys::grid_move(a0, gpr[5].lo);            // $a1 whole: 64 bits, a negative one takes the moby out
int32_t v0 = Mobys::group_first(out, a1, a2, a3);  // and `out` to the word at $a0, also when the answer is -1
Mobys::place(a0);
```

- `retire_children(moby, retire)` is given the game's own routine that retires a moby (RAC1 24eb68, RAC2 306250, RAC3 436220,
  Deadlocked 586e80): each game does more there than the one before.
- Deadlocked: a layout with `placed(moby)`, its 58a648, for the mobys with nodes attached. `place` calls it last, where the original does.
- The thread must be in the EE's float mode (`ps2fpu::enter_ee_rounding`), the file compiled with `-frounding-math -ffp-contract=off`.
- Gone with the originals: VU0's registers after `place` (the matrix in vf20 .. vf22), and the registers `grid_move` left as they were. A
  caller still recompiled that reads one of those needs looking at. RAC3's callers pass the fourth lane of one on to its draw packets:
  other bytes there, and the pictures of those frames the same.
- In RAC3's folded levels: ten of them, through `tools/codegen/gen/math.txt` (shared-math.md) and a layout whose `at()` knows the level in
  memory (its `src/perf/mobys.h`). The object hook for `retire_children` calls the game's own retirement routine.
- RAC2 installs the group, set, node, child and grid block services per image. Its retirement callback also takes the child slot and
  loop index to reproduce the saved registers on the stack when calling into the game.
- `collision` reads the same grid: the two modules' addresses for it are the same.

## What each game changed

| | RAC1 | RAC2 | RAC3 | Deadlocked |
|---|---|---|---|---|
| a moby's number | kept in the record, +0xac | its address | the same | the same |
| its cells, its nodes | +0xa0, +0x64 | +0xa4, +0x54 | the same | +0xa4, +0x5c, and bit 7 of +0x55 goes with the last node |
| `place`: a matrix kept (flag 0x100) and mirrored (0x8000) | mirrored again every time | left alone | the same | the same |
| `place`: the pose's root | two poses blended | the same | the same | the pose's own and a list of blends |
| the count at +0xa8 / +0xac / +0x94 | goes round | the same | the same | stops at 0x7fff in `place`, goes round in `place_by_matrix` |

A mistake kept: Deadlocked's `place_by_matrix` compares the new cells with the first byte of the old ones, so it nearly always moves the
moby, to the cells it was in already.

A moby with a radius past the grid's edge makes the originals write over the memory after the grid; so does this.

## How it is checked

`tests/moby` makes up 128 mobys with groups, sets, nodes and poses, and calls the routines in any order, each on what the last one left;
all the memory they may change goes in a hash, compared with the one recorded when the same calls matched the originals:

```sh
cmake -S tests/moby -B <build> && cmake --build <build> && ctest --test-dir <build>
<build>/moby_test 3 <image> <its EE address, hex> 60000 7   # against the game's own code
```

2026-12-17: 120,000 calls a game (about 13,000 of each routine, fewer of `blocks_take` and `retire_children`), all the memory the same after every one. Not
compared with the original: Deadlocked's `retire_children` (its retiring does much more), what happens to a moby missing from its cell (the
originals trap), huge or broken floats in a place.

RAC3 runs on it since 2026-12-17: on 11 levels the same behaviour traces and pictures as before, and with the original and this run one after
the other at each call, 1.45 million `place` and `place_kept`, 750 `grid_move` from outside `place`, 30,000 walks of a group and 592
`node_unlink` with the same memory after. `set_add`, `set_remove` and `blocks_take` / `blocks_free` on their own were not called there.

### Transform counter

A layout with native moby storage supplies `pose_count(m)` and
`set_pose_count(m, value)` for the low half of the pose key. All three
placement paths go through these functions. The default still accesses
the EE halfword at `kMoves`. The signed saturating increment and the
wrapping increment keep their own rules. The two accessor tests hide
the offset from the placement code and check the same hashes.

## The colour word

All three overlays load and store a doubleword at moby +0x38. The setters in
`rac/moby/colour.h` keep the full shifts used by the original. The high setter
preserves the two palette indices, their weight and the fourth low byte.
`colour_test <game 1..3> <image at 100000>` compares the original over 4,096
cases per function, including overlapping outputs and full-width inputs.

The palette sample at 250350 / 307f28 / 438968 reads the vector at +0x10
of a 64-byte entry. 2503c0 reads the first vector of the same entries.
The zero weight path only loads the first colour. A blend keeps its fourth
component and the upper pair of the caller's weight register travels to VU0
before arithmetic. Run `palette_test <game> <image>` to check the destination,
the intermediate vectors and accumulator, the flags and the integer outputs.

Frame selection (24ebc0 / 3062a8 / 436350) resolves two keys. A first
sequence of 0xff uses a captured pose with a stride of 0x800. The second
key always indexes the class table. The animation begins at kAnim and
the level supplies the capture pool. Run `frames_test <game> <image>`
to check both paths, including both keys referring to one sequence.

Starting a transition (24f3e0 / 306e90 / 437108) copies key 1 to key 0 of
a separate record, sets its target and rate, and may immediately advance
it. Run `record_test <game> <image>` to check the record and the first call
boundary. The step itself is still game code and runs in the game checks.

Setting an animation (2577c8 / 310060 / 441ba0) resolves the keys through
the same frame selector. Only the third layout clears the elapsed word.
The two later layouts also refresh the root from the selected sequence.
Run `selection_test <game> <image>` to cover clamping, empty sequences,
saved poses and the nested frame selection.

Joint chains use a single mask, evaluated once per request. The terminal joints
select either full matrices (253fa0 / 30c158 / 43ce28) or the translations
alone (253e48 / 30c000 / 43ccd0). The game supplies its level's mask and
the masked pose evaluator. Run `chains_test <game> <image>` to check the
mask at the call boundary and the output with a known scratchpad.

Masked joint matrices (254108 / 30c2c0) start from the two live keys,
apply layers and overrides, then visit the flagged joints in order.
The temporary links and the DMA tags are part of the result. The host
can start a DMA chain from its tags or supply a direct transfer per block.
Run `masked_test <game> <image>` to compare the scratchpad and tag memory
against the original. The third layout is covered by the EE test only.

The local evaluator and capture encoder use the same key interpolation.
Evaluation ignores scales whose high bits are clear. Capture keeps their
type, optionally skips layers or overrides and writes a packed key into
a level slot. The third layout replaces an empty translation with 1.
Run `masked_test <game> <image> eval` and `masked_test <game> <image> capture`
to compare the scratchpad, frame slot and guard bytes. Both routines expect
at least one joint and completed transfers with nonzero end markers.

Layer blending maps the selected joints to a compact palette of rotations,
scales and translations. The source keys can also name unselected joints.
Run `masked_test <game> <image> blend` to compare the scratchpad, packed
layer and guard bytes.

The full matrix evaluator takes the caller's two saved quadwords and
the count of joints requested. Run `masked_test <game> <image> matrices`
to compare matrices, compact translations, the optional destination,
the saved registers in the scratchpad and the halfword used by collision.

Retirement marks the slot reserved or reusable after two frames. A layout
provides the width and position of the reuse frame and whether dynamic
slots release their pool allocation and detach their nodes first.
Run `retire_test <game> <image>` to check the record, the callee sequence,
the pool bounds and the original frame spills at the call boundary.

The class index selects both a model and an update. Some tables also
require an ID match and supply a fallback update. Whole-record clearing
and the pose key go through the host when it mirrors fields outside RAM.
`init_test <game> <image>` checks the record at the frame selector and on
return, including absent models, mismatched IDs and optional sequences.

The slot scan respects the reuse deadline, including equality. Counting
treats the tail after a reusable end marker as available. Spawning claims
one slot, advances its marker when needed and clears its private variables.
`spawn_test <game> <image>` checks both scans with empty, full and sparse
lists, delayed reuse, allocation failure and both kinds of private storage.

`anim_time_test <game> <image>` checks the signed sample time, frame
selection, sequence changes and wrap, including the original stack saves.

The signed sphere separation uses the first vector of each object.
`gap_test <game> <image>` checks the same address twice as well as two
different objects, including the vector flags, Q and the accumulator.
The reference images are levels 0, 8 and 18, respectively.

`world_test <game> <image>` supplies local joints at the pose call and
runs the original transforms. The single matrix scales before rotation.
The list takes the basis first and scales after rotation. The third
layout adds the position inline. The test compares the output, the
input buffers and the stack, including the temporary basis or joint.

## Object fields

The class test rejects a null pointer and reads the halfword after the hit
slot (+0xa6 or +0xaa). The colour copy takes the player's object from the
game and copies all eight bytes, including the two palette indices.
`properties_test <game> <image>` checks both functions, including self-copy
and class values with the right low byte alone.

## Sequence relocation

The optional pointer at +0x14 stays zero when absent. Every frame offset
at +0x1c and above becomes an address, including offset zero.
`relocate_test <game> <image>` checks the class table, sequence, guard bytes
and registers for every frame count. Both tests also check fixed fingerprints
without an image.

## Private records and groups

Flag 0x20 enables three pointers in the variable block. Targeting reads
word 0, platform attachment reads word 2 and hit reaction reads word 4.
Only the third layout checks the block pointer for the first two, before
the flags for targeting and after them for attachment. The hit reaction
pointer always uses the unguarded lookup. `private_words_test` includes
nonzero words at low EE addresses to distinguish these paths.

A group timer write includes inactive members. A state change and count
both skip them. The count excludes a specified state and the second game
rejects group -1 before indexing. The third game's count at 442998 also
filters on health and stays local. `group_ops_test` takes the **level 1**
image in all three games, including the first. Its cases cover absent
lists, repeated members, signed states and the terminating member.

## List hits and object queries

`moby_list_hit_v` snapshots the centre and reads the list again for each
delivery. The first game supplies either the collision list or an explicit
reader and keeps the record on the host. The others supply an EE frame.
The third copies an extra argument to record +0x28 and leaves +0x24 alone.
`hit_list_test` checks each delivery and the final record with deterministic
trigonometry replies. The in-game checks exercise the actual callees.

The crate class range includes 500 and 540 and the last pool address.
The related filter rejects null and accepts class 502. Saved object data
uses a signed UID and an exclusive end at the first dynamic slot.
`queries_test` exercises both limits and duplicate IDs. These tests use
the same arguments as `properties_test` and check fixed hashes without images.

## Update lists

| Service | RAC1 L0 | RAC2 L1 | RAC3 L1 |
|---|---|---|---|
| moby_visible_queue | 250768 | 308290 | 438f28 |
| moby_update_pass | 264740 | 322720 | 45b1a8 |
| moby_update_visible | 264848 | 322828 | 45b2b8 |
| moby_lists_swap | 235668 | 2ec088 | — |

The setup pass builds its list before callbacks run. The frame pass
orders visible objects by class and expands marked groups. The first
layout includes hidden group members. The third clears stale links,
keeps some hidden IDs, publishes the tail and checks the hidden flag
again at the callback. Its level 11 routine at 411020 lacks the tail
argument and is not the frame queue. The games supply their distance
test, host hooks and next-link access. The menu swap skips the frame
head. Run `update_test <game> <image>` to check the lists, scratchpad,
callback order and changes made during traversal.

## Animation layers and joint overrides

| Service | RAC1 L0 | RAC2 L1 | RAC3 L1 |
|---|---|---|---|
| layer_take | 24f028 | 3069d8 | 436bd8 |
| layer_release | 24f0e8 | 306a98 | 436c90 |
| node_link | 24f590 | 307048 | 437350 |

The six-slot pools use an implicit output block even for index six.
The sixteen-slot pool takes a caller buffer and fails when full. Only
the third layout checks the chain index before installing a joint
override. An invalid index leaves the node busy but unlinked.
`layers_test <game> <image>` checks the pool and object, including
null, absent and detached nodes. Native player storage stays in the
game, including the guard before each list operation.

## Animation advance

`moby_anim_advance` (250480 / 307f98 / 4389d8) snaps around one frame
using the signed float bits, rescales the remainder on every key change
and returns a sound request. The game supplies its arithmetic and executes
the request. The last layout can deliver events immediately on changing
sequences unless bit 4 at +0x7e suppresses them. `advance_test <game>
<image>` checks forward and backward loops, transitions, disabled rates
and the arguments to the sound routines.
