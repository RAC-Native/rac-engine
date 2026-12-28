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
| G1a | `src/rac/gs/gs_replica`: the replica from rac2 at a pin, the game's parts behind `rac::gs::Hooks` (section 8) | **done**: builds with gcc, clang, devkitPPC; rac1 and rac3 objects unchanged |
| G1b | `src/rac/gs/gs_raster`: the software GS, the reference | **done** (its depth buffers per replica) |
| G2a | `tests/gs`: the engine's replica and raster against rac2's, the same GIF data (section 8) | **done**: the same, byte for byte |
| G1c | the core without the MRP (its branches behind `Hooks`, null); the shaders on the facade's bindings; the row and present helpers | builds with rac2's flags; the selftests (gpu_vk, gpu_metal) unchanged |
| G2b | `tests/gs`: the core on the facade against rac2's core on rac2's device (section 9; gs_raster informative) | stage 1 **done** (rac2's core on the facade: the same on RADV, llvmpipe, NVIDIA); stage 2 the engine's core, Vulkan here, Metal on CI |
| G3 | the A/B on rac2's headless GS and its tours | pictures and traces byte-identical, or each difference reported |
| G4 | rac2's MRP behind the hooks (rac2's code, in the scratch copy first) | **done** (section 13; the AO, G4.4d, at its end): the same A/B, MRP on, rac2's device and the facade's; levels 2, 7, 11 |
| G5 | Deadlocked's additions (section 6) as module calls or hooks | Deadlocked's own checks, when it attaches |
| G6 | a game switches (rac2 first), its own gate | the game's thread decides; the plan: docs/gs-g6.md |

## 6. Later: Deadlocked's additions

These are Deadlocked's, past rac2's core: `texture_in_memory` and `host_texture` (the composite's 2D, `GsHostTexture`),
`read_frame` / `read_depth`, `host_memory`, widened views (`upload_rows` / `read_rows`' `x0`), `gs_store`,
`vsync_picture`, and `gs_read_display`. Each becomes a module call (a read of the core's state) or a hook. Its replica's
differences from rac2's are read when its owner agrees (online-n0.md's table: "to read when Matteo agrees").

### 6.1 The device's extras (2026-12-22, `rac/gs_gpu/gs_device_extras.h`)

A game's device may do more than `GsDevice` asks. It says so through a second class, `GsDeviceExtras`, handed to the core
beside the device: `create_gs_core(device, extras, error)`. `GsDevice` and `GsRenderer` keep their declarations, so rac2's
devices and its calls into the core keep their objects; with no extras (the other overload, or null) `margin()` is 0,
`ex_` is never called and every path below is skipped: the core draws as before. Each path that uses an entry asks for
it, and an entry that answers false sends the core the way it goes without extras.

| entry | what the core does with it | Deadlocked's |
|---|---|---|
| `widen()`, `picture_aspect()` | the widened view (Hor+): every target takes margins each side (`Rt::mx`, `margin()`); a scissor as wide as the frame is the margins' too; full-width sprites, a flat layer of triangles and edge lines stretched into them (`stretch`); the picture published with the margins, its shape told back. Asked at each vsync; a new value drops the targets (their pixels through the local memory) | M7, the Widescreen setting |
| `move_regions()` | a target retaken at another width over the same memory keeps its pages on the GPU, the margins with them (`rewiden`): a blur's 256, 128, 64 pixel steps | the glow's small frames |
| `copy_depth()` | the depth read as colour: a game's sprites that write Z >> 8 into a frame's alpha drawn once from the GPU's depth (`depth_to_alpha`; `GsPush::flags` bit 31 for the device's fragment shader) | Orxon's fog |
| (GS behaviour, behind the extras for now) | T8H textures read from a CT32 frame's copy (its upper bytes the indices, the margins with them: `GsPush::flags` bit 29); FBMSK bits inside a channel kept by the shader from the target's pixel (bit 28, the mask in `GsPush`'s last word; a 16-bit frame's channels its top five bits). Gated on the extras so rac2's drawing stays as it is; a later release can take the gate away once rac2's tours show they change nothing there | the glow, level 2's frame halves |
| (GS behaviour, behind the extras for now) | a mipmapped primitive with its levels reads its base from the memory, not from a target's copy over it (the target's drawn rows downloaded, decoded again, the levels beside it in the atlas, `mip_atlas`'s `base`); a T8H texture's CLUT inside a target looked up like a T8's | tfrags whose base lies in a frame |
| (GS behaviour, behind the extras for now) | **ghosts**: a CT32 target another one replaces over its memory stays on the GPU (`Ghost`: its image and the exact pages it drew, `Rt::gpu_pages`, a bitset by 8 KB page set at each draw, cleared when an upload or the memory's rows go over them) instead of being downloaded. The next target over those pages takes them image to image (`take_ghosts`); an upload that covers a whole page drops that page, one over part of a page reads the page back first; a read of the memory itself (a store, a texture or CLUT decoded from the memory, a frame shown from it, `sync_all`, a rescale) reads back only the pages it needs (`settle`). A texture a live target holds is sampled from that target and settles nothing. At most 8 ghosts. `RAC_ENV("GPU_GHOSTS")=0`: downloaded as before; `RAC_ENV("GHOST_TRACE")=n`: the first n read-backs said, with their cause | the glow's and the blur's frames: Deadlocked's level 8 from 120 downloads every 60 vsyncs to none |
| `move_regions()`, again | the new target's rows the moved pages do not cover: only its new last row's pages uploaded from the memory (all of its rows when it has margins) | level 4 and 8: 157k uploaded rows every 60 vsyncs to 32k |
| (with a scale above 1) | `edge`: a sprite from pixel 0 begins half a pixel earlier, so the pixel's first columns and rows are drawn | the glow's coloured edge |

**The replica's absent levels** (not an extra: a knob of `rac::gs::Gs`, off by default). `set_absent_levels(true)`: a mip
level whose base is block 0 and is not the last, which is how Deadlocked marks a level it did not stream in, is stood in for
by the next level's texels repeated (`TexImage::absent`), and a base so marked becomes the primitive's `p.tex`. The core draws
such a texture from its own pixels, never from a target over block 0 nor through a download (`absent` in `draw_inner`,
`stretch`). Off, nothing changes; the GS reads the memory. `RAC_ENV("GS_ABSENT")=0` turns it off again (gs_emu's rac3 form
has the same knob, which Deadlocked's own replica uses).

**gs_emu's state-only mode** (rac3 form, off by default): `Gs::set_state_only(true)` makes every packet from then on update the
registers and the local memory only, as `gif_state_only` does: no primitive made, no texture decoded. For a game whose
pictures another replica and core draw while gs_emu keeps the state its code reads (Deadlocked with `DL_GS_CORE=engine`): the
same GS stream was otherwise parsed into primitives twice. Behaviour checked equal with it on and off (Deadlocked's gate, levels
2, 4 and 8: the same RAM).

Not with the MRP's frame (`mrp_`): its targets have their own scale and no margins. No per-axis scale entry: the core's
`upload_rows` / `read_rows` already take one per axis and Deadlocked draws at one scale.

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

## 8. G1a, G1b and G2a: the replica in the engine (2026-12-10)

**The module.** `src/rac/gs` is opt-in (`RAC_ENGINE_OPT_IN_MODULES`, design/modding's mechanism, its lines the same so the
branches merge): a game gets `rac::gs` only by naming it in `RAC_GAME_MODULES` or `RAC_GAME_OPT_IN`. rac1's and rac3's builds
(tests/build) choose the same modules as before and their objects are byte-identical (rac1 12, rac3 10).

- `gs_replica.{h,cpp}` is rac2's `runtime/gs/gs_emu` at 9883cd7, function by function, namespace `rac::gs`. It keeps the
  registers, the GIF paths' tags, PACKED / REGLIST / IMAGE, the uploads (with their fast loops), the local -> host transfer,
  the texture decode and its caches (by snapshot, by content), the mip levels, the sink and the runs of triangles. Its
  testing switches read `RAC_ENV`: `GS_CHECK`, `NO_TEX_CONTENT`, `TEX_STATS`.
- `gs_raster.{h,cpp}` is rac2's `gs_raster` with one change: the depth buffers are kept per replica, not one set in the process
  (two replicas: the collection, Deadlocked's views). `raster_forget(gs)` frees a replica's set. `RAC_ENV`: `NEAREST`, `NO_MIP`.
- `Primitive` keeps the GS's fields. The game's own come as `marks` (a run of triangles is one primitive only while they are
  equal: rac2's moby, sub, wide, fx, fx_id fit in its 64 bits), `clip`, and for the game's kinds from 7 on a `record` held by
  `std::shared_ptr<const void>` (a tfrag record lives as long as its primitive, as in rac2), `group`, `n`, `b0`.
- `Hooks` (one per replica, `Gs::set_hooks`) carries what rac2 had as globals or as its own members: `kick` (its marks and the
  wide picture's 2D, or not drawn: the 2D's reader), `reg` (the reader's register writes), `gif` (the mirror, the world's register
  file, the reader's data), `upload` / `upload_done` / `store_image` / `tex_frame` (rac2's process-wide hooks), `pixel_changed` and
  `fast_upload` (the substitutes' undo), `drop_image`, `decoded`.
- Not in the module yet, rac2's still: the chain's substitutes (the widescreen's shadow chains: a range walked twice, the GS,
  VIF and VU1 state saved and put back between), its skip and effects ranges (the game's policy, now through `Hooks::chain_skip` /
  `chain_tag` / `chain_end`), the VU1 itself (`rac::gs::Vif1`); the MRP's records (`tie_draw`, `tie_draw_batch`, `tfrag_draw`, `sky_mark`, the moby checks); the
  2D's reader; the wide picture's rules (`squeeze_2d`, the HUD's sides); the frame's IMAGE transfers as type 7 (`set_screen_area`).
  The chain walk is in the module since 2026-12-10 evening (below); `packed_tris` (the VU programs' triangle tags made at
  once, `packed_ok`, `PACKED_TRIS`) is in the module since 2026-12-10 evening, its check (`PACKED_TRIS=2`) with it.
- No SSE (PPC, AArch64): the T8 upload's column shuffle and its compare take scalar forms with the same bytes (rac2's AArch64
  used sse2neon). A big-endian host still reads the local memory as little-endian words (`r32`, `memcpy`): the Wii U port needs
  the local memory's accessors as `RAC_KNOB_EE_WORDS_BE` gave the EE's, when it draws through this module.

**G2a, the proof.** `tests/gs/run.sh` takes rac2's `runtime/` and `src/` by `git archive` at the pin (its checkout only read),
builds rac2's `gs_emu.cpp` and `gs_raster.cpp` with rac2's options and a stub file for the 20 symbols of the rest of rac2 they
link to (EE memory, VU1, the MRP: none on the tested path, each stub aborts if reached), and links both replicas into one test,
`tests/gs/g2_replica.cpp`. It makes GIF streams at random from a seed: uploads in the nine formats an upload writes, CLUTs,
textures in every format with TEXA and CSM1, mipmaps (MIPTBP1, LCM 0 / 1, MMIN), every primitive type, IIP, FST, CTXT, PRMODECONT,
XYOFFSET, scissor, the alpha / destination alpha / depth tests, blending, fog, FBA, frames CT32 / CT24 / CT16 / CT16S and
depth Z32 / Z24 / Z16 / Z16S; PACKED with every register form (A+D, NOP, the no-kick bit), REGLIST with its padding, IMAGE split
over tags and transfers; the local -> host transfer, FINISH. Three runs per seed: drawn (each primitive drawn by both rasters at
its kick, render to texture seen by later kicks), batched (the runs of triangles), and the three paths interleaved (each path's
tag in progress kept apart). After each transfer: the primitives (type, state, vertices bit for bit, texture and mip texels with
their ids, marks), the whole local memory, the registers, FINISH and the generation, the transfer's bytes; at the end the
PCRTC's picture.

Result, 2026-12-10: 6 seeds, 30,211 transfers, 22,669 primitives (13,584 textures, 678 mip levels): the same. With
`RAC2_GS_CHECK=1` and `=2` (the fast loops against the per-pixel ones, in both replicas): the same, no difference reported. The
test catches a fault: three made on purpose in a copy of the module, each one found (a vertex 1/16 pixel off: 6,877
differences; one T4HH texel read: 1, the transfer; the depth test's GEQUAL as GREATER: 1,692).

With `packed_tris` (2026-12-10 evening): the streams add a VU program's triangle tags (PACKED ST, RGBAQ, XYZF2: lists and strips,
the no-kick bit), the batched run feeds a scene on PATH1 or PATH3. 6 seeds: 29,969 transfers (1,788 on PATH1 with the tags made
at once), 26,191 primitives: the same; with `RAC2_PACKED_TRIS=0` and `=2` too. A fault in `packed_tris` alone (a vertex's fog bit)
is found (69 differences).

**The VIF1 chain** (2026-12-10 evening). `Gs::vif1_chain(tag, end)`, `capture_chain` and `vif1_chain(capture)` (the walk on another
thread), `vif1_packet`, `vif1_packet_split`, `set_gif_out`: rac2's walk (the 8 tag ids, CALL / RET, the END bound, the tag's codes
at 8 and 12 then its data, DIRECT on PATH2, the VU1's kicks on PATH1) without its substitutes. The VU1's codes go to the game's
`rac::gs::Vif1` (data bytes, the command, its kicks with the program's start); EE memory to `Hooks::ee`; the skips to
`Hooks::chain_skip` (pure: the capture asks it too), the game's per-tag marks to `chain_tag`, its ranges' end to `chain_end`.
`RAC_ENV`: `VIF_TRACE`, `VU1_TRACE`. Open for G4: rac2's substitutes either move in as a generic "walk this range from another
buffer first, then put the state back" or rac2 keeps a walker of its own over the module's pieces; rac2's skip ranges' program
starts kick through `gif()` without the program's start (`vu_start_` stale), the module's `Vif1::Kick` gives it: rac2 decides
whether that difference matters when it attaches.

G2a for the walk: a fake VU1 for both sides (`tests/gs/fake_vu1.h`: UNPACK into its memory, MSCAL / MSCNT kick what was
unpacked, MPG / STROW / STMASK take their data), chains made at random in a 4 MB EE memory: CNT, NEXT, REF, REFS, CALL to a sub
chain and RET, END, REFE, or an `end` bound; codes at 8 and 12 (MARK, DIRECT over the tag's data), streams of DIRECT, UNPACK +
MSCAL, UNPACK ending on the data's last quadword, MSCNT, MARK / FLUSH, STMASK, STROW, MPG; skipped tags; half the walks through a
capture. 6 seeds: 900 chains, 4,003 tags (161 skipped), with the rest 30,869 transfers and 33,698 primitives: the same, the VU1
memory too. Three faults made on purpose found: a CALL's return address (371 differences), a code whose data ends at the
stream's end dropped (5), a skip lost (7; found once the streams had a piece ending there: the first run missed it).

## 9. G2b: the GPU core against rac2's (2026-12-10)

The reference is rac2's own: its GPU core (`src/render/gs/gs_core.cpp`) on its Vulkan device (`vk_gs_device.cpp`), headless,
wired as `rc_gpu.cpp`'s one-thread path (primitives to `draw`, uploads to `upload` / `upload_bytes`, local -> host transfers to
`store`, `sync_all` at a scene's end). gs_raster is not the reference: the GPU rasterises, filters and blends differently, and the
test counts those scenes for information only (279 of 300).

`tests/gs/run_g2b.sh <rac2 checkout> <commit> [scenes] [seeds]` builds from a git archive of rac2 (never its checkout), everything on
volk, one `VkDevice` shared by both sides (rac2's headless features plus synchronization2). G2a's streams (`g2_streams.h`) feed every
side; after every transfer the local -> host bytes are compared, and at a scene's end the 4 MiB local memory; then the reference runs
again from the start and must repeat itself. `G2B_EACH=1` also compares the memory after every transfer and prints the first
transfer's primitives that differ.

**Stage 1: rac2's core on the facade.** `tests/gs/rac2_facade_device.cpp` is rac2's `GsDevice` over `rac::gpu::Device`, call for
call (the mapping heads the file); `src/rac/gs_gpu/facade_shaders.py` moves rac2's shaders to the facade's bindings and changes nothing
else (the frame at 9, the target's pixel at set 1 binding 0, the CLUT from the push constants to the inline data at 10). The core is
rac2's, unchanged. Two facade changes came of it (docs/gpu-device.md): a one-layer texture as the frame with its own sampler, and
`PipeKey::alpha_op` (found here: rac2 adds the alpha whatever the colour's operation).

Result at 9883cd7, 150 scenes x 2 seeds (300 scenes, 495 transfers, 45 with reads), compared after every transfer: **the same** on
RADV (890M), llvmpipe and NVIDIA (4070 Ti); the reference repeats itself. On RADV also at `RAC2_SCALE=2` and `3` (the adapter's
rows scaled through the copy) and without local read (`RAC2_NO_LOCAL_READ=1`: the core's fallback for reading the target, which a
device without it takes), and at scale 2 without local read: the same each time. Not covered: ties, the MRP, `draw_indexed` /
`draw_instanced` (the core's GS draws none), presenting. Faults planted in the adapter are caught: the alpha write
dropped (26 of 40 scenes differ), the scissor moved a pixel (86 of 100), the CLUT not bound (78 of 100).

One difference of order, not of picture: rac2 records `upload_texture` into a command buffer run before the slot's, the facade in
order (the rendering ended, the texture uploaded, the rendering begun again, loaded). The core never re-uploads a texture a draw of
the same slot already used, so the picture is the same; the cost (a rendering split per upload) is the facade's to remove later, if
G3 measures it.

**Stage 2 (next): the engine's core.** G1c moves the core into its own opt-in module on the facade (the MRP's branches behind hooks);
the same harness then runs it against stage 1's reference, Vulkan here and Metal on CI.


## 10. G1c: the hook table (read at 9883cd7, before carving)

What rac2's `gs_core.cpp` (4,430 lines) reaches outside the GS, by function; the linker's list (the symbols
`tests/gs/rac2_core_stubs.cpp` answers for G2b) and the `mrp::` names in the source agree. Each becomes a hook, or moves out whole,
and the null hook answers what the stub answers (G2a's streams never reach these branches, so a wrong default would pass unseen):

| What | Where in the core | In the engine | Null answer |
|---|---|---|---|
| ties: `mrp::TieDraw`, `TieTemplate`, `TiePlan`, `TieGroup`, `TieStrip`, `TieVertex`, `tie_col`, `moby_native_cpu`, `MobyNativeChunk` / `Skin`, `tie_triangles` | `tie_record`, `tie_base`, `tie_plan_ref`, `tie_check`, `tie_inst_place`, `tie_indexed`, `tie_inst`, `draw_tie_cpu`, `add_units_indexed`, `inst_words`, `record_indexed`; 6 dispatch points in `draw_inner` | out whole, behind one hook (the core keeps the dispatch); gated on `caps().tie`, which the facade's device leaves false | no ties: the primitive drawn as the GS's |
| tfrags: `mrp::TfragDraw`, `tfrag_triangles`, `tfrag_mode` | `draw_tfrag_cpu`; 1 in `draw_inner` | out whole, one hook | mode 0 (none) |
| the MRP's targets and AO: `mrp::g_view_tan_x` / `_y` | `mrp_target`, `mrp_ao`, `mrp_source`, `mrp_full`, `present_view`, `mrp_unshare`; `vsync` (76 lines), `begin_slot` (15), `store` (4), `apply_pending`, `draw_split` | behind `Hooks::mrp_*` (G4 brings them back) | off: the GS's own targets |
| textures exported: `mrp::texture_asset`, `image_hash`, `texture_assets_start` / `_ready`, `world_group_texture`, `world_assets_start`, `world_native_on` | `mip_atlas`, `init`; 3 in `draw_inner` | hooks | none started, none ready, null |
| 2D chains: `mrp::chain_2d_mode` | the class (`mrp_2d`) | hook | 0 |
| moby draw mode: `mrp::moby_draw_mode` | `init` | hook | rac2's default |
| VU1 programs: `vu1::program_hash` | 4 in `draw_inner` (which program drew the primitive) | `rac::gs::Hooks` (the replica's VU1 side) | 0 |
| profiler zones, `prof::vsyncs_total`, `gpu_unavailable`, `gpu_time`; `stall::submit`, `stall::Wait` | throughout | `rac::profiler` where it has the call, else a hook | nothing recorded |
| `platform::data_dir` | the tie template cache | `rac::platform` | (ties only) |
| `gs::g_race_check` | `race_rows`, `race_tex`, `download`, `draw_inner` | already `rac::gs::Hooks` (G1a) | none |
| `RAC2_*` variables (45 `getenv`s, most the MRP's) | throughout | the game's prefix (DESIGN.md section 6), as the replica's | |

The carve, in steps each compared with G2b's reference after every transfer:
1. rac2's `gs_core.{h,cpp}`, `gs_device.h` and `gs_renderer.h` brought in verbatim (include paths and namespaces only), its GsDevice
   the adapter (`rac2_facade_device.cpp`, moved in); built only by the harness, against the archive's MRP headers, as a third side.
2. The ties and tfrags out whole (the rows above), then the MRP's branches behind hooks, function by function.
3. The profiler, the environment, `data_dir`; the module then builds on its own (opt-in, separate from the replica so devkitPPC
   and the Wii U take none of the facade), and joins CMake and the identity checks.
4. Folding the core onto `rac::gpu::Device` without the GsDevice seam is a later step of its own.

### 10.1 Steps 1 and 2 done (2026-12-10)

`src/rac/gs_gpu/` now holds rac2's core in `rac::gs_gpu`, compiled against the engine's replica (`rac::gs`) alone:
- `gs_hooks.h` / `.cpp`: the table above as `rac::gs_gpu::Hooks` (`set_hooks`; the null hooks the stubs' answers). rac2's
  `Primitive` marks (`moby`, `wide`, `sub`, `fx`, `fx_id`) come from `Hooks::marks(p)` over the replica's generic `marks`.
- `RAC_GS_GPU_MRP` (0 by default): the ties' and tfrags' paths and the MRP's full textures stay in the source, compiled out. With
  it off, types 9 and 10 are not drawn and the core is rac2's pure GS. The helpers only those paths call are `[[maybe_unused]]`.
- `gs_renderer.h` carries its own `Backend` (rac2's `gs_backend.h` on `rac::gs` types); `create_*` factories are gone except
  `create_gs_core(device)`.
- SSE2 paths (`copy_wc`, `col_alpha_range`, `_mm_sfence`) under `RAC_GS_GPU_SSE2`, scalar otherwise (the same results).
- `gs_facade_device.{h,cpp}`: the GsDevice on `rac::gpu::Device` (stage 1's adapter, moved in). The test builds the same source for
  rac2's own GsDevice (`tests/gs/rac2_facade_device.cpp`, `RAC_GS_GPU_DEVICE_NS`), so stage 1 and the engine share one adapter.

G2b now has a fourth side, `engine`: the engine's replica feeding the engine's core on its own facade device (the same VkDevice),
compared with the reference after every transfer's reads and at every scene's end (with `G2B_EACH=1`, every transfer's memory).

Result on the 890M (RADV), 150 scenes × 2 seeds, `G2B_EACH=1`: "the engine's core on the facade against it: the same" (and rac2's
core on the facade still the same). Negative control: the engine's core dropping every fifth sprite makes 24 of 40 scenes differ,
the other sides unchanged.

### 10.2 Step 3: the module in CMake (2026-12-10)

`gs_gpu` is an engine module (`src/rac/gs_gpu/CMakeLists.txt`), opt-in like `gs` and needing it: a game names `gs;gs_gpu`;
nothing else changes for a game that does not (rac3's default list is unchanged). It needs no Vulkan or Metal header: the device
comes in as `rac::gpu::Device`. Its 62 `getenv`s take the game's prefix (`RAC_ENV`), so rac2's names stay `RAC2_*`. Compiled
with rac2's description and the build test's flags (`-Wall -Wextra -Wpedantic`) without a warning. The profiler's zones
(`RAC2_PROF_ZONE`) are empty for now; they map onto `rac::profiler` when a game draws through the module.

### 10.3 G2b stage 2 in CI

`.github/workflows/gpu.yml`'s Vulkan job fetches rac2's public repository at 9883cd7 and runs G2b on llvmpipe (60 scenes): the
reference twice, rac2's core and the engine's core on the facade, all the same (run 48656405435). Metal is not covered yet: the
GS shaders need a Metal translation (SPIR-V to MSL) and a reference on the same machine (rac2 has none on macOS); until then the
facade's Metal self-test (checks 1 to 15) is what stands for it.

## 11. G3, step 1: rac2's real GS input replayed (2026-12-10)

Before rac2 itself draws through the module (step 2), its replica's real input from the tours is replayed into both sides:
- `tests/gs/g3_capture.patch` (for a `git archive` of rac2 9883cd7 in a scratch directory, never rac2's checkouts): rac2's
  replica writes what it is given between vsync `RAC2_G3_FROM` and `+ RAC2_G3_VSYNCS` to `RAC2_G3_CAPTURE` (zstd): the memory and
  registers at the start, every `gif` call (its quadwords, VU kick, start, path), every local -> host read, every vsync. The run:
  `rac2-boot` with the software replica (`RAC2_GPU_GS=0 RAC2_RENDERER=replica`), the tours' scripted pad, `RAC2_VCLOCK=1`,
  `RAC2_WARP=<level>`.
- `g2b <facade shaders> --replay <capture>...` (the G2b binary, `tests/gs/run_g2b.sh` builds it): rac2's replica and core on
  rac2's Vulkan device against the engine's replica and core on the facade device, the same VkDevice; the memory compared at
  every vsync, every read compared.

Vsyncs 3600 to 3720 of levels 1, 2, 7, 11 and 22 (1.5 M gif calls, 188 M quadwords in all): the same on the 890M, every
frame; levels 1 and 7 also on the 4070 Ti. None of these windows reads the GS's memory back (0 reads).
Negative control: the engine's core dropping every fifth sprite makes all 120 frames differ. Not covered by this step: the
picture (present), which step 2 compares through the tours' pictures.

## 12. G3, step 2: rac2 playing, the engine's GS beside it and in its place (2026-12-11)

The capture's seam, live: `tests/gs/g3_live.patch` (again for a scratch `git archive` of rac2 9883cd7, never its checkouts) hands
what step 1 recorded -- `gs_global()`'s gif calls, its local -> host reads, each vsync with the memory and registers -- to
`tests/gs/g3_live.cpp`, which `tests/gs/g3_live.sh` builds with the engine's replica, core and Vulkan device (rac2 links the
Vulkan loader itself: the engine's device through a no-op `volk.h`); the patch's CMake option `G3_LIVE_OBJECTS` links them into
`rac2-boot` and `rac2-native`. The engine's side lives in `tests/gs/g3_engine.h`, shared with G2b and `--replay`. Run with
`RAC2_RENDERER=replica` (the engine's core has no MRP) and `RAC2_GS_THREAD=0` (the replica on the vsync's thread). A game that
puts the engine's GS behind a GPU backend sets its replica's `set_batch_runs` as rac2 does: the pictures depend on it.

**A/B (headless `rac2-boot`, `RAC2_GPU_GS=1`):** rac2's GS on its device and the engine's on a second one, both pictures dumped at
every vsync (`RAC2_DUMP_PICTURE`, `G3E_DUMP_PICTURE`: the engine's core reads the `G3E_` prefix here), compared by
`tests/gs/g3_pictures.py`. Vsyncs 3600 to 3720 of levels 1, 2, 7, 11 and 22 on the 890M, the tours' scripted pad and
`RAC2_VCLOCK=1`: the gif calls are as many as step 1's captures had (level 7: 187,399; level 1: 345,335), and 595 of the 600
pictures are rac2's to the byte; the other five are each window's first picture: the engine starts from rac2's replica's
memory, which on the GPU's GS lacks the frames the GPU drew, and the first picture shows such a frame (from the second on the
engine shows its own).
The first run had a sixth: level 2, vsync 3608, 5 pixels within 1. rac2's `rc_gpu.cpp` sets its replica's `set_batch_runs(true)`
with a GPU backend (consecutive triangles of one state as one primitive), the engine's side did not: the same triangles drawn
in other batches round a blended effect differently. `g3_live.cpp` now batches as rac2 does (`G3_LIVE_RUNS=0` not), and the
picture is rac2's. (rac2's VU program hashes and HUD squeeze are handed to the engine's core too, `Rac2Hooks`: they changed
nothing here.)
Negative control: `G3_LIVE_DROP=5` (every fifth gif call not given to the engine) makes no picture match.

**In its place (`rac2-native`, `G3_LIVE_SHOW=1`):** the engine's GS made on the window renderer's own device (rac2's
`create_vulkan_gs` hands its `VkContext`), and rac2's window shows the engine's picture (`G3Show`, a `GsRenderer` that keeps rac2's
core for the replica's memory and answers `picture()` from the engine's). `G3_LIVE_FROM=0`, a large `G3_LIVE_VSYNCS`: the game
played through the module.

## 13. G4, step 1: rac2's primitive marks given to the engine's replica, MRP on (2026-12-11)

What rac2 hands its core besides the GIF data, read in its `rc_gpu.cpp` at 9883cd7 (G4's inventory):
- **the marks** on each kicked primitive (`moby`, `wide`, `sub`, `fx`, `fx_id`): its replica's state when the data is read -- the
  moby program's kicks, the substituted chains' ranges, the effects' ranges (`kFx`), the HUD side (`kHud`);
- **the rules** its replica keeps in `sink_prim`: with the MRP's sky open (`sky_mark`) the EE's triangles are its state, not drawn;
- **primitives it draws itself**, from records of its GS stage, not from GIF data: the sky (`kSky`, clip-space triangles), the 2D
  calls' quads (`kD2`, `chain_2d_quad`), the particles (`kParticles`), the ties and mobys (`kTie`, `kMobyPtr`, `kMobyBatch`: type 9),
  the tfrags (`kTfrag`: type 10). rac2's MRP 2D (`chain_2d_mode` 1) reads the GIF data with its own reader, which makes the same
  primitives as the replica's from the same data (below).

Step 1 gives the engine's replica the first two through `Hooks::kick`: `tests/gs/g3_live.cpp`'s kick takes rac2's replica's marks
at that point of the same data (`g3_live_rac2_marks`, the patch's) and drops the EE's triangles while the sky is open; the core
reads them back through `gs_gpu::Hooks::marks` (`Rac2Hooks`: moby 1, wide 2, sub << 2, fx << 8, fx_id << 32). `G3_LIVE_MARKS=1`
fingerprints every primitive of both replicas (kind, state, marks, vertices) and compares them per vsync; rac2's own primitives
(the third item: its GS stage's records, flagged by the patch) are counted, not compared, until step 2 gives them to the engine.
`G3_LIVE_NO_CORE=1` runs the replicas alone.

`RAC2_RENDERER=mrp` with `RAC2_GS_THREAD=0` (so rac2's record paths off: its ties, mobys and tfrags through VU1, step 2a below), levels 7, 2 and 11, vsyncs 3600 to 3660, runs off on both sides (`RAC2_GS_RUNS=0`, `G3_LIVE_RUNS=0`): every
vsync after the window's first the same -- 1,920,745, 5,146,982 and 1,987,921 primitives, 9,822, 32,272 and 16,382 of them
marked; rac2's own 1,260, 1,252, 1,500. Negative control, the marks withheld (`G3_LIVE_NO_MARKS=1`): no vsync the same. With runs
on, the 2D calls' quads join the runs of the GIF data's quads in rac2's replica (the same state): those runs differ until step 2.
Next (step 2): the records -- the sky, the 2D calls, the particles, the ties, mobys and tfrags -- to the engine's side, through
the module's types (rac2 aliases them).

**Step 2a (the primitives rac2 makes itself, types 0-6).** The module's replica takes a game's own primitive where a kick's would
go: `Gs::emit(p, runs)` (rac2's `emit_2d`: into the open run if it draws as the run does; `runs` false, its sky's: the run closed,
then straight to the sink). The patch hands each such primitive of rac2's (its 2D calls' quads, its particles, its sky's
clip-space triangles) to `g3_live_emit` as plain fields; the engine's side rebuilds it -- rac2's state, vertices and marks, its
textures the engine's own decodes of the same memory (`texture_at_kick`) -- and emits it. The comparison now covers them.
`RAC2_RENDERER=mrp`, runs on, levels 7, 2 and 11, 60 vsyncs: every vsync after the first the same (103,740, 325,066 and 114,897
primitives; 1,260, 1,252 and 1,500 of them rac2's own). Negative control, `G3_LIVE_NO_EMIT=1`: no vsync the same.

With `RAC2_GS_THREAD=0` rac2's MRP records are off (its `gpu_install` sets the record sinks only with the GS stage's thread), so
the ties, mobys and tfrags go through VU1 and the GIF data. With the thread on (`RAC2_GS_THREAD=1 RAC2_DRAW_THREAD=0`; the patch's
vsync seam then sits in the GS stage's `kVsync`, the replica's thread) level 7's 30 vsyncs: 29 the same, with 13,434 primitives of
types 9 and 10 (a tie, moby or tfrag record's group) rac2 has that the engine is not given yet. Those carry rac2's records
(`mrp::TieDraw`, `TfragDraw`): step 2b moves the records' types into the module first (rac2 aliases them), then hands them over.

**The core with the MRP on, a compile probe (for G4.3).** `gs_core.cpp` with `RAC_GS_GPU_MRP=1`, the module's headers only: 183
errors, of four kinds. (1) The carved core still reads rac2's primitive fields: `p.tie` (66), `p.tie_n` (24), `p.tie_group` (9),
`p.tfrag` (5) -- the module's are `record`, `group`, `n`, `b0` -- and the marks' `moby`, `wide`, `sub`, `fx`, `fx_id` (4 each),
which `Hooks::marks` already unpacks. (2) rac2's MRP types by name in `rac::gs_gpu::mrp`: `TieDraw`, `TieTemplate`, `TieGroup`,
`TiePlan`, `TieStrip`, `TieVertex`, `TfragDraw`, `TfragGroup`, `MobyNativeChunk`, `MobyNativeSkin`, `Texture`. (3) rac2's MRP
functions there: `tie_triangles`, `tfrag_triangles`, `tie_col`, `moby_native_cpu`, `world_group_texture`, `texture_asset`,
`image_hash`. (4) `formats::Texture` (rac2's exported texture's class). The types stay rac2's (section 10: the ties and tfrags go
out whole, behind one hook); so G4.3's step is the core's reads moved to the module's fields (`record` cast once per primitive,
the marks through the hook) and a game header that brings rac2's names into `rac::gs_gpu::mrp` for an MRP build -- not the
records' types moved into the module.

**Step 2b (the records' primitives, types 9 and 10).** The patch hands rac2's tie, moby and tfrag groups (`tie_draw`,
`tie_draw_batch`, `tfrag_draw`, right before their sink) to the engine's replica the same way, the record opaque in
`Primitive::record` (not owned: the harness does not keep it past the sink) with `group`, `n`, `b0`. Their fingerprint, having no
vertices, adds `g3_live_record_sum` (the patch's: group, instances, first instance, and per instance its record -- a tie's serial,
template, rows, morph factor and fog; a tfrag's serial and record). `RAC2_RENDERER=mrp RAC2_GS_THREAD=1 RAC2_DRAW_THREAD=0`, runs
on, 60 vsyncs: levels 7, 2 and 11 every vsync after the first the same (47,716, 136,700 and 62,858 primitives; 33,024, 106,753
and 32,386 of them rac2's own), none left out. Step 2a's three levels also hold with the thread on (30 vsyncs: 29 the same each).
Negative control, `G3_LIVE_DROP_RECORD=50`: no vsync the same. So every primitive rac2's MRP draws now reaches the engine's sink,
in order, with its marks and records; G4.3 is the core drawing them.

**G4.3a: the core compiles with the MRP on.** The core's MRP code reads the module's fields: a type 9 primitive's tie or moby
record and a type 10's tfrag record through `tie_of(p)` / `tfrag_of(p)` (`Primitive::record`, cast once), `group`, `n`, `b0` for
rac2's `tie_group`, `tie_n`, `tie_b0` (a batch's instance drawn alone holds the batch's record, `tie_one`), the marks carried as
`marks` into the triangles it makes. With `RAC_GS_GPU_MRP=1`, `gs_hooks.h` includes the game's `<rac_gs_gpu_mrp.h>` (and leaves
out its own forward declarations); rac2's, `tests/gs/g4/rac_gs_gpu_mrp.h`, brings rac2's records' types and functions in as
`rac::gs_gpu::mrp::` and `formats::` (the vertex-filling ones through the module's vertex, the same layout, static_asserted).
`gs_core.cpp` then compiles against rac2's headers with `-Wall -Wextra -Werror`, needing six functions of rac2's runtime
(`tie_triangles`, `tfrag_triangles`, `tie_col`, `moby_native_cpu`, `world_group_texture`, `texture_asset`). Built without it, the
default, the module's objects are byte-identical to before (gs_replica, gs_core, gs_hooks, gs_facade_device, gpu_vk_device).

**G4.3b: the engine's core draws the MRP.** `G3_MRP_RAC2=<rac2 tree> tests/gs/g3_live.sh` builds the module with the MRP on (and
first checks that the module's `GsDevice` is rac2's declaration but for its namespace, or builds nothing); `G3_LIVE_MRP=1` then
makes the engine's core on a device of rac2's own (`VkGsDevice`, from the patch, on the engine's Vulkan device), the harness's
hooks answering with rac2's MRP (`chain_2d_mode`, `moby_draw_mode`, the assets, `world_native_on`, the view's tangents). A tfrag
record is owned by the engine's primitive as by rac2's. The engine's core counts its ids (`core_id_`, the templates' caches)
from its own counter's address, so rac2's core and it never take each other's template places. Both cores log the MRP frame,
ties and tfrags on the GPU. Level 7 from vsync 3600, `RAC2_RENDERER=mrp G3E_RENDERER=mrp`, GS thread on: of 59 pictures (the
window's first left out) 25 the same and 34 within a few dozen pixels (scattered 2x2 / 3x3 spots on edges and shading); rac2
against itself run to run: the same. Negative control (`G3E_RENDERER` unset: the engine's core without the MRP): no picture
the same.

**G4.3c: the registers rac2's records write.** The fingerprint now covers each primitive's whole drawing state (DrawState's 17
words, `vu_start`, the mips' levels and TEX0s, `g3_state`); with it no vsync was the same: rac2's replica writes registers
outside its GIF data -- a tie or tfrag record's A+D writes and PRIM, a hand-off's -- that the engine's never saw, so a later GIF
primitive that leaves one unset (CLAMP after a tfrag group, TEX0 on an untextured sprite) carried another state. The patch now
hands each such write (`write_reg` while not reading GIF data) to the engine's replica (`g3_live_reg`; `G3_LIVE_NO_REGS=1` the
control). Then every vsync after the first the same, whole state included. Pictures, 60 vsyncs from 3600: levels 2 and 11 58 of
60 the same (the window's first two); level 7 still 25 (its differences tfrag-bound: with `RAC2_MRP_TFRAG=0` 19 of 20 the same).
Level 7's differences are the engine's core's warm-up, not a fault: a window from vsync 3300 for 360 has every picture after the
133rd the same (225 in a row, 3434 to 3660 -- the 60 from 3600 that differed in a window starting there included); rac2's core
had drawn the level since its start (its templates' buffer, filled every 120 vsyncs, `kTieTplEvery`, the likeliest). So with the
MRP on, records and all, the engine's core draws rac2's pictures: levels 2 and 11 from their third picture, level 7 once warm.
G4.3 closed; G4.4 is the MRP in the facade (its device's `init_mrp`), so a game's build needs no device of rac2's.

**G4.4a: the MRP's frame on the facade device (2026-12-11).** `gs_facade_device.cpp` draws the MRP's frame over
`rac::gpu::Device`: `init_mrp` (with `mrp_gs.vert` and `mrp_gsz.vert` among the shader blobs, ids `kMrpGs` / `kMrpGsz`;
`facade_shaders.py` and `run_g2b.sh` carry them), MrpTarget / MrpDepth images (the facade's Target and Depth), the two vertex
shaders by `kGsPipeMrp` / `kGsPipeMrpZ`, `clear_target`, `copy_image`, `blit_image`, `sample` / `sampled` (tracked per image: its
last use a `sample()`), `present_begin` / `present_end`, and `cell_vertex` (rac2's shaders have the 2D's glyph cells). Not yet:
the ties' and tfrags' GPU paths, the ambient occlusion, instanced draws, `present_view`. G2b: the same.

Checked live (`G3_LIVE_SHADERS` with the two shaders, `G3_LIVE_MRP` unset), both sides configured alike: `RAC2_`/`G3E_` each of
`MRP_SIMPLE_FRAG=0 MRP_TIE_GPU=0 MRP_TIE_INST=0 MRP_TIE_INDEXED=0 MRP_TFRAG_GPU=0 AO=0 RENDERER=mrp`, rac2 `GS_THREAD=1
DRAW_THREAD=0`. Levels 2 (from 3400, 260 vsyncs) and 11 (3400, 260) every picture the same after the warm-up (2 and about 105);
level 7 (3300, 360) the same as the core on rac2's device (`G3_LIVE_MRP=1`, the control): 290 of 360 each, all after the warm-up.

Two findings on the way:
- **rac2's MRP reads an unbound input attachment.** A DATE (destination alpha test) on an MrpTarget is a fetch draw (`gs_fetch.frag`
  reads the target's pixel), but rac2's MrpTarget images have no input attachment unless `RAC2_VK_MRP_INPUT_ATT=1`: the shadow
  under Ratchet on level 7 came out lighter than the GS draws it. The facade reads the real pixel; the reference runs need
  `RAC2_VK_MRP_INPUT_ATT=1` (rac2's own bug, for its owner).
- **The draw bisection.** `G3_LIVE_PROXY_VS=<v>` puts the device behind a proxy logging vsync v's draws (key, push constants, count)
  to `G3_LIVE_PROXY_LOG`; `G3_LIVE_PROXY_N=<n>` drops those after the n-th. The facade's and rac2's logs parted at draw 887 of
  vsync 149: the 2D's glyph-cell filter bits, the facade then without `cell_vertex` (a ±2 on the sun's glow).

**G4.4b: the ties' vertices on the GPU, on the facade (2026-12-11).** `tie.vert`, `mrp_tie.vert` and `mrp_tie_inst.vert` among the
facade's shaders (ids `kTie`, `kMrpTie`, `kMrpTieInst`; `facade_shaders.py` moves `tie_main.glsl`'s templates and instances from
rac2's set 2 bindings 1 and 2 to the facade's storage buffers 0 and 1); vertex layouts 2 (a ref, two words) and 3 (instanced: a
word a vertex, a word an instance, the facade's stream 1); `set_tie_buffers` kept per slot, `use_tie` as rac2's; `draw_instanced`.
The check's vertices (`MRP_TIE_VERIFY`, three words) are not here: `caps().tie` stays off with it.

Checked live as G4.4a, with the ties on the GPU on both sides, indexed and instanced (`RAC2_`/`G3E_` `MRP_SIMPLE_FRAG=0
MRP_TFRAG_GPU=0 AO=0`): levels 7 (3300, 260), 2 and 11 (3400, 260) every picture the same after the warm-up. Vsync 149 of level 7
through the proxy: 397 instanced and 329 indexed tie draws, 296 others.

**G4.4c: the tfrags' vertices on the GPU, on the facade (2026-12-11).** rac2's `VkTfrag` on `rac::gpu::Device`, in a module
built with the MRP (it reads rac2's `TfragDraw`, as the core does): each slot's records (host memory) and triangles' vertices (a
vertex buffer `mrp_tfrag.comp` writes), `fit` word for word, the shader as rac2's (its bindings already the facade's storage 0
and 1; id `kTfragComp`). rac2 runs the records' dispatch in a command buffer submitted before the slot's; the facade had one
stream, so `rac::gpu::Device` gains a **slot prologue** (`Caps::prologue`, `begin_prologue` / `end_prologue`: recorded any time,
run before the rest of the slot; Vulkan: a second command buffer of the slot's pool, submitted first). `MRP_TFRAG_GPU=0` off as
rac2's; `MRP_TFRAG_GPU_SKIP=1` (testing) skips the dispatch; `MRP_TFRAG_GPU_VERIFY=1` (testing) compares every group's
vertices with the CPU's, as VkTfrag does.

Found on the way: the facade pushed T8 textures' CLUTs (`caps().palette`), rac2's device does not on Vulkan's desktop drivers (256
bytes of push constants), and in the MRP's frame the CLUT path has no mips: the world's far texels alias (level 2's light beams
came out noisy). The facade now leaves the CLUT off as rac2 does (`FACADE_PALETTE=1`: on). G2b: the same.

Checked live with every GPU path on both sides except AO and the simple fragment shader (`RAC2_`/`G3E_` `MRP_SIMPLE_FRAG=0 AO=0`):
levels 7 (3300, 260), 2 and 11 (3400, 260) every picture the same after the warm-up (about 116, 96 and 115 vsyncs; the core on
rac2's own device warms up as long). `G3E_MRP_TFRAG_GPU_SKIP=1`: no picture the same after the warm-up. `G3E_MRP_TFRAG_GPU_VERIFY=1`
on level 2: 298,926 vertices checked, none different.

**G4.4e: the simple fragment shader; rac2's default MRP but its AO (2026-12-11).** `gs_simple.frag` and `gs_simple_early.frag`
(`kSimple`, `kSimpleEarly`) among the facade's shaders give `caps().simple`. Live with rac2's defaults on both sides but the
ambient occlusion (`RAC2_`/`G3E_` `AO=0`), ties, tfrags, instancing and the simple shader all on the GPU: levels 7, 2 and 11 every
picture the same after the warm-up; vsync 180 of level 7: 721 of 765 draws through the simple shader. A refused slot prologue
(tfrags pending, no dispatch) is now said once in the log.

Other games' objects: no game's description builds `gpu_vk_device.cpp` (`RAC_KNOB_VK_GPU_DEVICE` unset), the `gs_gpu` module or
anything including `rac/facade/gpu_device.h` (rac1's, rac3's and Deadlocked's builds checked; Metal's device only), so G4.4's
changes to the facade's API (`Caps::prologue`, the prologue's two virtuals) move no game's bytes.

**`present_view` in the facade (2026-12-11).** Caps::present_view on (`FACADE_PRESENT_VIEW=0`: off): the MRP's target published
as the picture itself, no copy, as on rac2's device (the facade's `picture()` of a Target is its image and view; the window samples
its top rows, `GpuPicture::v1`). Live, facade against rac2's device: levels 7, 2, 11 give 144, 173, 216 pictures the same, as with
it off (216 on level 11 both ways); level 7 with the AO on, 143.

**G4.4d, the ambient occlusion in the facade (2026-12-11).** `gs_facade_device.cpp`'s `ambient_occlusion` is rac2's
`VkGsDevice::ambient_occlusion` pass for pass on `rac::gpu::Device`'s calls (shader ids 14 to 17: `mrp_ao.vert`,
`mrp_mxao_pyr.frag`, `mrp_mxao.frag`, `mrp_ao_blur.frag`; `facade_shaders.py` moves the depth to binding 9 and the source to 11),
its images a set per size freed `kGsSlots + 1` slot starts after their last use, as rac2's. The facade's API grew what it needs,
generic and one to one on Metal: the `ImageKind`s `ColorF16`, `ColorR8`, `ColorRG16F` (drawn into at mip 0, sampled with their
mips), a pipeline's formats taken from its rendering (a colour's format, a rendering without depth; Metal already did so),
`Bindings::frame1` (binding 11), `make_mips` and `Caps::color_formats` (Vulkan's; Metal's device refuses the new kinds for now,
so a GS on it has no AO). The live A/B with the AO on, the facade against rac2's device: levels 7, 2 and 11 give 143, 165 and 146
pictures the same, the counts and frames of the layer-1 run (rac2's device on both sides). MXAO 1/2 (`AO=2`), level 7: 141, as
the layer-1 run; both have one pair of frames apart (up to 27,000 pixels, by up to 13) at a vsync that moves from run to run,
on rac2's device too: the harness's, open. The validation layer on the facade's AO runs: rac2 9883cd7's own push-range error
(fixed in rac2 since) and two buffers left at the harness's exit, none of the facade's.

## 14. G3's time A/B: the engine's GS against rac2's, the same input (2026-12-11)

`g2b <shaders> --replay <capture>` (section 11) now times each side: its replica and core on the same gif calls, reads and vsyncs, on
the same device, the CPU's work and each vsync's `sync_all` (the GPU's wait); `G2B_ENGINE_FIRST=1` runs the engine's side first
each time (the order's bias), `G2B_SPLIT=1` splits the core's share (its draws, transfers and `sync_all`) from the replica's.
The captures of section 11 (levels 1, 2, 7, 11, 22; 120 vsyncs each, MRP off), the 890M:

| Level | rac2's first | the engine's first | the core's share, rac2 / engine (`G2B_SPLIT`) |
|---|---|---|---|
| 1 | 1.050x | 1.052x | 2,446 / 2,660 ms; the replicas 1,831 / 1,781 ms |
| 2 | 1.026x | 1.047x | 3,178 / 3,299 ms; the replicas 2,491 / 2,510 ms |
| 7 | 1.006x | 1.032x | |
| 11 | 1.002x | 1.006x | |
| 22 | 0.997x | 1.014x | 3,649 / 3,671 ms; the replicas 2,102 / 2,095 ms |

(the engine's time over rac2's, in all). The replicas cost the same. The core's code is rac2's, so what is left, up to 9 % of
the core's time on the upload-heavy levels 1 and 2, is the device: the facade's against rac2's `VkGsDevice`. Layer 1 of G6
(docs/gs-g6.md) keeps rac2's device, so this is layer 2's to remove (before the facade becomes rac2's default). Step 4's gate
for layer 1 is rac2's own build against build, with its profiler; this replay is the engine-side check that the module itself
costs nothing.

**The device's cost, found and removed (2026-12-11).** `G2B_SPLIT=1` now also splits the core's time by kind (draws, uploads,
stores, `sync_all`), and `G2B_REF_FACADE=1` puts rac2's core on the facade's device too (the cores' time alone). The gap was in
the draws, and most of it in the facade device's `make_image`: a `vkAllocateMemory` for each texture (level 1 makes and frees
about 2,700 in 120 vsyncs; about 60 µs each on the 890M), where rac2's device carves textures from shared blocks. The Vulkan
device (`src/rac/vk/gpu_vk_device.cpp`) now does as rac2's: textures in 32 MB blocks, power-of-two classes from 4 KB to 4 MB, a
freed one kept for the next of its class. With it, three smaller ones: the descriptor sets without inline data kept across
frames until an image or buffer they bind is destroyed (rac2's device keeps a set per image), and the scissor, vertex buffers,
index buffer and the target's input-attachment set bound only when they change. The same five captures, after:

| Level | rac2's first | the engine's first |
|---|---|---|
| 1 | 0.971x | 0.993x |
| 2 | 0.921x | 0.949x |
| 7 | 0.948x | 1.007x |
| 11 | 0.959x | 1.010x |
| 22 | 0.964x | 0.996x |

The engine's side now costs the same as rac2's or less, its draws less on every level. G2b (60 scenes) and the replays are
still the same pictures and memory; the G3 live run on the facade (levels 7 and 2) gives the same counts as before (144, 173).
Under the validation layer the replay's only errors are rac2's own device's (a push-constant range, at pipeline creation;
the same before), none of the facade's.

## 15. A scene of the game's own inside the picture (2026-12-14)

For a game whose 2D, effects or characters are still the GS's while its world is drawn by `rac/scene`. The game puts a marker in the
primitives' order (`gs::Primitive::type` = `kScene`, 100; `group` its id, `st` the state in force) and the core calls it there
(gs_hooks.h): `scene_prepare` outside any rendering, exactly once a marker, then `scene_draw` inside the MRP target's rendering, with its
depth. What is drawn before and after hides it and is hidden by it. Off unless a game sends the marker; the facade's device only.

- The depth: 0.125 / w, so `View::near_z` is `SceneTarget::near_z` and `View::depth` the renderers' own (reversed).
- The viewport is the GS's: around (2048, 2048), half a pixel on as its vertices are. Not the whole target, which has rows no game shows.
- A world no longer sent to the GS no longer feeds the fit of the GS's Z to 1 / w (`mrp_fit_`), by which the mobys' and the EE's 3D find
  their depth: under 64 samples in a frame the last fit stays, which on a level with another projection is wrong (RAC2's level 0: -480
  where the ground's vertices gave -143, and glass came out in front of its frame). The game says it instead: `scene_z`, asked at each marker.

A marker whose `group` has `kLookMark` is no scene: it asks for the sun's shadows and rays there (docs/graphics.md, G4), on any device
that has them.

`tests/gs/run_scene_marker.sh`: a square of WorldRenderer's among the GS's triangles, at the GS's size and at twice that.

## 16. What the caches hold (2026-12-24)

Every cache of the replica and of the core has a bound; none grows with the time played or the levels visited. What may be freed is
free by construction: the replica's images are shared (`std::shared_ptr`), so a primitive keeps the one it sampled whatever the cache
forgets; the core destroys a GPU image only once the last submission that used it has completed (its serial).

| Cache | Bound |
|---|---|
| replica, decodes by content (`tex_content_`), one for each texture wherever it is loaded, and by TEX0 (`tex_snaps_`) | 32 M texels each; the TEX0s themselves 65536 (`RAC_ENV("TEX_SNAPS")`), then the least recently used half forgotten but for a note of what they read and their image's id (`tex_notes_`, 65536, emptied when full) |
| replica, levels stood in for (`absent_`, `set_absent_levels`) | 16 M texels (`RAC_ENV("TEX_ABSENT_PX")`) or 4096 images, then the least recently used half |
| core, textures (`texs_`) | unused for 240 serials: to the pool, or destroyed; past 1 GB of them and the pool (`RAC_ENV("TEX_MB")`) the oldest unused for 8 go too |
| core, the pool of freed textures (`tex_pool_`) | 512 images; one no texture took for 3600 serials destroyed (`RAC_ENV("TEX_POOL_AGE")`) |
| core, pictures (`present_`, `old_pictures_`) | 8 a ring; another size's destroyed when no one holds them and the GPU is done |
| core, ties' templates (`tie_tpl_`, rac2's MRP) | 64 MB, emptied when full (the device idle); `tie_refs_`, a few bytes for each template of the game's, stays |
| core, a slot's staging and vertex buffers | the most one frame needed: kept, not growing |

`RAC_ENV("GPU_STATS")` prints the core's ("memory:"), `RAC_ENV("TEX_STATS")` the replica's. The switches are for testing: a
small value makes the caches forget all the time, and the picture must not change. `tests/gs/run_caches.sh` does that on a headless
device.

**A texture loaded again elsewhere is the same one (2026-12-25).** RC2 loads its textures into a ring of slots: a texture comes back at
another TBP0, its CLUT at another CBP. The content's key had the TEX0 in it, so each place made a decode and a GPU texture of its own, up to
the 32 M texels (Endako, the camera turning for 15 minutes: 5,270 decodes held, 164 MB). The key now has TEX0's formats and sizes, TEXA
and the bytes read, and where each range starts counted from its base: a swizzled address is the base plus an offset that the place does not
change. A TEX0 never seen is still decoded once, its range not known before; the decode is then compared texel for texel with the one held
and dropped if it is the same. An image that several TEX0s have is not named as replaced (`TexImage::prev`) when one of them is loaded with
something else: the core would free a texture still drawn and upload it again. It ages out instead. `RAC_ENV("TEX_CONTENT_AT")=1` (testing):
by address, as before. `run_caches.sh`'s ring: 40 textures over 200 slots, 40 in the core (200 before), the same pictures.

**A limit costs time, never the picture.** When the device refuses a target, a depth buffer, a texture or a slot's buffer, the core gives
back what the GPU is done with and asks again (`make_room`): the other slots' submissions waited for, their discarded images, the pool,
the textures no draw still to come holds. A target, asked for before its primitive's textures, may also have the current slot
submitted and the staging buffers dropped. `rac::gpu`'s Vulkan device returns the texture blocks with nothing in them before it says
no. If that is not enough, it is not tried again until the next vsync, and said once in a thousand times. Targets themselves are never
given up for room: a scale whose targets alone do not fit is still a picture with holes.

A level stood in for has an id made of what it is made from: forgotten and made again it is the same texture to the core. With a count
of its own it was a new one each time, and 240 serials of them filled the device's memory or its descriptors. A TEX0 forgotten and asked
for again needs the same care: by its note its decode is found again by content, with the id it had, and when the memory has changed the
new decode names the one it replaces (`TexImage::prev`), which the core then frees at the next vsync. Without the note, a game that uses
more TEX0s a frame than the replica may hold gave the core a new texture at every lookup, freed only by the sweep (15,000 of them with
`TEX_SNAPS` 64, where 433 are in use).
