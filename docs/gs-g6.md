# G6: rac2 draws through the GS module (plan, 2026-12-11)

This is the plan for the G6 row of docs/gs.md section 5. Today rac2 runs its own GS: its replica (`runtime/gs`) and its GPU core
(`src/render/gs`). After G6 it runs the engine's: `rac::gs` (the replica) and `rac::gs_gpu` (the core) with the MRP on. The
engine's side is written by the engine's thread. rac2's side is the RAC2 thread's to do and to decide; nothing here edits rac2.
Each step names its owner and the gate that proves it.

## Where it starts

- **The A/B so far, with two GSs in one process** (G3 and G4, docs/gs.md sections 11 to 13, scratch copies of rac2 9883cd7):
  - the engine's replica gives the same primitives as rac2's, marks included;
  - the engine's core draws pictures identical to rac2's on levels 2, 7 and 11. It does so both on rac2's own `VkGsDevice`
    (`G3_LIVE_MRP=1`) and on the facade's device. The ties, tfrags, instancing and the simple shader are all on the GPU.
  - Those runs had the ambient occlusion off and `RAC2_DRAW_THREAD=0`.
- **Layer 1's proof with the AO** (2026-12-11, same harness): the engine's core on rac2's `VkGsDevice` (`G3_LIVE_MRP=1`),
  rac2's MRP defaults on both sides and the AO forced on (`RAC2_AO=1`, `G3E_AO=1`: headless, rac2's AO follows the game's
  option, which is off). After the warm-up, 136 of 141 pictures on level 7 are rac2's, 141 of 141 on level 2, and 137 of 139
  on level 11. The other five are isolated frames, each different over the whole picture by at most 6 (levels 7 at 133 and
  203, 11 at 142) or in a few pixels by 1. That is the AO's shape. **Found:** the view's tangents. The harness handed
  the engine's core rac2's `g_view_tan` when it asked, and the game's thread changes them at any time; now rac2's core gives the
  tangents its AO took (the patch's `g3_live_tan_used`), queued for the engine's AO of the same frame (`G3_LIVE_TAN_NOW=1`: the
  old way). Then level 7's frame 203 and level 11's frame 142 are rac2's. Left: level 7's frame 133, which differs with the AO
  off too (134 pixels, next to a vsync without a picture: the window's pacing, the AO spreads it), and two frames of 3 and 6
  pixels by 1 (level 7's 134, level 11's 154). **For step 3:** `view_tan_x` / `_y` must give the tangents of the frame being
  drawn, as rac2's core reads them at its AO, not later.
- **The engine's code** is on rac-engine `design/gs`. It is not in `engine-1.0`, which rac2 pins (its `engine` submodule is at
  e291690).
- **rac2 has moved on since the pin.** `native/1.0` (0d89557, public) is 18 commits past 9883cd7. Three of those commits touch
  the GS:
  - 0088c98: the core's one profiler zone, `kDrawFenceWait`, now goes through the engine's profiler;
  - 72e3512 and 6f99b2a: rac2's Vulkan device (the input-attachment layout, and the fragment shaders without the CLUT).
- **A rac2 bug.** On an `MrpTarget`, rac2's DATE fetch reads an input attachment that is never bound. By default the shadow
  under Ratchet comes out lighter than the GS draws it (level 7). `RAC2_VK_MRP_INPUT_ATT=1` hides it. The bug is older than
  72e3512 and separate from it (that commit only chose the layout of a target that is not an input attachment).

## Two layers

**Layer 1 is the replica and the core.** rac2 switches to `rac::gs` and `rac::gs_gpu`, but keeps its own devices
(`VkGsDevice`, `MetalGsDevice`) behind the module's `GsDevice` seam. The module's `gs_device.h` has the same declaration as
rac2's, in another namespace; `g3_live.sh` already checks that they match. Keeping the devices means:
- the AO, `present_view` and Metal keep working;
- rac2's device fixes since the pin stay where they are;
- rac2's build needs no facade shaders, no volk and no `gpu_vk_device`.

**Layer 2 is the facade's device**, later, Vulkan only. It is a runtime choice of device, so it can be switched on and off
without a rebuild. The AO in the facade (G4.4d) is done (docs/gs.md section 13); Metal waits on an MSL translation of the GS shaders.

## Layer 1, step by step

| # | Owner | What | Gate |
|---|---|---|---|
| 0a | engine (done, b619646) | The module catches up with native/1.0: the core's `kDrawFenceWait` zone through `rac::profiler`, with rac2's zone list (the module's zones are empty now, so rac2 would lose this one) | G2b; the G4 checks |
| 0b | engine (done, b619646) | A knob for the MRP: `RAC_KNOB_GS_GPU_MRP` (0/1) and the game's include directories for `<rac_gs_gpu_mrp.h>` | rac1/rac3/Deadlocked `tests/build` objects unchanged |
| 0c | engine (done, b619646) | The core and the facade call 7 of rac2's `mrp::` functions directly: `tie_triangles`, `tie_col`, `tfrag_triangles`, `texture_asset`, `image_hash`, `world_group_texture`, `moby_native_cpu`. They move into `gs_gpu::Hooks`, beside the MRP's others. The module then needs rac2's MRP *types* (a header) but none of its symbols, so no link cycle between an engine library and a rac2 one | G2b; the G4 checks (levels 2, 7, 11) |
| 0d | engine (done, 56d7649) | CI's G2b and G4 syntax steps repinned from 9883cd7 to rac2's public native/1.0 (6a7b4f1, done: `run_g2b.sh`, `facade_shaders.py` and the stubs take both; G2b the same on the 890M), then to the baseline B when step 1 lands | CI green |
| 0e | engine (done, engine-1.0 8a6d87e: objects the same for rac3 16, rac1 11, rac2 5, Deadlocked 10) | `design/gs` merged into `engine-1.0`. Its one conflict is `CMakeLists.txt`'s `RAC_ENGINE_NEEDS_` lines: keep both | `tests/build` objects of rac1, rac3 and Deadlocked byte-identical; CI green |
| 1 | rac2 | **The baseline B**: the shadow fix lands on native/1.0 first, so both sides of the A/B carry it. Then record B's tours (traces and pictures), its validation run and its profiler numbers | rac2's own gates |
| 2 | rac2 | The build: the `engine` submodule bumped to 0e's commit; `RAC_GAME_MODULES` gains `gs gs_gpu`; `RAC_KNOB_GS_GPU_MRP 1` with rac2's include directories. `tests/gs/g4/rac_gs_gpu_mrp.h` moves into rac2's tree (for example `src/rac_game/`). After step 3, its vertex conversion (`to_module`) and its include of `runtime/gs/gs_emu.h` go away | builds on rac2's CI targets |
| 3 | rac2 | **The switch**, one commit (see below), after rac2's camera lot 5b and engine steps 0a to 0e | the gates below |
| 4 | engine | The performance A/B. Engine side done: `g2b --replay`'s timing (docs/gs.md section 14), where the module's replica costs what rac2's does and its core plus the facade's device costs up to 9 % more of the core's time (the device: layer 2's). For layer 1: B against B plus the switch with rac2's profiler, on the tours | no frame-time loss beyond the noise of B against itself |

Step 3 has to be one commit: rac2's core takes rac2's `gs::Primitive` (fields `moby`, `sub`...), the module's core takes
`rac::gs::Primitive` (`marks`), so neither the replica nor the core can move alone. A CMake option that builds either GS would need
every user to compile against both types; that costs more than it saves, so the rollback is a revert (below).

## Step 3's inventory (rac2; counted at native/1.0, to confirm)

**Removed:**
- `runtime/gs/gs_emu.{h,cpp}` and `runtime/gs/gs_raster.{h,cpp}`: now the module's `gs_replica` and `gs_raster`;
- `src/render/gs/gs_core.{h,cpp}`: now the module's core.
- `runtime/gs/gs_state.cpp` is rac2's own GS state (`GsState`, `g_parsing_sky`): read whether it stays.

**Compiled against the module's types:**
- 11 files use `gs::Gs`, `gs::Primitive` or `gs_global()` outside the GS directories:
  - `runtime/mrp/`: `chain_2d.{h,cpp}`, `d2_native.h`, `fx_particles.h`, `sky_native.{h,cpp}`, `tie_mrp.h`;
  - `runtime/recomp/`: `rc_game.h`, `rc_gpu.cpp`;
  - `src/game/render/vu1_moby.cpp`, `src/render/vk/vk_headless.cpp`.
- A `rac2::gs` alias header (`using rac::gs::Gs;` and the rest) keeps their names.
- About 23 uses of `.moby` and 9 of `.sub` on primitives become `marks` (moby 1, wide 2, sub << 2, fx << 8, fx_id << 32;
  `gs_gpu::PrimMarks` is the core's reading of them).

**rac2's game parts, as the module's hooks.** The working reference is `tests/gs/g3_live.cpp` (`Rac2Hooks`, `EngineSide`) and
`tests/gs/g3_live.patch` (where rac2's replica gives each one):
- `rac::gs::Hooks`:
  - `kick`: the marks, and the EE's triangles dropped while the MRP's sky is open;
  - `reg`, `gif`;
  - `upload`, `upload_done`, `store_image`, `tex_frame`;
  - `pixel_changed`, `fast_upload`;
  - `drop_image`, `decoded`;
  - `ee`;
  - `chain_skip`, `chain_tag`, `chain_end`.
- `rac::gs::Vif1`: rac2's VU1.
- `rac::gs_gpu::Hooks`: the marks, `program_hash`, `hud_squeeze`, the race check, the MRP's modes and assets, the view's
  tangents, and 0c's functions.
- `rc_gpu.cpp`:
  - keeps `set_batch_runs(true)` with a GPU backend (the pictures depend on it, section 12);
  - hands its GS stage's own primitives as the module's (sky, 2D quads, particles, ties and mobys as type 9, tfrags as type 10
    with `record` / `group` / `n` / `b0`), as section 13's step 2 did.
- The devices: `VkGsDevice` and `MetalGsDevice` implement `rac::gs_gpu::GsDevice` (a change of namespace).
  `create_vulkan_gs` and `create_metal_gs` return `rac::gs_gpu::create_gs_core(device)`.

**rac2's two decisions** (docs/gs.md section 8; the RAC2 thread, 2026-12-11):
- The chain substitutes (the widescreen's shadow chains): for step 3 rac2 keeps a walker of its own over the module's pieces.
  A generic "walk this range from another buffer, then put the state back" comes into the module later.
- The skip ranges' program starts: the module's real start (`Vif1::Kick`), no hook for rac2's stale `vu_start_`. A tour that
  differs because of it is investigated.

## The gates for step 3

The method changes: there is no second GS in the process any more. The A/B is build against build, B against B plus the switch,
on the same rac2 commit, the same GPU and rac2's defaults (AO on, the draw thread as it is). There is no warm-up allowance:
both builds run from boot, so a difference at any frame is a finding.
1. **The tours** (boot, 1, 2, 7, 11, 22): the R2BT traces the same, and their pictures byte-identical. Run them on the GPU's GS
   with the MRP, and with the replica renderer (`RAC2_GPU_GS=0`).
2. **The validation layer:** level 1 on the GPU, MRP, 3,000 vsyncs, with no message (rac2's own gate for its device commits).
3. **macOS:** builds and boots, and the tours run through rac2's Metal device.
4. **Performance:** step 4's profiler A/B.
5. **The engine:** the `tests/build` identity for the other games, and CI.

## Rollback

The switch lands on rac2's `native/engine` branch, the RAC2 thread's. It never
lands on `main` or `polish`. Undoing layer 1 is reverting step 3's commit and moving the `engine` submodule back to its previous
pin; steps 0a to 0e change nothing for a game that doesn't take the module. Layer 2 rolls back with its device switch.

## Layer 2, later (Vulkan)

1. G4.4d: the AO in the facade. **Done** (2026-12-11, docs/gs.md section 13): `rac::gpu::Device` has the colour images in
   other formats with their mips, `make_mips` and a second frame; the Metal device follows (it refuses them for now).
2. `present_view` in the facade (it saves a copy per frame). **Done** (2026-12-11, docs/gs.md section 13).
3. The facade's shaders built by rac2's CMake. **Done** (2026-12-11): `rac_gs_gpu_facade_shaders(<target> SHADERS_DIR <rac2's
   src/render/vk/shaders>)` (src/rac/gs_gpu/FacadeShaders.cmake, defined when the game takes gs_gpu) runs
   `src/rac/gs_gpu/facade_shaders.py` (moved from tests/gs) and glslc into `.spv.inc` files of an INTERFACE target, the game
   includes `<rac/gs_gpu/gs_facade_shaders.h>` and hands `facade::embedded_shaders()` to `facade::make_device`. CI's check
   (tests/gs/facade_shaders_check): the 17 embedded shaders word for word those compiled by hand, rac2 6a7b4f1 and 9883cd7.
4. A runtime choice, for example `RAC2_GS_DEVICE=facade`.
   - Its gates are the same as step 3's, and also the G3-style comparison of the two devices in one build.
   - The default changes only after those gates pass.
5. Metal: the GS shaders translated to MSL, then the same gates on macOS.
