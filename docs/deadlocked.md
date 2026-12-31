# Deadlocked on the engine: the attachment plan (2026-12-11)

Deadlocked's port (`deadlocked-native-game`, Matteo's) is paused at `8fb60ae` (2026-11-10, the same as `origin/main`) and is
not attached. This page says what the engine still needs before it can take the game, in what order, and what each step proves.
Its code is only read here, never written: every step below that changes the port waits for its owner. DESIGN.md section 12
already holds the decisions Deadlocked forced (no GLFW, the thin device, N views, `DL_`, online out); this page builds on them
and does not repeat them.

## 1. What the port is made of

Measured on 2026-12-11. Each file was compared, ignoring whitespace, with every commit of its source repository up to
2026-11-05, and the closest commit taken as the fork point. "Own lines" is the diff against that commit: what Deadlocked
changed itself. The figures in [a5.md](a5.md) are against rac3 at a later pin, so they mix Deadlocked's changes with rac3's
own since the copy; the two sets of figures are not in conflict.

| part | source and fork point | own lines | what the own lines are |
|---|---|---|---|
| `src/platform` | rac1 (asm coroutine, x86-64 / AArch64) | (not split) | the same files as `rac::platform`; `RAC_KNOB_COROUTINE 1` |
| `runtime/` (52 files) | rac3, 2026-10-20 .. 10-28 (`0588d5b`, `2e21960`, `858a12e`, `c611112`, ...) | 4 .. 12 in 39 files (the namespace) | renames only |
| `runtime/gs/gs_emu.{cpp,h}` | rac3 `c611112` (10-28) | 152 + 58 | Deadlocked's own: the CT PSMs mapped to their colour types (`ct_of`), upload hooks for the GPU core, the mip levels' TEX0 for the dry pictures, `DL_TEX_VERIFY` (testing) |
| `runtime/ee/ps2_fpu.h` | rac3 `0588d5b` | 93 | the AArch64 path (FPCR's FZ for macOS arm64) and the testing switch read once |
| `runtime/iop/iop_modules.cpp` | rac3 `50a5ca2` | 65 | Deadlocked's IRX list (its loadfile and heap servers) |
| `runtime/ee/ee_interpreter.cpp` | rac3 `6422364` | 57 | the MMI halfword ops (PADDSH .. PMFHL.LH, status.md "Level 1") |
| `runtime/vu/vu1.cpp`, `vu0.cpp`, `vu_prof.h` | rac3 `858a12e` / `2e21960` | 38, 30, 26 | the VU self-check (`DL_VU_SELFCHECK`), programs by hash |
| `runtime/kernel/ee_kernel.cpp`, `ipu/movie_hw.cpp`, `iop/snd989_iop.cpp` | rac3 | 18, 18, 14 | small fixes |
| `src/render/gs/gs_core.*`, `gs_device.h` | rac2 `6f4143d` (2026-10-27, "Metal: native Metal on macOS ...") | 1280, 73 | the composite: the MRP draws the 2D (Deadlocked's D2, no replica in the picture) |
| `src/render/vk/*`, `src/render/mrp/*` | new (rac2's Vulkan GS device as a start) | (all) | the MRP device; already drawn on `rac::gpu::Device` by `tests/gpu_vk/dl_checks.h` (checks 9 .. 13) |
| `src/game/lib/*` | rac1 / rac3 pattern | (all) | libkernel, libpad, libmc, libmovie (the player ported by hand), libsif, libhw |

So the PS2 runtime is **rac3's of late October** with a few hundred lines of Deadlocked's own, not a third design. Where rac3's
form of a group (A5) differs from Deadlocked's file, almost all of the difference is rac3's own work since the fork, which
Deadlocked gains by taking the form. One check against an easy reading: `vu1.cpp` is nearer the engine's rac1 form (195 lines)
than its rac3 form (435), but its own lines against rac3's October file are 38; the distance to the rac3 form is rac3's later
work (M-series), not a sign that Deadlocked is rac1's.

## 2. The PS2 runtime: which form each group takes

The groups as `RAC_GAME_PS2_GROUPS` names them ([a5.md](a5.md), chain up to `a5-gs-emu` `e90a446`). Deadlocked would set:

| group | form | Deadlocked's own lines to carry | how |
|---|---|---|---|
| `xgkick`, `sif`, `ee_callback`, `iop_ram`, `vif_unpack` | shared | renames | none |
| `ee_memory` | shared, rac3's variants | 8 + 10 | none: the header's compile definitions as rac3's |
| `ee_fpu` | shared | 93 | the engine's `ps2_fpu.h` already has `EeRounding` and the AArch64 FZ path (`RAC_PS2_FPU_ARM_FZ`, rac1's): set to 1; compare the two FZ paths line by line |
| `ee_interp` | rac3's side | 57 | the MMI halfword ops join the engine's interpreter for every game (they are R5900 instructions, not game behaviour); oracle batch |
| `vu_interp`, `vu0`, `vu1` | rac3's | 10, 30, 38 | the self-check (`DL_VU_SELFCHECK`, as rac3's `RAC3_VU_SELFCHECK`) stays in the game, as rac3's does; its own lines in `vu0` / `vu1` are read against rac3's forms first |
| `ee_hw`, `ee_kernel` | rac3 forms | 12, 18 | rac3's form is the later version of the same file (Deadlocked's own lines are 12 and 18): read them against it |
| `iop` | rac3 form | 65 + 14 | the IRX list is game data: a table in Deadlocked's description, not engine code |
| `movie` | rac3 form | 18 | the player (`libmovie`) stays the game's; `RAC_KNOB_MOVIE_DECODER` as rac3's |
| `gs_emu`, `gs_state` | rac3 form, with additions | 152 + 58 | see section 3: this is the open question |

Nothing here needs a Deadlocked form directory (`forms/<group>/deadlocked/`). Every own change is either an R5900 / VU
correctness fix that belongs to all games, or game data for the description.

## 3. The renderer: the open question

Deadlocked draws through two GS pieces of different origin: rac3's replica (`gs_emu`, the A5 form `gs_emu/rac3`) for the
local memory the game reads back, and rac2's GPU core (`gs_core`, now the engine's `rac::gs_gpu`) for the picture. The engine has
two replicas today: the A5 form and `rac::gs` (rac2's `gs_emu` / `gs_raster`, which `gs_gpu` is typed against and rac2's G6
aliases). To decide with the engine thread:

1. **Which replica feeds `gs_gpu` for Deadlocked.** Either Deadlocked moves to `rac::gs` (as rac2 does in G6; its `gs_emu` own
   lines move into `rac::gs::Hooks`), or `gs_gpu` takes a second input from the `gs_emu/rac3` form. The first leaves one GPU
   path; the second keeps rac3's replica, which rac3 also needs. Recommendation: `rac::gs` for the picture (one GPU path), the
   A5 form only where a game's generated code reads the GS's local memory, until the two replicas converge.
2. **Where the composite goes.** Deadlocked's ~1280 lines (the MRP draws the 2D, `DL_MRP_COMPOSITE*`, 0 differ on level 1) are
   an addition rac2 does not have. They fit `gs_gpu` as an option off by default (`RAC_KNOB_GS_GPU_COMPOSITE`, rac2 and rac3
   unchanged), proved by Deadlocked's own composite check, after G6 lands in rac2.
3. **The MRP frame per view.** `gs_gpu`'s MRP frame (`init_mrp`, `present_view`, the `view_tan` hook) knows one view.
   Split screen needs the view's tangents and projection per `ViewId` (rac/core/views.h). The facade already has
   `set_viewport` per view (gpu-device.md section 5). The change: the hooks that give the frame's view take a `ViewId`, and
   `kMaxViews == 1` compiles to today's code. RAC3's multiplayer (up to four views) is the first game that can prove it.

## 4. What Deadlocked lacks to be attached: a gate

Every engine bump needs the game's gate (DESIGN.md section 5, rule 1). Deadlocked has the checks, not the gate that runs them.
A first gate, from what the port already has:

| row | what | from |
|---|---|---|
| build | configure and build with `DL_NO_GENERATED=OFF`, 0 warnings new | CMakeLists.txt |
| VU | level 1, 9500 frames, `DL_VU_SELFCHECK=1`: 0 differ | status.md "The VU programs as C++" |
| walker | `DL_MRP_WALK_CHECK=2` on level 1: 0 differ | status.md "The MRP" |
| composite | level 1, 8700 frames, mode 2: 0 differ, the published pictures 0 differ | status.md |
| tours | `DL_PAD_SCRIPT` runs (the boot to level 1; `DL_LEVEL` on each of the 11 story levels), RAM hashes and `DL_VK_SHOT` pictures against goldens | status.md "Phase 1" |
| oracle | the R5900 batches the port has | tests (to list) |

The goldens are taken once at `8fb60ae`, before any engine code enters. The gate is the port's to write. This page proposes
it.

## 5. Order

Each step is a branch. Engine steps keep rac1, rac2 and rac3 byte-identical (their usual proof); Deadlocked steps wait for
its owner.

| step | where | what | proof |
|---|---|---|---|
| E1 | engine | the `ViewId` in `gs_gpu`'s view hooks (section 3.3), `kMaxViews 1` unchanged | the other games' objects identical; RAC3 split screen later |
| E2 | engine, after G6 | the composite as a `gs_gpu` option (3.2), from `8fb60ae` | `tests/gs` with Deadlocked's composite compare, off for the others |
| E3 (done 2026-12-11, branch `dl/e3-ps2-groups`) | engine | `tests/build/deadlocked.cmake` names its groups (section 2) and the FPU knobs (`RAC_KNOB_FPU_ARM_FZ 1`, `RAC_KNOB_FPU_NEAREST_ONCE 1`) | the build test (below) |
| E4 (done 2026-12-11, branch `dl/e4-mmi-half`) | engine | the MMI halfword ops as `RAC_KNOB_EE_MMI_HALF` (section 8); the VU self-check read: nothing to join | rac3's 22 PS2 objects identical with the knob unset; Deadlocked's oracle at D2 |
| D0 | Deadlocked | the gate (section 4) and its goldens at `8fb60ae` | itself |
| D1 | Deadlocked | `engine/` submodule; `platform`, `io`, `jobs`, `profiler` (lanes, rac2's `.def`), `pad` (SDL GUIDs, DESIGN 12.1) | the gate |
| D2 | Deadlocked | the PS2 groups of section 2, its `runtime/` removed | the gate, the oracle |
| D3 | Deadlocked | the renderer on `gs_gpu` and the facade device (section 3) | the gate's composite and pictures |

E1 .. E4 can start now: none needs Deadlocked's repository. D0 .. D3 come after RAC1 and RAC3 finish their native
porting (the user's order, 2026-12-10), and need Matteo.

## 6. Not the engine's

Missions (the 0xc68-byte level header, 256 mission slots), the bots, the weapon mods, the vehicles and DreadZone's presentation
are game code and stay in Deadlocked. Its 14 code images and the co-op ids (+20) belong in its description (stage D's level
table). Online play stays out (DESIGN.md 12.5; [online.md](online.md) for a later `rac::net`).

## 7. E3's build test (2026-12-11)

`tests/build` with `GAME=deadlocked`, `NO_GL=ON`, the modules `io platform pad profiler jobs vk ps2` and the groups of
section 2, on `a5-gs-emu` `e90a446` merged with `engine-1.0` `edabd0f` (branch `dl/e3-ps2-groups`): every object compiles
(gcc, `-Wall -Wextra -Wpedantic`), the PS2 library's 255 functions in namespace `dl`, no new warning beyond the ones rac3's
description gives (`__int128` in `ee_interpreter.cpp`, one unused variable in `vu_interpreter.cpp`).

One finding: the group `iop`'s rac3 form does not compile against **Deadlocked's own 989snd** (`third_party/989snd` at
`8fb60ae`). rac3's form calls `snd::Player::Tick(out, frames, multi, channels, hp, hp_multi)` (rac3's multichannel and
high-precision mix); Deadlocked's copy of 989snd is older (`player.h`, `synth.*`, `voice.*` differ). With rac3's 989snd as the
headers (`GAME_DIR` pointed at rac3 for the third-party headers only) the group compiles. So at its step D2 Deadlocked takes rac3's
989snd with the `iop` group, or the group gets a knob for the older `Tick`; the first is simpler (989snd is vendored and the same
library). Its sound is then checked by the gate's tours (WAV).

## 8. E4: the MMI halfword ops and the VU (2026-12-11)

**The ops.** Deadlocked's interpreter (rac3's of 2026-10-25 plus its own lines) has seven MMI instructions the engine's rac3 side
lacks: PCGTH, PADDSH, PSUBSH (MMI0 0x06, 0x14, 0x15), PCEQH, PADDUH, PSUBUH (MMI1 0x06, 0x14, 0x15) and PMFHL.LH (sa 3).
Without them its level 1 stops on `unsupported` in the oracle. They are R5900 instructions, so they belong to every game, but
adding them would change rac3's object: they enter behind `RAC_KNOB_EE_MMI_HALF` (PRIVATE to `rac_ps2`, unset 0), on rac3's side
only (rac1's side, `RAC_KNOB_EE_INTERP 1`, is untouched). Deadlocked's description sets 1. The code is Deadlocked's, with the
same formulas, written in the engine's one-line form. Proof here: with rac3's description the 22 objects of `rac_ps2` are
byte-identical to the branch's base (tests/build, gcc, Release). With Deadlocked's they compile. Their run is Deadlocked's oracle
at D2. When rac1 and rac3 converge their interpreters, the knob goes and the ops stay.

**The VU.** Deadlocked's own lines in `vu0.cpp` and `vu1.cpp` (30 and 38) are testing switches (`DL_VU1_CAPTURE*`,
`DL_VU1_PKTDUMP`, `DL_VU0_DUMP_SETS`, `DL_VU_FALLBACK`, `DL_VU1_SKIP`, `DL_VU*_INTERP`) and a portable profiler clock in place
of `rdtsc`. The engine's `vu0.cpp` already has the portable clock (`prof_ticks`, nanoseconds off x86-64). The switches are the
port's tools. They stay in the game, or join the engine later as `<PREFIX>` options if another game wants them. Nothing to join
now. The self-check (`DL_VU_SELFCHECK`) is game code in both ports.

**The pieces its port still carried (2026-12-24).** Its `docs/engine-needs.md` listed four more; `tests/ps2/forms/run.sh` checks
each with no game data, on x86-64 and AArch64 (qemu):

- `RAC_KNOB_MOVIE_CLOSE_FADE` (unset 0): a movie closed in mid-sound fades its next 5 ms to 0 instead of cutting them (a click).
- The GS replica (`gs_emu/rac3`) builds on AArch64: `t8_run_simd` over the game's sse2neon, scalar on any other CPU. No knob.
- `RAC_KNOB_VU1_PROGRAM_MEMO` (unset 0): `vu1::program_in` keeps its answer until the micro memory is written (`vu1.h`).
- PMADDH (MMI2 0x10) and PINTEH (MMI3 0x0a), under `RAC_KNOB_EE_MMI_HALF`.
- The same knob covers PMSUBH (MMI2 0x14, moby colour blending), PREVH (MMI2 0x1b, lobby byte swaps) and PSLLH (MMI 0x34, emitted inline by the recompiler).

## 9. The co-op and more than two players (2026-12-11: what is known, what to measure)

The user's goal (2026-12-11): Deadlocked's story co-op playable online as well as in split screen, and if possible with more
than two players, with the original two-player experience kept as it is. Whether it is feasible depends on what the game's
code assumes about two players. This section separates what is read from the port's reversing notes from what the
generated code still has to show.

**Read (docs/reversing in the port, 8fb60ae):**

- **The co-op maps are their own level ids.** A new game picks level 1 or 21 (0x4ca81c: `next_level = f_4ca8e8() ? 21 : 1`).
  `f_4ca8e8` tests the mode words 0x21edd4 / 0x21edd8, or 0x21ee18 with `f_4a22e0() == 1`. Ids 21..35 run the same code record
  as 1..15, with their own map data and the base level's audio and scenes. So the co-op is the story's code with a mode set,
  not separate code. The extra data per map (*hypothesis*: lighter detail for two views) is the only thing that differs.
- **The front end keeps eight player slots.** `settings_copy_hyp` 0x45cb88 copies the settings block 0x171d38 into eight
  slots at 0x1dfab0 (stride 4 per player, 0x20 per setting). So the front end's per-player data is sized for 8, not 2.
- **The online code already carries more than two players.** The multiplayer image (ids 41..74) runs online matches with up
  to 10 players and local split screen with up to 4 ([Wikipedia](https://en.wikipedia.org/wiki/Ratchet:_Deadlocked); not
  checked against the code). The co-op itself is two players: Ratchet and a second player as a combat bot
  ([fandom](https://ratchetandclank.fandom.com/wiki/Ratchet:_Deadlocked)).
- **Where the mode is read.** Folded addresses in the generated sources: 0x21edd4 is read 355 times in the boot module and
  once in level 1's code, 0x21edd8 121 times and once. The level code reaches its globals mostly through registers, so these
  counts are a lower bound for the level side. A map needs the runs below.

**What the two-player assumption may sit in (to check, in this order):**

| place | the question | how to measure |
|---|---|---|
| the player list | is the hero / player array sized by a count word (2 in co-op) or by a fixed 2? | the RAM of level 21 against level 1 at the same frame (`DL_RAM_DUMP`), the words that are 1 vs 2; `DL_WATCH` on them |
| the views | the split screen's two views: a count word, or two fixed passes? | the frame's viewport list in the MRP's hooks (docs/reversing/mrp_addresses.md) on level 21 |
| the pads | which pad slots the co-op reads | libpad's port and slot arguments (src/game/lib/libpad.cpp) on level 21 |
| the HUD | per view, or drawn for player 0 and 1 explicitly | the HUD's draws per frame on level 21 against level 1 |
| death and revive | the partner's countdown: a per-player timer, or "the other player" | the hero's state words on a scripted death |
| spawns | the co-op spawn points per map: two in the map data, or one with an offset | the +20 map data against the base's (the header's sections, dl_level_sections.py) |
| missions | arena challenges and mission scripts that name player 0 / player 1 | the mission loader's per-player reads (the 0xc68 header's sections) |
| the camera | the co-op camera per player | the camera's records per view (camera.md, C2 with `ViewId`) |

**For the engine (online.md, the N-player co-op model):**

- Players, views and pad slots stay separate indices (DESIGN 12.3, `PlayerId` / `ViewId` / `PadSlot`). Online co-op is
  two players with one view each on two machines, so it needs no split screen at all. That makes it the cheapest first
  step: the original two-player co-op, each player on their own machine, through `rac::net`.
- More than two players is a change to the game's data, not only to the engine: every place in the table above that is a
  fixed 2 becomes the description's `kMaxPlayers` behind an option whose default keeps 2 (the original experience). The
  online thread's model should let a game declare where its player count lives (a word in EE memory, read by the game
  code), so the engine can raise it without editing ported functions in place.
- What can be promised before measuring: nothing about more than two. What the code reads shows whether it is a count
  (cheap) or a hard-coded pair (a port of each such function with a loop over players, proved against the original at
  count 2).

The measurements need the port's build at `8fb60ae` (in progress on branch `native/engine` of the port, 2026-12-11). Their
results go into this section.
