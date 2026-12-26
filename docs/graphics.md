# The enhanced graphics in the engine: the plan

Status, 2026-12-22: the plan, and G1's first step (below). Asked by Daino on 2026-12-22: custom shaders, textures,
materials, shadows and lights all end up in the engine, for the four games. Every one of them stays an option, off in
Graphics: Original, and RAC1's picture does not change with any move.

## 1. Where things are today

| | RAC1 (dev) | RAC3 (dev) | RAC2 (dev) | Deadlocked | Engine |
|---|---|---|---|---|---|
| The renderer the options act on | its MRP (`src/game/render/mrp_*`, ~33,000 lines), OpenGL and Vulkan | a copy of RAC1's MRP (`src/render/mrp_*`), adapted | its own MRP (`runtime/mrp`, `RAC2_RENDERER=mrp`), Vulkan | the GS replica | `rac/scene` (N2 to N5, `native-engine.md`): no game ships on it |
| Sun's cascaded shadows, world relit by the sun | yes (`mrp_lighting.cpp`, 6,300 lines) | yes, a copy (M12, 2,600 lines) | no | no | yes in `rac/scene` (N4b steps 1, 2, 4: transcribed from RAC1's) |
| Point lights per pixel, their cube shadows | yes | yes, a copy | no | no | the lights yes (N4b 3a, tiles); their shadows no |
| Lights placed by hand, lights by class, the level's sun (`data/lights/*.txt`, the debug menu's Lights tab) | yes | its own data, the same format | no | no | no (the format is RAC1's) |
| What glows (`emissive`), materials (metal, wet, puddle, lava, water, mud, quicksand) | yes (`mrp_materials_glsl.inc`) | no (study only, its `docs/materials.md`) | no | no | glow and metal, wet, lava, mud (`material.glsl`, N4b) |
| Ambient occlusion (10 modes), sun's rays | yes | yes, a copy | MXAO only, a copy | no | no |
| Water held still, reflections, grass, ambient particles, ray tracing | yes | no | no | no | no (the cut views water needs: yes) |
| The sky; bloom and tone mapping | the game's own sky (`sky_render.cpp`), drawn by the MRP as the PS2 did: no enhancement of it; no bloom, no tone mapping | the game's own | the game's own | the GS replica's | no (to design: G6, with what glows) |
| Texture packs by hash (`mods/<m>/textures/`) | yes (`texture_mods.cpp`) | no | no | no | no |
| Skins, detail layers | detail layers (Codex) | no | no | no | `rac::skin` S1; detail layers S2b (Codex, `skins.md`) |
| The Graphics page's rows, presets, `graphics_options.txt` | yes | RAC1's keys, its own code | its own | no | no |

Three facts the order follows from:

- **The same code three times.** RAC3's lighting and RAC2's occlusion are copies of RAC1's, already apart from it. That
  is the cheapest thing to fix and the first to grow worse.
- **Two homes for the lighting.** RAC1's MRP (where the options act today, in RAC1 and RAC3) and `rac/scene` (where the
  native renderers go, N2 to N5). The second was transcribed from the first and checked against it (N4b: at most
  1 % of the pixels apart). The lighting must not be written a third time: one set of shader sources and one CPU side,
  used by both until the MRPs are retired.
- **The data stays the game's**: a level's light file, its sun, its class lights and material tags are written for that
  game's levels. The engine owns the format, the reader, the writer and the editor's tab; each game owns its files.

## 2. What each game must give

| What | Needed by | RAC1 | RAC3 | RAC2 | Deadlocked |
|---|---|---|---|---|---|
| the 3D's depth and its projection, after the world and the objects | occlusion, sun's rays | yes | yes | yes (MRP) | no (GS replica) |
| objects marked in the stencil while drawn | occlusion (gentler on characters) | yes | yes | no | no |
| a pixel's world point and face normal in the lit shaders | sun, point lights, materials | yes | yes | not yet: the MRP's first need | no |
| the key light the level's colours were made with, the sun's weight | relighting by the sun | yes (the game's light sets) | yes | to find | to find |
| the casters' meshes (the world, the objects) in a depth-only pass | cast shadows | the game's culling, the MRP's draws | the same | to do | no |
| a texture's slot in the draw (bits 24..31 of the texture word in RAC1) | materials, what glows | yes | to add | to add | no |
| smoothed normals on characters | per-pixel lighting, fur | the models' own (to check) | to check | to check | to check |
| the game's point lights (RAC1: the 8 at 0x1802c0) | point lights | yes | yes | to find | to find |

Deadlocked has no native renderer: it takes everything when it is on `rac/scene` (N2 to N5), not before.

## 3. The order

Each step: the code moves into the engine, RAC1 uses the engine's (its picture compared before and after, the same
bytes where the shaders are the same, the N4b limits where they are not), then the copies in RAC3 and RAC2 are dropped
for it. A step is released (a tag) when RAC1 is on it; the other games move their pins on their own threads.

- **G1, the passes on the finished picture.** The ambient occlusion (all ten modes, the stencil marks, the intensity) and
  the sun's rays: new module `look` (opt-in), shader sources once, run on what the game hands over (depth, its
  projection, the stencil, the frame). Vulkan through `rac::gpu::Device`, and RAC1's OpenGL kept by the same sources
  compiled for it. Then RAC3 drops its copy, RAC2 its MXAO. The easiest to prove (same shaders, same inputs) and it
  removes two copies.
  - **G1a, done 2026-12-22**: the shaders' bodies once, `rac/look/glsl.h` (and `look_glsl.py` for a Python generator).
    RAC1 (branch feat/look) builds its OpenGL strings and its Vulkan GLSL from them: its 44 Vulkan shaders compile to the same
    SPIR-V bytes, and 18 pictures (level 1, OpenGL and Vulkan, SSAO, GTAO and MXAO with the sun's rays on High) are the
    same pixels as dev's. Next, G1b: the passes' host side (images, pipelines, the stencil marks) into the module.
  - **G1b-1, the view's hooks (2026-12-23).** The MXAO bodies no longer assume RAC1's view. A game's head may define, before
    `kMxaoCommon`, the macros below; each one it leaves out keeps RAC1's meaning, so RAC1's shaders (OpenGL and Vulkan) compile to
    the same SPIR-V as before.

    | Hook | What it is | RAC1's (the default) |
    |---|---|---|
    | `RAC_LOOK_OWN_RAYS` | the head brings its own `ray(uv)` and `ray_t(d)` | from `uR0`/`uRx`/`uRy` and `uLin` |
    | `RAC_LOOK_SKY(d)`, `RAC_LOOK_NEAR(d)` | a depth that is sky, one that is not | `d >= 1.0`, `d < 1.0` |
    | `RAC_LOOK_KEY(d)` | what the face's normal compares to pick a neighbour | the depth itself |
    | `RAC_LOOK_DTEX(uv)`, `RAC_LOOK_DGATHER(uv)`, `RAC_LOOK_DSIZE` | the depth's taps and its size in texels (a view inside a bigger image) | `uDepth` as it is |
    | `RAC_LOOK_PYR_LAST` | the pyramid's last level | `uParam2.y` |
    | `RAC_LOOK_REACH_PX(P, dir0, R, dist, tx)` | the reach on the screen, in pixels of level 0 | projected through `uVP` |
    | `RAC_LOOK_AO_OUT(ao, dist)` | the occlusion's output | `FragAo = ao` |
    | `RAC_LOOK_OWN_WORLD` | (`kAoBody`: SSAO, SSAO+, HBAO, GTAO) the head brings its own `world(uv, d)` | through `uInvVP` |
    | `RAC_LOOK_CLIP(P)`, `RAC_LOOK_CLIP_DEPTH(c)`, `RAC_LOOK_IN_FRONT(sd, zs)` | (`kAoBody`) a point's clip position, the depth it would have, a depth in front of it | `uVP`, the 0..1 depth, `sd < zs - 0.00002` |
    | `RAC_LOOK_EYE`, `RAC_LOOK_OCC_OUT(ao)` | (`kAoBody`) the camera's position, the output | `uCam`, `FragAo = ao` |

    `kAoBody` takes `RAC_LOOK_SKY`, `RAC_LOOK_NEAR`, `RAC_LOOK_KEY`, `RAC_LOOK_DTEX` and `RAC_LOOK_DSIZE` as well.

    A game whose shaders are files compiled by glslc (RAC2) calls `rac_engine_look_glsl(<var>)` (src/rac/look/LookGlsl.cmake, in cmake/RacEngine.cmake) and
    passes `-I ${<var>}`: every body is then `rac_look/<name>.glsl`, written at configure time from glsl.h. RAC2's MXAO through
    these hooks is the same source as its copy, expression for expression (checked by preprocessing both).
    The GS module's facade (`rac_gs_gpu_facade_shaders`) takes either: rac2's own MXAO head (`mrp_mxao_head.glsl`) or, when its
    shaders have `mrp_look_hooks.glsl`, the engine's bodies through it.
  - **G1b-2, the sun's rays (2026-12-25).** Their numbers for a frame (the sun's place, the tint, the lengths, how much is added) are
    `rac/look/rays.h`'s `rays_pass`, RAC1's; the bodies take the hooks above and `RAC_LOOK_RAYS_NEAR(d)`, a depth nearer than the
    sky (the default `d < 0.99999`).
  - **FXAA (2026-12-25).** `kFxaaBody`: `rac_look_fxaa(uv, texel)`, RAC2's anti-aliasing (its `picture.frag`), the same maths. A game
    calls it from its own pass, best after the 3D and before the HUD, so that the text stays sharp. RAC1 takes it next; RAC2 can
    drop its copy (`#include "rac_look/kFxaaBody.glsl"`, `RAC_LOOK_FXAA_TEX` its `in_pic` clamp).
- **G2, the light data.** The light file's format (`sun`, `sun_rays`, `emit`, `emissive`, `material`, placed lights,
  `classes.txt`, sections), its reader and writer, the picking under the crosshair, the Lights tab in `rac::ui`. RAC1's
  files read the same; RAC3's too.
  Anya tunes RAC3's lighting and materials with the debug menu from 2026-12-22 (rac3 issue 20), as she did RAC1's: every RAC3
  light file she writes loads unchanged after G2 to G4 (or is converted without losing a value, checked by reading it back),
  and her Lights tab keeps working at every step.
  - **G2a, the reader and writer (2026-12-25)**: `rac/look/look.h`, RAC1's format as of its materials for the weapons
    (`pixel <roughness> <strength> [coat]`, `glow`; `leather` since), the mods' layers merged by key ([editor.md](editor.md), "The look").
    tests/look compares it with RAC1's own code on generated files and, with `-DLOOK_DATA=<rac1's data/lights>`, on RAC1's 19
    levels. No game uses it yet: RAC3 first, then RAC1 in place of its own.
  - **G2b, water that reacts (2026-12-25)**: module `water` and `rac/look/water_glsl.h` over the materials' water:
    [water.md](water.md). RAC1 first, as an option off by default.
- **G3, the Graphics page's model.** The rows, their file keys (RAC1's), the presets, Graphics: Original / Enhanced, what
  a row needs from the device (Metal, a GPU too weak). Each game keeps its page's look and only lists which rows it has.
- **G4, the lighting itself, one copy.** RAC1's lit shader parts (`sh_clip`, `sh_apply`, the points, the tiles, the
  materials) and its CPU side (cascades' boxes, the still maps kept between frames, the points chosen, the cube shadows)
  become the engine's, shared by `rac/scene` (N4b already has most) and by the MRPs through a thin adapter. RAC3 drops its
  2,600 lines. Done when RAC1 dev and RAC3 dev draw from the same sources.
  - **G4-1, the sun (2026-12-25).** What of it needs no graphics API: `rac/look/sun.h` (the sun from a PS2 level's light sets, whose
    layout RAC1 and RAC2 share, and its turning from a zone to the next), `cascades.h` (the three boxes, their snapping, which maps are
    drawn again), `shadow_glsl.h` (a pixel's share of the sun, and the colour it leaves). RAC1's shader text for it is still its own.
  - **G4-2, who casts (2026-12-26).** `rac/level/casters.h` and `gc_casters.h`: the level and its mobys, seen or not, from the engine's meshes
    (docs/native-level.md, "The sun's maps"). RAC2's, moved here; RAC3's next. Still to do: the maps of what never moves kept between frames.
  - **On the GS core (the MRP), 2026-12-25.** `GsRenderer::set_sun_rays` and `set_sun_shadows` (0 off .. 3 high; the variables `<prefix>SUN_RAYS`
    and `<prefix>SUN_SHADOWS` win). The game writes a marker where the solid 3D is all drawn: a `kScene` primitive whose `group` is `kLookMark` and a
    number. The core asks `Hooks::look_view` for that number's view, fog and sun, has the device draw the shadows there
    (`GsDevice::sun_shadows`) and the rays once the 3D is over, after the occlusion (`GsDevice::sun_rays`). What casts is the
    frame's own solid draws, `kGsPipeCast` in their pipeline's bits. A device without `GsCaps::rays` / `shadows` draws none: today only RAC2's own Vulkan
    device has them (its docs/mrp-sun.md), not the facade nor Metal. With both off nothing is asked, marked or drawn.
- **G5, the characters' look** (with the threads "Dare a Ratchet un pelo leggero" and "Provare l'illuminazione per
  pixel"): a hook in the object pass for a model's extra passes (fur's shells and fins after the opaque objects, its
  length and direction map per model) and a per-pixel lit variant of the object shaders (interpolated normals, the same
  lights and colours). Later, as its own row: the silhouette smoothed by tessellation (PN triangles), on the GPUs that
  have it. Their interfaces are agreed before the object renderer moves (section 4).
- **G6, materials, water, grass, reflections, texture packs, ambient particles; bloom and tone mapping, the sky** (new
  in all four games: none has them yet). RAC1's, into the engine after G4 (they
  run inside the lit shaders). RAC3 then needs the slot in its draws and its own tags; texture packs by hash need only
  the place a game decodes its textures.
  - **G4a and G6a, the shaders' text (2026-12-25)**: `rac/look/light_glsl.h` (the point lights, their aim, what glows, the
    normal between the vertices) and `rac/look/material_glsl.h` (metal, wet, puddle, lava, water, mud, quicksand, grass; glass since), with
    `rac/look/material_table.h` for the slots' table they read. RAC1's text: with no hook defined it is the same once
    preprocessed, in RAC1's 14 variants (OpenGL and Vulkan, world and mobys, with and without the light per pixel, ray tracing). A
    game defines a hook for each thing it does not have:

    | Hook | What is not there | What is drawn |
    |---|---|---|
    | `RAC_LOOK_NO_TILES` | the lights by screen tile (`uPtTiles`, `uPtVP`) | every pixel walks the list, at most 32 lights |
    | `RAC_LOOK_NO_AIM` | aimed lights (`uPtAim`, `uPtDown`) | every light shines all around |
    | `RAC_LOOK_BAKED` | the opposite: the list's first `uPtGame` lights are in the vertices' colours already (RAC3) | only what their shadows hide is taken off |
    | `RAC_LOOK_NO_SKY` | the grid of the roofs (`uMatSky`) | the rain's rings everywhere |
    | `RAC_LOOK_NO_PICTURE` | the last frame's picture and depth (`uSsr*`) | the sky's colour in the reflections, no shimmer over lava |

    A slot is a byte, 254 a level: `share_slots` gives the lines that look the same one between them (RAC1's fullest level: 279 lines
    with every class's, 122 slots).

    `kMatWaterSky` stands for the water's reflection where a game has none of its own. Still RAC1's: that reflection (the cube map,
    the planar view, ray tracing), the grass's shells (its vertex shader and its stencil pass), the last frame's picture kept, the
    sun's relighting (`sh_apply`: RAC3's has its own way without a key light), and the mobys' colours made again per pixel
    (`px_light`, over [the lights of a model](pixel-light.md)). tests/look/glsl_test.py compiles the bodies whole and with
    each hook.
- **G7, RAC2's MRP.** After G1 (the occlusion) it needs a pixel's world point and normal, then G4 and G6 as RAC3 did.
- **Later, on `rac/scene` only:** ray tracing, reflections by ray, what N4b lists as "still the game's".

## 4. To agree with the two threads before G5

What they proposed (2026-12-22): fur as an opt-in GLSL module `rac::fur`; the per-pixel lighting (branch `feat/pixel-lighting`
here and in rac1) as one beside it, which takes a unit normal, the three directional lights and the ambient, and gives the
colour with and without the key light (the pair the shadows need), for the shared character renderer to call. RAC1 tries
it behind its own switch in `mrp_moby_renderer.cpp` and `gen_vk_shaders.py`, then perhaps in the world's shaders (relit
today with the flat face's normal). That fits G4: the same function is what the object pass of `rac/scene` and the MRPs
call, so it lives under `src/rac/scene/shaders/` beside `material.glsl`, not in a module of its own. The character
shaders are not moved before this is agreed; G1 to G3 do not touch them.

- Where a model's normals come from (the game's, or smoothed by the engine at the level's load) and whether the
  smoothed ones are kept for the per-pixel lighting, the fur and the tessellation alike.
- The per-model data: a length and direction map for fur, its texture coordinates (the model's own) and who draws it.
- The object pass's order: opaque objects, then fur shells and fins, then what mixes, so the occlusion's stencil marks
  and the depth still hold.
- The cost on the 890M measured as N4b step 5 did: 2560x1440, runs a side in turns, the GPU's time.

## 5. Rules for every step

- Off in Graphics: Original, and RAC1's options keep their file keys and defaults.
- RAC1 first; RAC1's picture compared before and after on its levels (the shots of `tests/` and RAC1's own).
- No game data in the engine; each game's light files stay in its repository.
- No copy left behind: a game that takes a step drops its own version in the same change.
