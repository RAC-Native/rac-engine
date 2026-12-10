# rac::gs: the GS replica's GPU core, shared by rac2 and Deadlocked (design, 2026-12-10)

Status: **design** (branch `design/gs`, on `design/deadlocked`). No game uses it, and no game is switched by this work.
gpu-device.md section 3 recorded the idea ("a later module: the GS replica"); this file makes it a plan.

## 1. What it is

rac2 and Deadlocked draw the PS2's GS on the GPU the same way. A replica of the GS (registers, local memory, the
primitives as the GIF assembles them) feeds a core (`gs_core.cpp`), which turns each primitive into GPU draws on a small
device. Between primitives, the core keeps host transfers, render targets, textures, depth and the PCRTC's picture
consistent. Both games have this core:

| | rac2 (`polish` 9883cd7) | Deadlocked (8fb60ae, paused) |
|---|---|---|
| core | `src/render/gs/gs_core.cpp`, 4430 lines | `src/render/gs/gs_core.cpp`, 2107 lines, "ported from rac2-native's" |
| device | `GsDevice` (`gs_device.h`): Vulkan `vk_gs_device.cpp` 1858 lines, Metal `metal_gs_device.mm` 728 | `GsDevice` (older), Vulkan only |
| replica | `runtime/gs/gs_emu.h` (647 lines), `gs_state`, `gs_raster` (a software GS: the reference) | `runtime/gs/gs_emu.h` (518), `gs_state`, `gs_store` |
| game parts in the core | the MRP's targets, ties, tfrags, mobys, 2D chains, ambient occlusion (about 600 references) | `host_texture`, `texture_in_memory`, `read_frame` / `read_depth`, widened views (`x0`), the composite |

The two cores share an ancestor but have diverged: the replicas differ in about 600 lines, and the cores use different
device revisions. So there are three copies of one idea. The engine's `rac::gpu::Device` was drawn from rac2's `GsDevice`,
and it now runs Deadlocked's whole renderer contract (gpu-device.md 6c).

## 2. The base: rac2's current core

- **rac2's core, not Deadlocked's.** The proof is against rac2's GS paths, which are current and tested every day (tours,
  R2BT traces, pictures). Deadlocked's core is an older fork of it, so starting from it would add a difference wherever rac2
  has moved on. Deadlocked's additions (the table above) are listed for later (section 6), not ported now.
- **The replica comes with it.** `rac::gs` needs `gs::Gs` and `gs::Primitive`. The engine's A5 PS2 runtime has rac3's
  `gs_state` group only, which is a different replica. rac2's `gs_emu` / `gs_state` / `gs_raster` move with the core, taken
  from rac2 at a pin. rac2 is MIT, like the engine; this repository already reads rac2 for the profiler's replay.
  - Reconciling it with rac3's `gs_state` (A5) and with Deadlocked's replica is a later step. No game's replica is replaced
    until that game switches.
- **The shaders move with the core.** rac2's `gs_main.glsl`, `gs_vert.glsl`, `gs.vert` / `gs.frag`, `gs_fetch.frag`,
  `gs_dst.frag`, `gs_early.frag`, `gs_simple*.frag` and `gs.metal` become the module's. Their bindings change to the
  facade's:
  - textures at 8;
  - the target's pixel through `PipeKey::reads_target` (set 1 binding 0; Metal `[[color(0)]]`);
  - the CLUT in `Bindings::inline_data`;
  - the pipeline choices (`kGsPipe*`) in `PipeKey::variant`.
  The module hands its `ShaderTable` to the game's device. The game compiles them (glslc / the Metal compiler) the way it
  does today, as the selftests do.

## 3. The boundary

What is the module's (`src/rac/gs/`, opt-in like `content`: only a game that names it gets it):
- the replica (`gs_emu`, `gs_state`, `gs_raster`), in `namespace rac::gs`;
- the core on `rac::gpu::Device`. It holds:
  - the render targets (`Rt`): their copies, pending rows, refreshes and downloads;
  - the texture cache and the mip atlas;
  - the depth buffers;
  - the batches (`record`, `flush_batch`), the coverage marks (`cover`, `cell_pack`) and the split draws;
  - the host transfers (`upload`, `upload_bytes`, `store`);
  - the PCRTC's picture (`vsync`, `present_*`, `publish`);
  - the scale;
- the GS's row operations on the facade. The device's `upload_rows` / `read_rows` / `present_copy` / `present_upload` become
  helpers over `upload_rect`, `blit_image`, `copy_regions` and `read_rect`, as `tests/gpu_vk/dl_checks.h` check 12 already
  does at an integer scale. rac2's `read_rows` takes a float scale; that is a blit rectangle too.

What stays the game's, behind a hook interface (`rac::gs::Hooks`, the game's object, null for a pure GS):
- rac2's MRP: its targets (`MrpTarget`, `mrp_target`, `present_view`, `mrp_unshare`), ties (`tie_*`, `draw_tie_cpu`), tfrags
  (`draw_tfrag_cpu`, `GsTfrag`), mobys, 2D chains, and ambient occlusion (`mrp_ao`, `GsDevice::ambient_occlusion`);
- the per-game environment switches (`RAC2_MRP_*`): read by the hooks, never by the module. The module reads its own few
  through `RAC_ENV` (for example `<PREFIX>GPU_SCALE`);
- the profiler's zones (through `rac::prof`, as the other modules do).

A hook is called where rac2's core now branches into the MRP: before a primitive is drawn (a hook may take it, like the
tie path), when a frame's target is chosen, at vsync before the picture is published, and when a target is dropped. The
exact list is the first thing G1 writes, read from rac2's core function by function.

Device calls rac2's core makes that the facade has under other names (or composes):
- `clear_texture` / `clear_target` / `clear_depth` → `clear_image` / `clear_depth`;
- `upload_texture` → `upload_image`;
- `copy_image` → `copy_regions`;
- `present_begin` / `present_end` → `begin_rendering` / `end_rendering` on the Present image;
- `sampled` → the core's own record;
- `pass_*` → `pass_begin` / `pass_end`.

Those that are the MRP's (`set_tie_buffers`, `use_tie`, `init_mrp`, `tfrag`, `ambient_occlusion`) go behind the hooks with
the rest of the MRP. A gap found while porting is a facade change, made first and checked by the selftests.

## 4. The proof (no game switched)

1. **The GS's own reference, game-free (G2).** Synthetic GIF streams go through the replica, then through both the
   software GS (`gs_raster`) and the core on the facade. The local memory and the picture are compared. Cases: every
   primitive type, frame format, test, blend, texture format and CLUT mode the raster handles, the transfers between them,
   and a store. This runs on every Vulkan device and on Metal in CI. Where the GPU and the raster legitimately differ
   (rasterisation rules, filtering), the case says so and compares what must match exactly.
2. **A/B on rac2's tours (G3), in scratch copies only.** A `git archive` of rac2 `polish` is built twice:
   - stock;
   - with `create_gs_core` returning an adapter over `rac::gs` on the engine's Vulkan device.

   Both run `rac2-boot` headless (`RAC2_GPU_GS=1`, the GS only, MRP off) and then the window's tours, on the same GPU. The
   pictures (`run_tours.py`'s `picture_*.png`) and the R2BT traces are compared byte for byte. Nothing is committed to rac2.
   Every pixel that differs is a finding (a sampler, a blend constant, a provoking vertex, a rounding); none is tolerated
   away.
3. **The MRP's hooks (G4)**, the same A/B with the MRP on.

## 5. Phases

| Step | What | Proof |
|---|---|---|
| G0 | this design | |
| G1 | `src/rac/gs/`: the replica from rac2 at a pin; the core without the MRP (its branches behind `Hooks`, null); the shaders on the facade's bindings; the row and present helpers | builds with rac2's flags; the selftests (gpu_vk, gpu_metal) unchanged |
| G2 | `tests/gs`: the game-free reference test (section 4.1) | every Vulkan device here and on CI, Metal on CI |
| G3 | the A/B on rac2's headless GS and its tours | pictures and traces byte-identical, or each difference reported |
| G4 | rac2's MRP behind the hooks (rac2's code, in the scratch copy first) | the same A/B, MRP on |
| G5 | Deadlocked's additions (section 6) as module calls or hooks | Deadlocked's own checks, when it attaches |
| G6 | a game switches (rac2 first), its own gate | the game's thread decides |

## 6. Later: Deadlocked's additions

These are Deadlocked's, past rac2's core: `texture_in_memory` and `host_texture` (the composite's 2D, `GsHostTexture`),
`read_frame` / `read_depth`, `host_memory`, widened views (`upload_rows` / `read_rows`' `x0`), `gs_store`,
`vsync_picture`, and `gs_read_display`. Each becomes a module call (a read of the core's state) or a hook. Its replica's
differences from rac2's are read when its owner agrees (online-n0.md's table: "to read when Matteo agrees").

## 7. G1's inventory: where rac2's MRP reaches into the GS (read at `polish` 9883cd7)

The replica carries the MRP as well as the core does, so G1 carves both.

- **`runtime/gs/gs_emu.h`** (52 references) and **`gs_emu.cpp`** (96; 2940 lines). The replica includes `runtime/mrp/`
  (`tfrag_mrp.h`, `fx_native.h`, `sky_native.h`, `tie_mrp.h`), `runtime/vu/vu1.h` (the VIF1 codes in a GIF transfer) and
  `runtime/kernel/ee_memory.h`. What reaches in:
  - `Primitive`: types 9 and 10 (a tie group, a tfrag group: `tie`, `tie_b0`, `tfrag`, `tie_group`), `fx` (an effects range's
    kind), the sky's clip-space vertices;
  - `Gs`: `tie_draw`, `tie_draw_batch`, `tfrag_draw`, `sky_mark`, `set_chain_fx` / `FxRange`, `moby_mark` / `moby_kicks` /
    `moby_check`;
  - the world's hooks (`set_world_hooks`: `WorldGifHook`, `WorldGroupHook`, `WorldCheckHook`), already function pointers;
  - the 2D chain's reader (`GifReader`, `set_gif_reader`, the state logs of `RAC2_MRP_CHAIN_CHECK`).

  The module keeps the GS (registers, PACKED / REGLIST / IMAGE, the local memory, the transfers, the texture decode and its
  cache). The MRP's record types become opaque to it: a primitive carries a `const void*` record and a kind, and the hooks
  read them. VIF1 inside a GIF transfer goes through a hook (`vu1` is the game's). EE memory reads go through `rac::ps2`'s
  accessors where the A5 chain has them, else through a hook.
- **`src/render/gs/gs_core.cpp`** (about 600 references): `mrp_ao`, `mrp_target`, `present_view`, `mrp_unshare`, `tie_*`
  (`tie_base`, `tie_plan_ref`, `tie_record`, `tie_check`, `tie_inst_place`, `draw_tie_cpu`), `draw_tfrag_cpu`, the
  `RAC2_MRP_*` switches (`draw_fast`, `tie_tpl_cache`, `sky_two`, ...), and `GsCaps`' MRP members (`tie`, `moby_light`,
  `mrp`, `indexed` / `instanced` for ties, `ao`, `cell_vertex`, `present_view`).
- **The environment.** The replica's and core's own testing switches (`RAC2_GS_CHECK`, `RAC2_NO_TEX_CONTENT`,
  `RAC2_TEX_STATS`, `RAC2_PACKED_TRIS`, `RAC2_NEAREST`, `RAC2_NO_MIP`, `RAC2_SCALE`) become `RAC_ENV("GS_CHECK")` and so on:
  `RAC2_*` for rac2, `DL_*` for Deadlocked, the same names. The `RAC2_MRP_*` ones stay the game's.
