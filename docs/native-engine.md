# The native engine: no emulation, no recompiled code

Plan, 2026-12-13 (branch `design/native`). Daino's order: first finish the engine, replacing everything that is still emulated
or recompiled with native code made for today's hardware; then attach the games and get the base games right; then multiplayer.
RAC1's multiplayer goes on in parallel. The measure is his mini PC's integrated GPU (Radeon 890M).

The target design is not new: it is the one Daino confirmed for RAC1 (rac1 `native/DESIGN.md`, sections 7 to 10:
`RenderSnapshot`, `UiDrawList`, `MobyPool`, `ClassRegistry`, IEEE floats, no `ee_memory`). This plan makes it the engine's, for
four games, and says who does what in which order.

## 1. What is still emulated or recompiled (13 December)

"Engine form" = the layer already lives in `rac::ps2` (docs/a5.md): shared, but still a model of the PS2's hardware.

| Layer | RAC1 | RAC3 | RAC2 | Deadlocked |
|---|---|---|---|---|
| Game logic | by hand (337k lines) | recompiled: 66 files, 1.5 GB; 9k lines by hand | recompiled: 367 files, 712 MB; 34k lines by hand | recompiled: 40 files, 819 MB; 4k lines by hand |
| Game state | PS2 memory layout; objects (stage 7b) in progress | PS2 memory | PS2 memory | PS2 memory |
| Float rules (`ps2_fpu`) | emulated | emulated | emulated | emulated |
| Vector unit programs | 18 generated files, as reference and fallback | engine form + by hand | own copy (4.9k lines) | own copy (3.6k lines) |
| What the renderer reads | PS2 draw lists (DMA chains); terrain, ties and shrubs already decided by host code | PS2 draw lists; the whole draw frame runs **twice** for a wide view | PS2 draw lists | PS2 draw lists |
| Graphics chip (GS) | replica as reference; 2D still read through its memory | replica inside every frame | replica on the GPU (`gs`, `gs_gpu`) inside every frame | the same family |
| Sound (IOP, 989snd) | engine form | engine form | own copy | own copy |
| Movies (IPU) | engine form over FFmpeg | engine form over FFmpeg | own copy | own copy |
| Kernel, disc, boot | stand-ins | engine form (real boot code runs) | own copy | own copy |

RAC1's other 4 generated files are skinning, drop shadows, world culling and world lighting.

## 2. What costs on the 890M

- **RAC3**, 3440x1440 wide: 34 to 42 fps. The wide view's own host work is 35 to 40 % of the game thread, the moby pass about
  30 %; the GPU takes about 19 ms. All of it comes from rebuilding a picture out of PS2 draw lists.
- **RAC2**, 5120x1440: the GPU is the limit, 15 to 22 ms.
- **RAC1**: the game's update is 1 to 3 ms; objects and world passes are the largest parts.
- Sound, movies and the kernel layer do not show in any of the profiles. They go for cleanliness, not for speed.

So the renderer's input comes first.

## 3. One dependency that sets the order

A PS2 layer can be deleted only when its last user is gone, and for RAC2, RAC3 and Deadlocked that user is their recompiled code.
"Engine first, games after" therefore means: **the engine builds and proves each native system now, with RAC1 as its first user**
(RAC1 has no recompiled logic left); each other game switches to it as soon as it can fill its input, and the old layer goes when
the last game has switched. The R5900 and VU interpreters are not shipped in the end but stay under `tests/` as the oracle that
ports are checked against.

## 4. The native systems, in order

| # | System | What it is | What it removes | Engine | First user, then |
|---|---|---|---|---|---|
| N1 | **Scene contract** (`rac/facade/scene.h`) | one read-only record per frame, drawn once per view: cameras, world instances, objects with their joints (first version); terrain with N2, sky, water, shadows and effects with N4, UI with N5. No PS2 address or packet in it | nothing yet | this thread | - |
| N2 | **World renderer** | terrain, ties, shrubs: geometry and colours in GPU buffers from the level's load; one culling pass that takes the real view (any aspect) and detail; instanced draws | double runs, `ee_journal`, the world's VU programs and chains | this thread | RAC1, RAC3 (its tie records are ready), RAC2 |
| N3 | **Object renderer** | joints computed once, skinning on the GPU, repeated rigid objects instanced | CPU skinning, the moby VU programs, `ee_copy` | this thread | RAC1, then RAC3, RAC2, Deadlocked |
| N4 | **Effects, sky, water, shadows** | world-space quads and strips, few draws | the effects' GIF packets | this thread | as N3 |
| N5 | **UI** (`UiDrawList`) | HUD, menus, text from atlases | the GS replica's last use in a frame | this thread; each game's menus are its own | RAC1 (stage 9), others as their menus are ported |
| N6 | **Objects and classes** (`MobyPool`, `ClassRegistry`) | typed host records instead of 0x100-byte PS2 ones | the PS2 layout of game state | lifted from RAC1's stage 7 | RAC1 thread, then ports |
| N7 | **Sound** (`rac::audio`) | native sequencer, voices, mixer, streams | IOP, SIF, 989snd's emulated side | this thread | RAC1, others |
| N8 | **Movies and files** | decoder to GPU texture, files from the asset folder | IPU, disc and SIF layers | this thread | RAC1, others |
| N9 | **Floats and memory** | IEEE floats with the original's divide rules where the game needs them | `ps2_fpu`, `ee_memory` | per game, last | RAC1 (stage 10) |

N2 and N3 help both the CPU (no chains, no second run) and the GPU (instancing, opaque first with early depth, fewer target
reads). N6 to N8 can run beside them.

**Game code** (rows "game logic") is the largest amount. It is ported in each game's thread, on RAC1's names where the
function is the same (about half of RAC1's ported functions have a counterpart in RAC3), and the shared ones move into the engine
once (DESIGN.md stages C and D; the camera is the first).

Every system takes players and views (`rac/core/views.h`) from its first version: split screen, co-op and online use the
same scene, one per view.

**Targets on the 890M**, quiet machine, Daino's own settings: RAC3 at 3440x1440 and RAC2 at 5120x1440 at a steady 60, with
the game thread under 8 ms and the GPU under 12 ms. These are goals; nothing in this plan has been measured yet.

## 5. Keeping the games working

- Each system is an opt-in module behind the game's switch, with three values: the old path, the native one, and **check** (both
  run and are compared). The old path stays the default until the check passes; then the default flips; then the old path goes.
- The "same object files" proof used so far cannot judge a new renderer. It stays for code that is only moved.
- A native picture may differ from the PS2's by rounding. The limit is written per system before its default flips: the centre of
  the picture against the old path within a small tolerance, no missing or extra object anywhere.
- Work lands on branches; no `main` is touched.

## 6. Lighter tests that see the bugs

| When | What runs | Aim |
|---|---|---|
| Every change | build, unit and facade tests, the system's check mode on recorded scenes, no game run | minutes |
| Every step of a system | short runs on two or three levels that use what changed, **at 16:9 and at 32:9**, comparing object lists (what was drawn) as well as pictures | under 15 minutes |
| Before a default flips or a branch merges | the long gate | once |

The long gates compare mostly with PS2 memory and with the port's own earlier pictures: a defect already in the reference passes,
and Daino found several by playing. Comparing the list of drawn objects with what the view should contain finds missing and
extra ones without judging pixels; effects and shadows still need pictures compared with the original's. The scene contract makes that list
cheap: it can be saved to a file and replayed without the game.

## 7. Who does what

This thread: N1 to N5, N7, N8 in the engine. RAC1's thread: stage 7 (N6), then filling the scene from its native records. RAC3's
thread: tie records (done to T3) into N2, then objects. RAC2's and Deadlocked's threads: their ports, and filling the scene as
passes become native. The online thread: unchanged, RAC1 first.

## 8. Built

**N1 and the decision half of N2, 2026-12-13.** `rac/facade/scene.h` (the contract) and the opt-in module `scene`:
`cull_world(level, view)` decides in one pass which terrain chunks, ties and shrubs a view draws, with which detail, morph and
fade, for any aspect, and groups them for instanced and indirect draws. No game uses it yet.

- `tests/scene/run.sh`: made-up levels, seconds. A wide view always contains the narrow one, drawn the same way; nothing with a
  point in the picture is left out.
- On real data, without running the game: 92 memory snapshots from 18 of RAC1's levels, each at the snapshot's own aspect and
  2.67 times wider, against a transcription of the decisions RAC1's renderer makes today (`static_frame_build`,
  `tfrag_decide`). 50,800 drawn things agree, with the same details and morphs. The differences: 74 ties and 167 terrain
  chunks that the original test keeps although their box is wholly outside the picture (their bounding sphere reaches the
  camera's plane), not drawn here; and 37 shrubs with a fade under 1/128, which the original's integers round to nothing.
- The original sends the chunks that cross the picture's edge near the camera to a separate clipping program. The GPU clips by
  itself, so here they are ordinary chunks; the comparison gives them the detail of their depth on both sides.
- (Run again on the version with the terrain's morph by vertex: the same numbers.) One pass took at most 26 microseconds on one core. This is the decision alone, not a frame.

**The drawing half of N2, first version, 2026-12-13.** `rac/scene/world_renderer.h` draws what `cull_world` chose on
`rac::gpu::Device`. A level's vertices, indices, placements and colours go to the GPU at its load; a frame sends the colours that
changed and 24 bytes for each thing drawn (the wind leans a thing there, from a smooth clock, so it has no steps at any frame rate). Instances of one mesh are one draw. The depth is reversed floating point. The vertex
shader does the morph between details, the colours and the fog. A tie morphs as a whole; a terrain vertex by its own depth, to
the middle of two of the next detail's that may be on their way too, as the original's program does, so chunks of different
details meet without cracks.

- `tests/scene/run_gpu.sh`: the pixels of a made-up level, seconds, with Vulkan's validation layer, on the 890M and on the
  software device (llvmpipe) the gpu workflow uses.
- The fog is one value for a tie or a shrub and by vertex for the terrain; colours and fog go straight across the screen; a
  cutout's pixels under the threshold are mixed without writing depth (the GS's AFAIL RGB_ONLY), in a second draw: as the
  original's.
- On real data, without running the game: eight memory snapshots of five of RAC1's levels, their models, textures and colours
  converted by a scratch tool, drawn on the 890M. The pictures show the levels' terrain, buildings and plants, whole to the eye.
- In RAC1 (its branch native/world-renderer, `RAC1_NATIVE_WORLD=check`, off by default), 2026-12-13: the game's level, mobys and
  camera converted each checked frame and drawn beside the game's own picture, six frames of levels 0, 3 and 8 on the 890M, 2560x720:
  the world's colours differ by 0.2 to 0.9 of 255 on average, the mobys' by 0.1 to 1.8; at most 0.07 % of the pixels have the world in
  one picture only. The plants the wind moves were still in the engine's.
- Not done: the same inside the game's frame; point lights and the enhanced lighting. No game uses it yet.

The world alone on the 890M, the same five levels, 600 frames each, GPU median: 1.1 to 1.5 ms at 3440x1440, 1.7 to 2.3 ms at
5120x1440, the worst frame 2.7 ms; choosing and recording 0.08 to 0.18 ms on one core.

**A frame worked out apart from its drawing, 2026-12-27.** `WorldRenderer::change` and `prepare` are what `begin_frame` and `draw` do on
the CPU alone: what changed in the level, and the 24 bytes of each thing drawn. A game with a slow main thread calls them on another one,
after `cull_world`, and hands the result to `draw`, which copies it; a game that does not has the same frame as before.

**What covers from the nearest on, 2026-12-27.** `WorldRenderer::near_first` gives a list another order for the passes that cover, in
bands of depth, so that a GPU whose time is its pixels' shades less of what ends up hidden. It is for the caller to ask for: a list
without it is drawn in the groups' order. `tests/scene/run_gpu.sh` has the same picture of as many draws both ways.

**Small things in plainer shapes, 2026-12-27.** `world_steps` takes corners out of a tie's or a shrub's mesh, each going to one next to it
with its triangles (half-edge collapses, the cheapest first enough), while every corner and edge's middle the mesh had stays within an
error of the triangles that are left, in space and on the texture. The error is always against the mesh itself, not the last step's, so it
does not add up. Eight steps, the first's error 1/128 of the thing's radius, each next one's twice that; a class says which it uses
(`WorldClass::steps`: a step that saves less than a quarter is not worth a draw of its own) and `View::detail_error` how much of a
pixel is allowed. What mirrors keeps its own shape (its mirror is drawn over it, at its depth), and what is on its way to another detail
too. Half a pixel on RAC1's second Veldin, from where its far side is seen: 948,000 triangles to 307,000, the Wii U's GPU 7.5 ms to 4.9 for the
world; 930 pixels of the 1080p picture differ. Working a level's shapes out takes 0.3 s on a PC, 4 s on one core of the console, beside the game.

**N3, first version, 2026-12-13.** `rac/scene/object_renderer.h`: `cull_objects` chooses a view's objects (its frustum, their
distances, the near or the far model) and `ObjectRenderer` draws them. The models go to the GPU once; a frame sends each object's
record (160 bytes: its place, three lights, the ambient one) and its joints once, whatever the number of views. The vertex
shader poses (up to three joints a vertex), places and lights. The objects of one model are one draw a texture, posed or not.
The objects that mix with what is behind come last, far to near, and hide their own far side. The pixel shaders are the world's.

- `tests/scene/run_gpu.sh` checks it on a made-up scene (lights, joints, far models, tinted parts, fades, two views, the fog,
  6,000 objects in one draw) on the 890M and on llvmpipe, with the validation layer.
- Not done: any game's real objects; reflecting parts; the game's own order among things that mix.

**N4, the shadows, first version, 2026-12-13.** `rac/scene/shadow_renderer.h` draws the games' own shadows, which are volumes: the
caster's outline carried along the light. `Shadows` in the scene contract holds their triangles in the world; three draws a frame
whatever their number (the faces that go in, those that come out, the darkening of the pixels left inside), and a stencil to count
in (`PipeKey::stencil`, `ImageKind::DepthStencil`). `tests/scene/run_gpu.sh` checks it on a wall, with both ways of the depth.

- Not done: an eye inside a volume (the near plane cuts the faces that go in, as in the games' own drawing); Metal's stencil.

**N4, the sky, first version, 2026-12-13.** `rac/scene/sky_renderer.h`: shells round the eye, each turned on its own, and stars that
face the view (`Sky` in the scene contract; a level's shells go to the GPU once, a frame sends its stars and a matrix a shell). It
lies as far as the depth goes and is drawn between what covers and what mixes (`WorldRenderer::draw`'s `between`), so only the
pixels where the sky is seen are shaded: the games draw it first, all of it, several layers of the whole screen.
`tests/scene/run_gpu.sh` checks it. The PS2 bent the sky's textures inside each triangle (Q = 1), which moves RAC1's clouds by up
to a dozen rows at 720: `SkyMeshes::flat` draws them so, for a game that wants its look; without it they are in perspective.

**N4, the effects, first version, 2026-12-14.** `rac/scene/effect_renderer.h`: `EffectQuad` in the scene contract is a flat thing in
the world with its own corners, turned to the view or not, or a line; it says itself at what depths it fades. A frame's are one
buffer and the shader makes their vertices. What adds light and what covers are the same blend (the colour by its alpha already), so
quads of both kinds keep their order in one draw; only a texture in another image ends it. `tests/scene/run_gpu.sh` checks it.

**N4, the surfaces, first version, 2026-12-14.** `rac/scene/surface_renderer.h`: `SurfaceBatch` in the scene contract is a run of
triangles in the world that the game moves by itself: seas, lava, flows, glows on the ground. Solid, covering and adding are one pipeline
(as the effects), the fog is the vertices' own, a texture may be on its way to another (a sea between two frames of its animation, mixed
in the shader and not written again every frame), and a batch may write the depth. Batches can be added between a frame's draws.

`gpu::Sampler::anisotropic` came with it: without it a surface seen at a slant is as blurred as its length asks, and the edges of
textures that do not repeat bleed into each other.

Next: RAC1's adapter (its level to `WorldLevel` and `WorldMeshes`, then its objects to `Object` and `ObjectMeshes`) behind its
switch, and the comparison there.

**Decided (Daino, 2026-12-13):** small rounding differences in the picture are accepted in every game, RAC3 included, as long as
nothing visible is missing or changed. A game's default still flips only when its check passes (section 5).

**N5, the interface, first version, 2026-12-14.** `rac/scene/ui_renderer.h`: `UiDrawList` in the scene contract is triangles on a sheet of
the interface's own units. The sheet is as high as the view and keeps its shape in the middle; a batch may belong to the left or the right
side, and then goes as far towards it as the list says, or fill the view from side to side. Four mixes, a clip that moves with its batch,
a cell a vertex (a glyph that does not take its neighbour's pixels). A batch may stand among the depths
of the picture: hidden by what is nearer, hiding what comes after it. A list is drawn over any part of the target, one for each view.
`tests/scene/run_gpu.sh` checks it in a wide view, a narrow one and a corner.

- A vertex may say how near it is (`UiVertex::over`): its texture is then in perspective, its colour straight across, as the PS2's.
- RAC1 gives it its HUD, menus, panels drawn into a texture first, and the models turning in them (`RAC1_NATIVE_UI=1`, off by default).
- Not done: what reads the picture behind it. And this replaces the drawing alone: RAC1's 2D textures still come out of the model of
  the GS's memory, which stays in a frame until they are taken from where the game uploads them, a step of its own.

**N4b, the enhanced lighting: the plan, 2026-12-14 (steps 1 to 5 done the same day, in RAC1 behind switches that are off).** RAC1's is our own code, about 11,800 lines in its tree. It falls
into four parts, and only the first is the engine's to take over:

- **Inside the renderers (the engine's):** the sun's cascades, cast and received; the world's colour with the key light's share taken off and
  put back from the sun's side (`colour + w * (K(n, sun) * v - K(n, key))`); an object's colour with and without its key light; point lights
  per pixel, sorted into tiles; the textures that glow. One lighting record in the scene contract, which a game fills or leaves empty: empty,
  nothing changes.
- **On the finished picture:** ambient occlusion and the sun's rays. They read the frame's depth, which the engine writes as the game's
  renderer does: they stay as they are until the record is there. The occlusion wants the objects marked in the stencil.
- **Data and editors:** a level's lights, the sun's and the interiors' files, the search for lamps. They stay in the game and fill the record.
- **Later:** ray tracing, reflections, grass, ambient particles. With one of them on the game draws the world, and says so.

Order, each with its own check: (1) the record with the sun's weight at 0 must give the same picture as none; (2) receiving, from the cascades
the game draws today; (3) point lights and what glows; (4) casting from the engine's own meshes, which must include what is out of the view;
(5) the speed on the 890M, several runs a side. To mind: while the point lights are per pixel the world's colours must not carry them too
(`mrp_lighting_points_freeze`), and there are no drop shadows with this lighting on.

Step 1, 2026-12-14, in the engine alone: `SunLight` in the scene contract (the sun, the key light the level's colours were made with, the
weight), `WorldRenderer::set_light`, the world's shaders compiled a second time with LIT (`rac/scene/light.h` lists them). The shaders of a
frame without it compile to the same bytes as before. `tests/scene/run_gpu.sh`: a sun of no weight, and one where the key light was, give
the same picture from three views (byte for byte on llvmpipe; on the 890M under 1 % of the bytes are one step of 255 apart); a turned one the colours worked out by hand. No game fills the record yet, and RAC1
still draws the world itself with this lighting on: without the shadows, the point lights and what glows the engine's would lack them.

Step 2, the same day, the engine's side: the sun's shadows received by the world and the objects, from up to three cascades the game hands
over (`SunLight::cascades`, their image to `set_light`). The filter, the offsets and the band between two cascades are RAC1's. An object's
first light is its key light: a shadow hides that one alone. The device has a new image kind (`DepthLayers`) and a comparing sampler,
both through the binding `frame1` already had, so no pipeline's layout changed. Vulkan only: Metal says no (`Caps::shadow_maps`).
Checked on a made-up map (`tests/scene/run_gpu.sh`). To do: RAC1's adapter filling the record from its own cascades, then the
comparison in the game.

Step 2 in RAC1, the same day: its adapter fills the record (`RAC1_NATIVE_LIGHTING=1`, off). Compared with the game's own picture on its levels
2 and 4, the sun changes 10 to 62 % of the world's pixels and at most 0.1 % are apart because of it.

Step 3a, the same day, the engine's side: `PointLight` in the scene contract, up to 128 a frame, handed to `set_light`. The falloff, the pool
below a ceiling's lamp and the cone are RAC1's. Each view sorts them into its own 32 x 18 tiles (`light.h`), so a split screen needs nothing
more. An object leaves out those it already has among its three (`on_objects`). They have no shadows of their own: a game that wants those
(`RAC1_POINT_SHADOWS`) still draws itself. 
Step 3b, the same day, the engine's side: what shines by itself (`Glow`), by a texture's layer (`Texture::first_glow` and the layer, in the
table `set_light` is given): no darker than the level's own colours make it, times a strength, from a brightness on. A game whose marks are
by class, as RAC1's objects', gives the marked texture a layer of its own.
In RAC1, the same day: the point lights and what glows compared on its levels 2, 5 and 6, at most 0.05 % of the world's pixels apart because
of the lighting. Two things were apart beyond that. A lamp's beam over its glass on level 2: the model's parts must be drawn in their order
(`kObjectInOrder`). A rock at the screen's edge on level 0: the game's fault, its clipping program adds the point light to vertex colours that
already have it.

Step 4, the same day, the engine's side: the sun's maps drawn from the engine's own meshes. `CastView` is a map's box; `cull_casters` says what
reaches it, in view or not (a thing the view draws casts in the shape it is drawn in, another by its distance, a shrub whole: RAC1's rules);
`cast` of both renderers draws the depths alone, `rac/scene/cast.h` has the shaders' list and the same map as its readers want it. Into
another renderer's rendering, or a layer of the device's own (`Device::begin_depth`), which the games without cascades will need. Vulkan
alone: Metal says no to both. `tests/scene/run_gpu.sh` casts and then receives: a thing behind the eye, a cutout, the terrain's moving vertices,
an object. Who chooses the boxes, and keeps the still maps from frame to frame, is the game for now.

Step 4 in RAC1, the same day (`RAC1_NATIVE_CAST=1` beside `RAC1_NATIVE_LIGHTING=1`): the engine draws the game's cascades, the game still
chooses the boxes and keeps the still maps. Nine pictures on three levels (four of them, on levels 0 and 2, where shadows show) against the
game's maps: no pixel over 16 of 255. The game leaves out the shadow of a tie whose zone is not seen; the engine does not.

Step 5, the speed on the 890M, 2560x1440, three runs a side in turns, the mean of frames 601 to 1800. The surface detail, the occlusion, the
sun's rays, grass and particles were off:

| | level 0, frame | GPU | level 3, frame | GPU |
|---|---|---|---|---|
| the game draws | 5.97 ms | 4.30 | 7.37 ms | 5.90 |
| the engine, the game's shadow maps | 3.86 | 2.27 | 5.60 | 3.77 |
| the engine, its own shadow maps | 3.38 | 2.12 | 5.13 | 3.52 |

At these settings at most 0.55 % of the pixels are over 16 from the game's picture, mostly edges; a few far lamps on level 3 are not explained.
Since then, the same day: the occlusion's marks in the stencil; a fading object is one layer (its depth first, then its colour; what hides
is each object's own threshold, `Object::covers_from`); the materials of RAC1's light files, metal, wet, lava and mud (`Glow::material`,
material.glsl). The materials against the game's, 1280x720, levels 0, 2, 3, 6 and 7, five pictures each: at most 1.00 % of the pixels more
than 16 of 255 apart and 0.14 % more than 48, thin edges of leaves and shadows; without the materials the same pictures are up to 30 %
apart. No validation error. Their cost on the 890M, 2560x1440, two runs a side in turns, frames 601 to 1800, the GPU's time (other work was
on the machine, so the whole frame's time says less):

| GPU | level 0, without | with materials | level 3, without | with materials |
|---|---|---|---|---|
| the game draws | 4.16 ms | 4.97 | 5.88 ms | 7.17 |
| the engine, its own shadow maps | 2.31 | 2.82 | 3.82 | 4.67 |

A picture another one uses, the same day: a view may have a cut (`View::cut`: nothing is drawn under a plane), leave the light out (`plain`)
and write into its alpha what it covers (`covers`), which is what water asks of its mirror and of the faces of a cube map. `CutShader` are the
vertex shaders with a clip distance, given once (`set_cut`); every other view's are the same bytes as before. A mirrored view, its axes the
other hand, turns what is seen from behind over. `tests/scene/run_gpu.sh`: each kind of surface, as it is and turned over.

Still the game's, each refused with its reason printed once: the points' own shadows, the grass, Surface Detail High's mirror and lava
shimmer, the seas and lava of the effects' program while the lighting is on, ray tracing, reflections, the ambient particles.

**N7, the sound, first step, 2026-12-14.** The player was never recompiled code: each game has its own copy of OpenGOAL's 989snd, four
copies that went apart. `src/rac/sound` (module `sound`, opt-in) is one, from rac1's and rac3's. A game plays every sound twice: one
player answers it, on its own time, the other is heard and goes on through a load. The first made a whole mix for nobody;
`Player::Advance` lets its sounds go by instead.

- `tests/sound/run.sh`, with no game run: 40 s of a random script on each of rac1's 20 banks and 99 of rac3's (by each one's rules).
  The answers and the sound are those of the game's own copy, sample for sample, and the answers the same heard or not. 1/60 s costs
  130 us heard and 26 us not (rac1's banks, at most about 40 sounds at once, on a busy machine).
- Four more banks on rac3's disc, each the size of the one before it, do not play in either copy.
- **rac2's and Deadlocked's, 2026-12-14.** Deadlocked's driver goes by RAC3's rules (`SetGroupCurve`, the duckers): 253 banks from its
  disc, the same answers and the same sound as its own copy. RAC2's own rule is the SPU2's 48 voices: a tone with none free takes
  another's or does not play, and its 52 sound slots count on it (`Player::SetVoiceLimit(48)`; the default is no limit, as before).
  85 banks, the same answers as its own copy, voices sounding included, two of them at the limit. (Banks found by their header
  in the discs' plain bytes: those inside a level's compressed data are not among them, in any of the four games.) The sound itself is not the same:
  that copy is the oldest, with no reverb, no noise tones and a master volume that upstream read at half; the engine's is louder.
  Its streams and films need no change: their volumes are the SPU2's already (register / 0x4000, as RAC3's), so it was the effects
  that were 6 dB low beside them.
- For RAC2 the thread that renders beside the game's calls `snd::RandUseGame()`, and so does the game's: one generator, in place of
  `RandShare`.
- **To take it:** `tests/build/rac2/sound.patch` (on rac2 `e275036`) and `tests/build/deadlocked/sound.patch` (on Deadlocked `e8bd894`), with an
  engine from `5fe3ba3` on. Their sound files compile against the module; neither game was built whole or run with it.
- **The streams, 2026-12-15.** Music and speech were four copies too (`snd989_stream.cpp`), each reading the disc's image a sector at a
  time on the thread that mixes or answers. `rac/sound/streams.h` (same module) is one: `Streams` plays the VAGs on a `snd::Player`'s voices, a
  `Reader` has their bytes ready from a thread of its own, one for all of a game's players. Who plays waits for the disc at a start, or
  when the disc is late: so the answers and the sound do not depend on its speed, as before.
  - `tests/sound/streams.sh` sends the same random commands to it and to the game's copy (rac1's and rac3's forms, RAC2's own file, rac3's
    for Deadlocked): 10 minutes of sound a seed, three seeds a game, with the VAGs of the four American discs. Every answer is the
    same, times included, and every sample, in stereo and on six speakers, also with a disc 2 or 3 ms late at times. No error of the
    thread or address sanitizer.
  - Not the same on purpose: RAC2's speech goes to the centre speaker where there is one (its copy knows two speakers).
    Kept as it was: a queued VAG of another rate is heard at the one before's until something applies the stream's volume.
  - It costs what the copies did (about 4 us a 1/60 s) when the disc's image is in the system's memory. With a slow one the reads are
    off the caller's thread, but a play still waits for its first 20 KB; a game that knows what comes calls `Reader::will_need`.
  - **To take it:** one `Reader` on the game's disc, a `Streams` for each `snd::Player` with `kRac1Streams`, `kRac2Streams` or `kRac3Streams`
    (Deadlocked's too). `Streams::command` takes the stream commands by their numbers; the game keeps its reads (0x00, 0x36, 0x37, 0x38),
    calls `group_volume` after 0x09 and the duckers (RAC1: when the volume changed), `update` where it called `snd989_stream_update`, and `gain(127,
    0, 5)` for a movie's sound. The Reader calls `read` on its thread: RAC2's and the others' `disc_read` must bear that, or it is given
    a file of its own.
- Next: the commands without the mailbox (SIF's batches of words).

**N8, the movies, 2026-12-15.** Each game plays them with its own copy of one stand-in, made round the PS2's disc, IPU and SPU2 (`movie_hw`):
the whole file in memory, the pictures decoded and their colours made on the game's thread, then handed on as RGBA (RAC2 even through the
model of the GS). `rac/movie/movie.h` (module `movie`, opt-in) is one native player, and `rac/scene/movie_renderer.h` draws its pictures.

- A `Source` is bytes from anywhere: a file, a part of a disc's image (`file_source`), a game's own reader. A thread of the movie's reads
  as it goes and keeps four pictures ready. The game asks for the picture due at a time (`at`) or the next (`next`), and takes the sound.
- The GPU makes the colours, once a picture, in the same integers as the IPU. `to_rgba` is the same on the CPU, for a game that draws on
  them or has no `rac::gpu::Device`.
- FFmpeg's libavcodec as today: the game's target `ffmpeg_avcodec`. Without it `open` says why, and the game skips the movie.
- `tests/movie/run.sh` plays every movie of a disc with it and with the stand-in (rac1's form). The four American discs and RAC1's
  Japanese one, 232 movies, 330,356 pictures: all the same to the byte, the sound to the sample, the last time codes too, and the GPU's colours
  in one picture of 97 (on llvmpipe, no validation error). Each disc's first movie: its tracks, whole. No error of the thread or address
  sanitizer on two of RAC1's, left halfway, cut short or with a read that fails.
- On the game's thread the stand-in's pictures cost 1.1 to 1.3 ms each there (two cores of a busy machine); handing one to the GPU under
  0.2 ms. On the 890M (RADV, six of RAC1's movies, 61 pictures handed over) 0.67 ms before and 0.04 now,
  nine in ten under 0.06; the first one takes 5 ms, its pipeline made then. The GPU's own time was not measured. The decoding is on the movie's thread now, so `at` only waits when it is behind.

| To take it | |
|---|---|
| the module | `movie` in `RAC_GAME_OPT_IN`, `ffmpeg_avcodec` made before the engine (RAC2 and Deadlocked link libavcodec directly today) |
| open | `file_source(iso, lba * 2048, bytes)`, or a `Source` on the game's disc reader: `read` runs on the movie's thread. Another disc's voices: `Options::sound` |
| the time | RAC1 counts its frames, RAC3 and Deadlocked their vblanks, RAC2 the sound its device has played: that over the rate is `at`'s |
| the sound | `sound` gives what `movie_hw_audio_take` gave; the gains (`snd989_movie_gain`) stay the game's |
| the picture | `begin_frame`, `picture` when `at` gave another one, then `draw(movie_area(w, h))` in the rendering. RAC2 shows its 416 lines among 448: shape 4 / 3 * 448 / 416 |
| the text | RAC1's subtitles and RAC2's (the game's own, over the GS's picture) go over it in a `UiDrawList`; until then RAC1 can draw on `to_rgba`'s |
| the setup | `sound_tracks`, `sound_track`, `last_time_code` |

No game uses it yet. Not done: a decoder without FFmpeg (RAC1's Wii U has one); Metal's shaders, as for the other renderers.
The "files" half of N8: each game still reads its own disc's image through its model of the disc.
**The disc's file system, 2026-12-18.** `rac/io/iso9660.h` (module `io`, header only) is one reader of the image's ISO 9660 tree and of
SYSTEM.CNF, in place of rac1's setup's (`src/setup/iso_extract.cpp`), rac2's (`src/formats/iso9660.cpp`) and Deadlocked's boot file
(`runtime/kernel/disc.cpp`). `IsoImage::open` takes a path (positional reads, any thread) or bytes already mapped; `find` and `read_file`
by the disc's names, `directories`, `root_names`, `boot_file`, `version`. A damaged table is refused with where it is.
- `tests/io` (no game data): its own made-up images, damaged ones too; with the address and undefined sanitizers.
- `tests/io/compare.sh` against the games' own readers, built from their sources: rac1's four discs (the August 2002 beta too), rac2's
  three, rac3's two and Deadlocked's: every file of the tree, the root, SYSTEM.CNF's boot file and version, a megabyte read both ways.
  All the same. Two differences on purpose: rac1's root list has the "." and ".." records (no caller looks at them), and its find
  answers for a directory too (here `directories()` says that).
- **To take it:** the game's own reader goes, its calls become `IsoImage`'s. A movie's `file_source(iso, file->offset(), file->size)`.
- In the engine, ps2 group `disc=rac3` (RAC3 and Deadlocked) reads SYSTEM.CNF through it (the same boot file on their three discs).
  `disc=rac1` keeps its own: it reads through `disc_read`, the mods' sectors over the image's.
