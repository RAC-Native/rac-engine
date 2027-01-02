# The GPU device facade (DESIGN.md 12.2): a sketch

Status: **sketch** plus a Vulkan device (section 6), on branch `design/gpu-device` (from `engine-1.0`), 2026-12-10. No game includes it, and no device
implements it. `tests/facade/run.sh <engine>` compiles `src/rac/facade/gpu_device.h` with a recording null device and
checks the calls of a small two-view renderer. It passes with g++, clang++ and MinGW, warnings as errors. Nothing a game
builds changes.

## 1. What it is for

The engine's shared renderers (stage D) need a thin device to draw through:

- rac2 and Deadlocked already draw through such a device: `GsDevice` for the GS replica, and Deadlocked's `MrpDevice` for
  its native 3D, which copies `GsDevice`'s style.
- rac1 and rac3 record into `rac::vk`'s context directly.

`rac::gpu::Device` is the part of those two interfaces that a shared renderer needs. Its implementations will be:

- **Vulkan**: on `rac::vk`'s context, so rac1 and rac3's own renderers are untouched. They can also call it through
  `begin_external`, inside their own command buffer.
- **Metal**: from rac2's `metal_gs_device.mm` and rac1's Metal renderer (`RAC_GAME_VK_APPLE_SOURCES`).

It is a run-time interface, with virtual calls. The stage B facades are compile-time headers that a game supplies, but here
the graphics API is chosen at run time from the options' renderer row, and each call records a command rather than reading
an accessor inside a hot loop.

## 2. Sources, read only

| Source | Pin | What it gives |
|---|---|---|
| rac2-native-game `src/render/gs/gs_device.h` | 9883cd7 | slots, the resource kinds, `picture()`, transfers, the draw key with a game variant, the caps, the GPU pass timers |
| deadlocked-native-game `src/render/mrp/mrp_device.h` | 8fb60ae | shaders by number, a generic `PipeKey` (blend, depth, topology, cull), `Bindings` (8 storage buffers, a texture, a second image, a 128-byte push), compute, indirect draws, `wrap_image`, `begin_external`, viewport and scissor |
| deadlocked-native-game `src/render/gs/gs_device.h` | 8fb60ae | rac2's `GsDevice`, with the MRP, ties and tfrags removed (its own comment). A second copy of rac2's GS replica is a candidate for an engine module (section 3) |

## 3. Where each operation goes

### rac2 `GsDevice` → `rac::gpu::Device`

| rac2 | here | note |
|---|---|---|
| `make_buffer` / `make_image` / `destroy` | the same | `GsImageKind::Copy`, `Present`, `MrpTarget`, `MrpDepth` become `Target`, `Picture`, `Target`, `Depth` |
| `picture` | `picture` | |
| `wait_slot` / `begin_slot` / `submit_slot` / `wait_idle` | the same | `submit_slot` keeps returning the µs waited for the queue |
| `clear_texture` / `clear_depth` / `clear_target` | `clear_image`, `clear_depth` | |
| `upload_texture` | `upload_image` | |
| `copy_regions` / `copy_image` / `blit_image` / `sample` | the same | rac2's "then sampled" is an explicit `sample` |
| `read_image` | `read_image` / `read_rect` | |
| `begin_rendering` / `end_rendering` | the same | clears are passed as arguments |
| `draw` / `draw_indexed` / `draw_instanced` | the same | `GsDrawKey` splits into `PipeKey` (rac2's `kGsPipe*` bits go in `variant`, and the blend, depth and mask fields are explicit) and `Bindings` (`GsPush` in `push`, the CLUT in `inline_data`) |
| `warm_pipelines` | the same | |
| `pass_mark` / `passes_on` | `pass_begin` / `pass_end` | the times go to `rac::prof::gpu_time` (profiler-lanes L3) |
| `upload_rows` / `read_rows` (a frame scaled through a copy) | **the game's** (GS core) | built from `upload_rect` / `read_rect` + `blit_image` |
| `present_copy` / `present_upload` / `present_begin` / `present_end` | **the game's** | built from `clear_image` + `copy_regions` / `blit_image` / `upload_image` + `sample` on a `Picture` |
| `set_tie_buffers` / `use_tie` / `tfrag()` / `GsTfrag` | **the game's** | rac2's MRP: buffers in `Bindings`, its shaders in its table |
| `ambient_occlusion` | **the GS module's** (`gs_facade_device.cpp`, G4.4d) | rac2's passes on the device's generic calls: `ColorF16` / `ColorR8` / `ColorRG16F` images, `make_mips`, `Bindings::frame1`; a second game's own pass the same way |
| `init(tie, tie_verify)` / `init_mrp` | `init(shaders, slots)` | each game's shader table replaces the flags |

### Draws past the end of the index buffer

`draw_indexed` and `draw_instanced` refuse a draw that reads past the end of its index buffer (logged, the first eight): Radeon
RX 5000 (GFX10) can hang on an indexed draw with nothing left in its buffer (rac1's issue 210). The size compared is the
buffer's: where a frame fills only part of it, the game checks against what it wrote. A driver cannot see the first index of an
*indirect* draw, so a game that records its own `vkCmdDrawIndexedIndirect` passes the commands through
`rac::gpu::refuse_indexed_commands` (`rac/facade/index_range.h`) before copying them where the GPU reads them. The Direct3D 12
layer, which rewrites those commands anyway, leaves them out itself.

| who draws | direct | indirect |
|---|---|---|
| the engine (`rac::scene`, `rac::gs_gpu` on the facade) | the device refuses | none indexed |
| rac1: world | `batch_refused` | `batch_refused` |
| rac1: mobys | none | the view's pass and, since `e9ebda48`, the shadows' |
| rac2's own `vk_gs_device.cpp` | not checked | none |
| rac3's world (tfrags) | none | not checked |
| Deadlocked's own `vk_mrp_device.cpp` | not checked | none indexed |

### Deadlocked `MrpDevice` → `rac::gpu::Device`

Nearly one to one: `MrpShader` becomes `ShaderId` (the game's table), and `MrpPipeKey` and `MrpBindings` grow the fields
rac2 needs:

- `PipeKey`: separate alpha factors, `provoking_last`, `vertex_layout`, `reads_target`, `variant`.
- `Bindings`: `vertices`, `sampler`, `inline_data`.

`upload_rows` / `read_rows` (integer scale, `x0`) are Deadlocked's version of rac2's GS operations: they stay the game's,
as above. `begin_external`, `wrap_image`, `dispatch`, `barrier_compute_to_draw` and `draw_indirect` are taken as they are.

### A later module: the GS replica

rac2 and Deadlocked each hold a GS core (`gs_core.cpp`) on top of the same device. Once `rac::gpu` has a Vulkan device, the
core and its row and present helpers could become an engine module (`rac::gs`) written against `rac::gpu::Device`. That is
a stage-D decision for after the ports, recorded here so that nothing in the device blocks it.

## 4. Shaders

Every shader is a number in a table that the game passes to `init`:

- SPIR-V for Vulkan, MSL for Metal: the device takes whichever its API reads.
- The engine's shared renderers will ship their own shaders and append them to the game's table, from a range the engine
  reserves (to decide with the first shared renderer).
- MoltenVK and Metal rules, which every shader must follow: no 64-bit floats, the provoking vertex given in the key, at most
  `kPushBytes` (128) of push data. Larger per-draw constants go through `inline_data`; the device copies them into the
  slot's memory, which is how rac2's 1 KiB CLUT travels.

## 5. Views (split screen, online)

The device knows nothing about players. A view is a rectangle: `set_viewport` and `set_scissor` inside a single rendering,
or a target of its own per view.

The shared renderer that draws "the world for view *v*" takes `ViewId` exactly as camera.md's C2 and
`docs/online-n0.md` (branch `net`) define it: 0 .. `kMaxViews` - 1, and view *v* belongs to player *v*. With
`kMaxViews` 4 (RAC3's split screen, Deadlocked's co-op and local multiplayer), the null-device test draws two views of one
target.

## 6. Step 2 done: the Vulkan device (2026-12-10)

`src/rac/vk/gpu_vk_device.{h,cpp}`, built only with `RAC_KNOB_VK_GPU_DEVICE 1`. It is ported from Deadlocked's
`vk_mrp_device.cpp` (8fb60ae, read only) and adapted to the facade's terms:

- the game's shader table;
- separate alpha blend factors;
- the provoking vertex;
- a sampler per `Sampler`;
- the inline data, as a per-slot ring at binding 10;
- `upload_rect` / `read_rect` / `blit_image` / `clear_depth`;
- slots counted at init.

It runs on any Vulkan 1.3 device that has dynamic rendering and synchronization2:

- `rac::vk`'s own device, through `gpu_context_from_rac_vk(queue_mutex)`;
- a game's own device (rac2's and Deadlocked's `VkContext` have the same fields);
- a test's headless device.

**Proof.** `tests/gpu_vk/run.sh <engine> <volk-src> <Vulkan headers>` runs a self-test that carries over Deadlocked's three
`--mrp-selftest` checks with its numbers:

- a dispatch;
- the depth test and depth read back;
- a texture array's layer 1, mip 1.

It adds the facade's own checks:

- the inline data;
- two views by viewport and scissor;
- a blit down to a Picture, sampled as the frame;
- a rectangle read back.

Results:

- It passes on all three of the machine's Vulkan devices: RTX 4070 Ti (NVIDIA), Radeon 890M (RADV) and llvmpipe.
- It runs clean under the Khronos validation layer with synchronization validation: no messages.
- `tests/build` builds rac3's `rac_vk` with the knob on.
- The file compiles with clang++ and with MinGW, warnings as errors.
- With the knob unset, no game compiles anything new.

Since then (the device items, 2026-12-10):

- **Vertex input.** `ShaderTable::layouts` (`VertexLayout`: a stride and up to 8 attributes in `VertexFormat`s), picked by
  `PipeKey::vertex_layout` (0: the shaders pull, as before). The stream is `Bindings::vertices`: Vulkan binding 0, Metal
  `[[buffer(16)]]` with `[[stage_in]]`.
- **The GPU's time.** `set_gpu_time(fn, user)`, then `pass_begin(lane, name)` / `pass_end`. Each pass is reported once its
  slot is waited for: its lane, its name, its first and last timestamps (ms, the GPU's clock) and the submit time (ms, the
  steady clock). That is the shape of `rac::prof::gpu_time`, so a game hands it on. Vulkan uses a timestamp query pool per
  slot, two queries a pass, up to `kPasses`. Metal reports the whole command buffer once, named by its first pass.
- **The pipeline cache.** `ShaderTable::pipeline_cache` in, `pipeline_cache_data()` out (Vulkan: a `VkPipelineCache`, every
  pipeline made through it; Metal: none, its driver caches). `warm_pipelines(keys, n)` makes pipelines before their first
  draw.
- **The winding.** With cull back, the triangle that is counter-clockwise on screen (y down) is the front. Checked on
  every device; Metal keeps `MTLWindingCounterClockwise` with its y flip.
- **A Metal module.** `mtl` in `RAC_ENGINE_MODULES`: with `RAC_KNOB_MTL_GPU_DEVICE 1` on Apple it builds
  `gpu_metal_device.mm` (ARC, Metal and Foundation linked); otherwise it is headers only and nothing is compiled.

The self-test checks all of them (`tests/gpu_vk/checks.h` 6 to 8) and runs twice, the second time with the first's
pipeline cache. It passes on the RTX 4070 Ti, the 890M and llvmpipe, clean under validation with sync validation.
On Metal (CI run 48610049568, macos-26-intel) all of them pass too, the winding included, and the `mtl` module builds
through `tests/build`.

## 6b. Step 3, a first form: the Metal device (2026-12-10)

`src/rac/mtl/gpu_metal_device.{h,mm}` follows how rac2's `metal_gs_device.mm` works (9883cd7, read only):

- one command buffer per slot, on the caller's queue;
- encoders opened as the calls need them;
- Metal tracks the resources;
- the game's shaders are MSL sources, with the bindings stated in the header;
- `reads_target` uses framebuffer fetch;
- `blit_image` scales through a small render pass, since Metal's blits do not scale.

The facade gains two things for Metal:

- `ShaderBlob::group`, the threadgroup size of a compute function;
- the clip-space rule: Vulkan's convention, y down, which MSL vertex functions flip themselves.

`tests/gpu_vk/checks.h` holds the self-test's checks, shared by both devices. `tests/gpu_metal/run.sh` builds the Metal
device and runs those checks on the machine's Metal device. It cannot be compiled on Linux, so the gpu workflow
(`.github/workflows/gpu.yml`) does that on macOS. The same workflow also runs the Vulkan self-test on Ubuntu's llvmpipe.

**Result (CI run 48608523120, 5e85f93):** all 13 checks passed on macos-26-intel's Metal device (Apple Paravirtual device).
The arm64 runner was not picked up for capacity. The Vulkan job (llvmpipe) passed in the same run.


## 6c. Deadlocked's renderer on the facade (2026-12-10, branch `design/deadlocked`)

Deadlocked's MRP device (its `src/render/mrp/mrp_device.h` at `8fb60ae`, read only) maps onto `rac::gpu::Device` call by call.
The mapping is written at the head of `tests/gpu_vk/dl_checks.h`, and checks 9 to 13 run it on every device after checks.h's:

| Check | Deadlocked's call | On the facade |
|---|---|---|
| 9 | a compute pass writes the draws, then `draw_indirect` (its tfrag) | `dispatch`, `barrier_compute_to_draw`, `draw_indirect` |
| 10 | `MrpBindings::reads_target`, `dst_read()` (`TfragFragmentDst`, C = Ad) | `PipeKey::reads_target`, `Caps::dst_read` |
| 11 | `clear_image` (a depth image takes `rgba[0]`), `copy_regions` (`MrpCopy`) | `clear_image` / `clear_depth`, `copy_regions` (`CopyRegion`, the same fields) |
| 12 | `upload_rows` / `read_rows` at a scale | `upload_rect` + `blit_image` (nearest) / `blit_image` + `read_rect`: the game's helpers on the facade (section 3) |
| 13 | its split screen: four views on one target | `set_viewport` / `set_scissor` per view, one depth shared |

The rest has the same calls under other names: `upload_texture` is `upload_image`, `ready_texture` is `sample`, push-chosen
sampling is `Bindings::sampler`. `wrap_image`, `picture` and `begin_external` (its composite) are the same calls, not run here:
they need another device's objects.

What the checks found and fixed in the Vulkan device:
- **A transfer written twice.** A clear followed by a copy or a blit into the same image had no barrier between the two writes.
  The image was already in `TRANSFER_DST`, so `to_layout` emitted nothing; sync validation reported a write-after-write hazard.
  `to_layout` now emits a barrier for `TRANSFER_DST` again, in the same layout.
- **Several indirect draws in one call.** `vkCmdDrawIndirect` with a count above 1 needs `multiDrawIndirect`, which a game's device
  may not enable. The device now issues one command per draw, as the Metal device already does.

Run on the RTX 4070 Ti, the 890M (RADV) and llvmpipe: all pass, and validation with sync validation reports nothing. On Metal,
check 10 runs only where `Caps::dst_read` is true (Apple GPUs); the CI's Apple Paravirtual device (on the Intel runner) has it
false.

### The fallback for a draw that reads its target (`TfragFragmentDst` without `dst_read`)

What the games do today when the device cannot read the target (read from their code at rac2 `9883cd7`, Deadlocked `8fb60ae`):
- **Deadlocked's MRP declines the run.** `tfrag_draw.cpp`'s `state_ok` returns false for a run that needs the target's
  pixel (DATE, or C = Ad on a CT32 frame) when `dst_read()` is false; the GS core draws that run instead, from the replica.
  Nothing wrong is drawn, only the MRP's speed is lost for those runs.
- **The GS core approximates or fetches.** rac2's and Deadlocked's `gs_core.cpp`: C = Ad with neither `fetch` nor `dst_read`
  becomes the fixed-function `DST_ALPHA` factor ("blending with C = Ad: approximated" logged once); DATE needs `fetch`.

The exact fallback on the facade, for any device (check 10b, run on every device, and required to match check 10 where both
run):
1. Copy the draw's rectangle of the target into a Picture: `copy_regions(target, copy, {x, y, x0, y0, w, h})`, then
   `sample(copy)`.
2. Draw with the target still the target (`begin_rendering(target, ..., nullptr, ...)`: kept, not cleared) and the copy as
   `Bindings::frame`. The fragment shader reads `texelFetch(frame, ivec2(gl_FragCoord.xy) - origin, 0)` (MSL:
   `frame.read(uint2(int2(in.pos.xy) - origin))`) where it would have read the target (`subpassLoad` / `[[color(0)]]`).
   `tests/gpu_vk/test_dst_copy.frag` and `test.metal`'s `test_dst_copy` are the two forms.
3. **The limit:** every fragment reads the target as it was before the draw. A draw whose primitives overlap must be split
   where they overlap (one copy per part), as the GS draws them one after the other; tfrag runs whose triangles do not
   overlap (a strip's neighbours share only edges) need one copy.

For Deadlocked: keep `state_ok`'s refusal as the default (it is exact, through the GS core), and use the copy where the MRP's
own drawing matters more than one copy per run. That is the game's choice.

## 6d. The GX2 device, for the Wii U (2026-12-27)

`src/rac/gx2/gpu_gx2_device.{h,cpp}`, the opt-in module `gx2`: built on CafeOS (devkitPPC and wut) with `RAC_KNOB_GX2_GPU_DEVICE 1`,
its header alone elsewhere. It has what the native world renderer asks for: buffers, texture arrays with their mips, pipelines, indexed
instanced draws, and the game's own target and depth joined (`begin_external` with a `Gx2Target`). The rest is refused, each thing
once, on stderr. How the game's memory, state and tuning reach it is in the header.

- **The byte order.** The CPU writes big-endian words and the GPU reads little-endian ones. `Device::wrote(buffer, offset, size)`, empty
  on the other devices, turns over what was just written. The world renderer and `FrameData` call it; the scene's other renderers do
  not yet.
- **A buffer read in two ways.** What a vertex shader reads both as attributes and as a texture, the device copies for the texture's reads
  (`read_apart`): the terrain's vertices, whose parents they read. Of one memory read in both ways the console's GPU got pieces of 128 bytes
  wrong, the same ones each time, in the texture's reads alone; emptying its caches before each draw left about half of them (RAC1's Veldin,
  2027-01-02: 851 of 5,891 vertices wrong, none with the copy).
- **The shaders** are .gsh files made by `tools/gx2/gx2_shaders.py` with CafeGLSL's `glslcompiler` (in a game's build
  `rac_engine_scene_gx2_shaders`). The world's seven are written for this GPU (`src/rac/gx2/shaders`) after the scene's own of the same
  names, and the tool says so when one of those has changed since. `--converted` turns the scene's Vulkan GLSL into them instead: the
  same picture, four times dearer.
- **Clip space** is GL's and the picture's first row is at the bottom: the view says so with its `DepthMap` and `rows_up`.
- **Not there yet:** the scene's lit, cut, cast and shining variants, what adds its light (`Surface::Add`), a triangle cut at the near
  plane before its colours and its fog are taken across it (`NEAR` in the scene's `world.vert`), compute, indirect draws, images of its own to draw into, the
  stencil and the depth bias.

`tests/gx2/build.sh <glslcompiler> <out dir>` makes a program for a Wii U (for Cemu 2.6 with `CEMU=1`) that draws the level of
`tests/scene/made_level.h`, looks at the pixels the Vulkan test looks at, then times layers of pixels, things and ground. On a console
(2026-12-27) its 38 checks passed; eight layers that cover all of a 1920x1080 picture took 7.6 ms from the farthest on and 4.4 ms with
`near_first`.

## 7. What is left before a game uses it

1. Review this sketch with rac2 and Deadlocked: do the PipeKey and Bindings fields cover each game's draws? Compare against
   rac2's `vk_gs_device.cpp` and Deadlocked's `vk_mrp_device.cpp` draw by draw.
2. ~~A Vulkan device on `rac::vk`'s context~~ (section 6). Next on it: the timestamps, vertex input once rac2 has reviewed, the pipeline cache.
3. A Metal device, from rac2's `metal_gs_device.mm`.
4. Only then the first shared renderer (stage D). rac1 and rac3 keep calling `rac::vk` until their renderers move.

**rac2's GS on the facade (2026-12-10, design/gs, docs/gs.md G2b).** rac2's core samples three kinds of image through one
`sampler2D`: its textures (one layer, uploaded whole), its frames' copies and the picture shown. Two changes, both on every device:
- `Bindings::frame` (binding 9; Metal texture 1) takes a one-layer `Texture` too, its mip 0 and on as one 2D image (Vulkan: a 2D view
  made with the image; Metal: a 2D texture view). rac2's textures stay `Texture`s, not `Picture`s posing as them.
- `Bindings::frame_sampler`: the frame's sampler, nearest and clamped unless set (as before: no existing draw changes). rac2's MRP
  reads its own textures through a linear sampler (gs_main.glsl `gpu_bilinear`).

Self-test 14: a 2 x 1 texture (red, blue) bound as the frame, nearest then linear: red left and blue right, then the two mixed in the
middle and red at the clamped edge. Passed on NVIDIA, RADV and llvmpipe under validation, and on Metal (CI's Intel runner).

A third, found by G2b (rac2's core on the facade against rac2's own device, 2026-12-10): `PipeKey::alpha_op`, the alpha's own blend
operation (0: `blend_op`'s, as before; else `VkBlendOp + 1`). rac2's pipelines blend the colour with the GS's operation and always
add the alpha (source one, destination zero); with the alpha tied to a reverse subtract, a 16-bit target's alpha bit came out 0 where
rac2's is 1. The key's size is the same (it takes a byte of `pad`). Self-test 15: green on white, the colour reverse-subtracted
(magenta), the alpha added (1); it fails with the alpha tied to the colour's operation.

**rac2's review of the facade (2026-12-11).** Its items, one by one:
- **(5) Vertex input.** A `VertexLayout` holds one or two streams: stream 0 (`Bindings::vertices`) per vertex, stream 1
  (`Bindings::vertices1`, `VertexLayout::stride1 != 0`) per vertex or, with `instance1`, per instance; each attribute names its
  `stream`. Vulkan: bindings 0 and 1; Metal: buffers `kMetalVertexBuffer` and `kMetalVertexBuffer + 1`. The layout stays a table
  entry picked by `PipeKey::vertex_layout` (rac2's GsVertex: one 32-byte stream, five attributes; the instanced ties: the template's
  vertices in stream 0, each instance's record in stream 1). `VertexFormat` already has what GsVertex needs (F32x2, U32x1, U8x4Norm,
  F32x3, F32x1).
- **(1) Depth as dynamic state.** `Caps::dynamic_depth`: `depth_test` and `depth_write` stay in `PipeKey` for the game, but no device
  makes a pipeline of its own for them. Vulkan sets them per draw (1.3's extended dynamic state, core: `vkCmdSetDepthTestEnable`,
  `...WriteEnable`, `...CompareOp`, only when they change); Metal keeps them in its depth-stencil state objects, as before.
- **(6) The CLUT.** `Bindings::inline_id`: an id the game gives with the same bytes; given again in the same slot (Vulkan) or the same
  rendering (Metal), the device binds the first copy instead of copying again. 0: copied each draw, as before.
- **(8) `reads_target`.** Documented on `draw`: a by-region barrier (colour attachment writes before input attachment reads) before
  each such draw, the same for rac2's Fetch and Dst pipelines; primitives of one draw that overlap still race. Direct3D 12 copies the
  target before each such draw instead (`Caps::dst_read_copies`), inside the scissor and `Bindings::reach`, the pixels the caller says
  the draw can touch: `rac::gs_gpu`'s facade works it out from the vertices.
- **(9) A one-layer `Texture` as a 2D image.** Already so for binding 9 (`Bindings::frame`, above); binding 8 stays an array
  (layer 0 of a one-layer texture is the same texels: `texture(tex, vec3(uv, 0))`).
- **(12) A failed draw.** `draw*` already return false; the reasons are said once on stderr.
- **(11) `set_scissor`.** One command, nothing cached: cheap enough per draw. The draws themselves now bind only what changed
  since the draw before in the slot: the pipeline, the descriptor set, the push constants (byte for byte), the depth's state, the
  blend constant (forgotten at a slot's start and around an external command buffer).

Self-test 16: an instanced draw from two streams (instance 1's colour everywhere: per instance, not per vertex); green drawn with
less and written, then red with greater and not written, in one pipeline (red must fail); an inline id given again with other bytes
(the first bytes are used). Passed on NVIDIA, RADV and llvmpipe. The first version declared the three depth states in the
dynamic-state list but left its count at 3: the pixels were right on all three drivers anyway, and only the validation layer
(VUID-vkCmdDraw-None-08608) and G2b (one scene of 120 differing, engine core against rac2's core) showed it. `tests/gpu_vk/run.sh`
now fails on any validation error when the layer is on, and the CI runs it with the layer.
