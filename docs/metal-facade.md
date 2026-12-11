# What the Metal device needs for the facade (design, 2026-12-11)

Status: step 1 of the order below written (2026-12-11, design/gs): the Metal device's Color images, `make_mips`, `frame1` and
the pipeline key's colour format (sections 2 to 4), `Caps::target_picture` and the facade's `Options::picture_rows`, which
leaves `present_view` off on Metal (section 6). The self-test's check 17 (tests/gpu_vk/checks.h, both devices) passes on
NVIDIA, RADV and llvmpipe under validation; the Metal half is not compiled yet (no macOS runner while GitHub's billing blocks
Actions): CI's Metal self-test is its first proof. The rest is still design. The facade (`src/rac/gs_gpu/gs_facade_device.cpp`, docs/gs-g6.md) runs rac2's GS core
on `rac::gpu::Device`. On Vulkan it now has the MRP's ambient occlusion (G4.4d, docs/gs.md section 13) and `present_view`
(6badb42). The Metal device (`src/rac/mtl/gpu_metal_device.mm`, docs/gpu-device.md section 6b) passes the self-test's 13 checks,
but it lacks what those two features use. This note lists each gap, where it is in the code, and the proposed change. The
order of work is at the end.

What already holds on Metal and needs nothing: the blend factors the AO's last pass uses (ZERO, SRC_COLOR, `blend_factor`), the
write mask, depth in its own depth-stencil state (`Caps::dynamic_depth`), resource hazards (Metal tracks them, so the facade's
`sample()` stays a no-op), and an image's lifetime after `destroy` (a command buffer retains what it uses, so the AO's sets
retired after `kGsSlots + 1` starts are safe as on Vulkan).

## 1. The GS shaders in MSL (blocks everything below)

The facade's shaders exist only as SPIR-V: `rac_gs_gpu_facade_shaders()` (FacadeShaders.cmake) builds them from the game's GLSL,
and `facade::embedded_shaders()` hands them to the device. rac2's own `gs.metal`/`tie.metal` follow `MetalGsDevice`'s bindings,
not the facade's, so they cannot stand in.

Proposal: translate at build time with SPIRV-Cross, in the same CMake function, behind an `MSL` option:
- `spirv-cross --msl --msl-version 20100` on each `.spv`, writing `<name>.metal.inc` next to the `.spv.inc`;
  `gs_facade_shaders.h` gains the MSL strings under `#if __APPLE__`.
- Bindings remapped to `gpu_device.h`'s Metal rule by a small host tool on SPIRV-Cross's C++ API
  (`CompilerMSL::add_msl_resource_binding`, one per set/binding): buffers 0 .. `kBuffers - 1` at their binding numbers, push data at buffer 8, inline data at buffer 10, vertex
  streams at `kMetalVertexBuffer` (16) and 17; `texture` at texture 0, `frame` at 1, `frame1` at 2 (section 3), and their
  samplers at the same indices.
- The y flip: the header's rule is that MSL vertex functions write y up themselves, so set `CompilerMSL::Options::flip_vert_y` (the
  CLI's `--flip-vert-y`).
- Compute shaders (`mrp_tfrag.comp`) take their threadgroup size from `Shader::group`, since MSL does not carry it.
  `gs_facade_shaders.h` already gives 64.
- A CI step on the macOS runner compiles every translated shader (`xcrun metal -c`) to catch a translation that does not
  build. Billing currently keeps Actions off, so the step runs locally on a Mac until that is fixed.

The MRP pipelines that read the target (`PipeKey::reads_target`, Vulkan's input attachments) map to framebuffer fetch
(`[[color(0)]]`). SPIRV-Cross emits that for `subpassInput` when `CompilerMSL::Options::use_framebuffer_fetch_subpasses` is on
(the CLI's `--msl-framebuffer-fetch`). Metal
offers it only on Apple GPUs (`Caps::dst_read`). On Intel Macs and the CI runner the facade keeps its copy path, as on a
Vulkan device without local read.

## 2. The new image kinds and `make_mips` (`Caps::color_formats`)

Today `make_image` returns null for `ColorF16`, `ColorR8` and `ColorRG16F` (gpu_metal_device.mm:391), and `color_formats`
stays false. That alone keeps `caps_.ao` false in the facade.

Proposal:
- **Formats.** `ColorF16` → `MTLPixelFormatRGBA16Float`, `ColorR8` → `MTLPixelFormatR8Unorm`, `ColorRG16F` →
  `MTLPixelFormatRG16Float`. All three are renderable, filterable and blendable on every Metal GPU family, Intel and Apple.
- **Textures.** `MTLTextureType2D`, private storage, usage `ShaderRead | RenderTarget`, `mipmapLevelCount = mips`.
- **Clears, copies, blits.** They go through the Target paths: `clear_image`, `copy_image` and the scaling `blit_image` render
  pass. The blit's pipeline must then be made per format (point 4).
- **`make_mips`.** A blit encoder's `generateMipmaps:`, ended before the next pass. Vulkan makes each level by a linear
  `vkCmdBlitImage` of the one above. Metal's filter for `generateMipmaps` is the driver's (a box filter in practice), so the
  pyramid may differ from Vulkan's in the last bits. That is fine for the AO, whose test is the picture. If a comparison ever
  needs the same bits, use a small render pass per level that samples the level above with a linear sampler at its centre.
- **`picture()` of a Color image.** Not needed, since only Targets are shown.

## 3. A second frame: `Bindings::frame1` (binding 11)

The AO's passes sample the depth through `frame` (nearest) and the previous level through `frame1` (linear). `bind_common`
binds textures 0 and 1 only.

Proposal: bind `frame1` at texture 2 and `frame1_sampler` at sampler 2, in both the render and compute branches. With no
`frame1`, bind a black 1x1 image, as Vulkan does (a `blank_`-like `ColorF16` image, or the existing `blank_` when the shader
reads only `.r`). The translated shaders take index 2 from the remap in section 1.

## 4. The pipeline key's colour format

`pipeline()` hard-codes `colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm`, and only the depth is in the key
(`pad[0]`: 0 or 1). With four colour formats a pipeline must be made for the target it draws into.

Proposal: follow the Vulkan device. `begin_rendering` keeps an `rt_key_` (low two bits: the colour format's index, 0 RGBA8,
1 RGBA16F, 2 R8, 3 RG16F; `0x80`: no depth), `before_draw` writes it into `key.pad[0]`, and `pipeline()` reads both formats
from it. `warm_pipelines` warms RGBA8 with and without depth, as now. The AO's pipelines are few and made on first use.

## 5. The ambient occlusion

With sections 1 to 4 done, the facade's `ambient_occlusion` runs unchanged on Metal. It uses `begin_rendering` into a
Color image without depth, a full-screen triangle (`mrp_ao.vert`), `frame` and `frame1`, `make_mips` and the multiply blend.
`caps_.ao` turns on by itself when the four AO shaders are in the table and `color_formats` is true. Nothing in
`gs_facade_device.cpp` changes.

Proof: the same live levels as Vulkan (7, 2, 11; AO on and AO=2), compared with rac2's own Metal build. rac2's
`MetalGsDevice` has no AO (`caps_.ao` is never set), so the reference is the facade on Vulkan for the same capture, within a
tolerance. Metal and Vulkan never give the same bits, so these are image comparisons, not hashes.

## 6. `present_view`

The facade turns `present_view` on unless `RAC_FACADE_PRESENT_VIEW=0` (gs_facade_device.cpp:537). It hands the MRP's target
image itself as the picture: `picture()` of a Target, an `MTLTexture` on Metal, which the device already gives. The window's
renderer must then sample only the picture's top rows (the picture's `v1`). rac2's Vulkan renderer does this
(`draw_picture_quad(..., pic.v1)`, vk_renderer.cpp:1137). Its Metal renderer (`metal_renderer.mm`, `window.metal`) does not
read `v1`, so on Metal today the whole target would be shown, stretched.

Proposal:
- **Engine.** `present_view` becomes something the game's renderer opts into, not a default the facade assumes. Add
  `Caps::target_picture` to `rac::gpu::Device`: a Target's `picture()` is valid to show. It is true on both devices.
  `init_mrp` then sets `present_view` only when that cap is true and the game says its renderer honours `v1`. That is a flag
  in `GsCoreOptions`, default true for the Vulkan renderer's path and false for Metal's until rac2's renderer has it. The
  environment variable stays as the override.
- **Game (rac2's Metal renderer).** `window.metal`'s picture quad takes `v1` the same way the Vulkan push does (`th = v1 / h`,
  the bottom texel's centre `v1 - 0.5 * th` as the clamp), and `metal_renderer.mm` passes `pic.v1`. This is the RAC2 thread's
  change, not the engine's.
- **Storage.** The Metal Target is private storage, which the window's render pass samples directly. No copy is needed, as on
  Vulkan.

## 7. Outside the three features, for completeness

The tfrags' GPU path (`mrp_tfrag.comp`) also needs `Caps::prologue` on Metal: commands a slot runs before all its others.
Proposal: a second command buffer per slot, made at `begin_prologue` and committed before the slot's own, on the same queue,
which orders them. That is its own step, after the AO.

## Order of work

1. MSL translation in `rac_gs_gpu_facade_shaders` and the `xcrun metal` check (section 1). This needs a Mac, or CI once billing
   is fixed.
2. The pipeline key's colour format (section 4), then the Color images and `make_mips` (section 2), then `frame1` (section 3).
   Each piece gets a self-test check in `tests/gpu_vk/checks.h`, shared by both devices, so Vulkan checks the same contract.
   There are three new checks: draw into each format and read it back; `make_mips` of a 2x2 checker gives the grey mean; and
   `frame1` sampled linearly.
3. The AO live on macOS (section 5).
4. `present_view`: the engine cap and option first, which on Metal changes nothing until rac2's renderer reads `v1`. Then the
   RAC2 thread's renderer change (section 6).
5. Prologue (section 7).

Steps 2 and 4's engine part can be written and checked on Linux (the shared checks run on Vulkan). Their Metal halves, and
steps 1, 3 and 5, need macOS.
