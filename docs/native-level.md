# A game's levels on the native world renderer

The renderers of `rac::scene` take plain data and know no game ([native-engine.md](native-engine.md)). `rac::level` (opt-in) makes that
data from the tables Ratchet & Clank 2, 3 and Deadlocked keep in memory: ties, shrubs and ground, with their textures, colours, far
pictures, zones, fog and camera. A game gives addresses and calls; it writes no mesh code. Its mobys (`gc_mobys.h`), sky (`gc_sky.h`) and particles (`gc_particles.h`) too. The other effects stay the game's. Ratchet & Clank 1 has its own adapter (its records are others).

## What a game does

1. `RAC_GAME_MODULES` with `scene formats level`; after the engine's `add_subdirectory`, `rac_engine_scene_shaders(<glslc>)` and
   `rac::scene_shaders` linked. The device's table gets `scene_shaders(first)` after the game's own shaders (`rac/scene/shaders.h`).
2. A `GcTables` (`rac/level/gc_level.h`) for the level that is loaded: the addresses of the variables, below.
3. At a level's start (`is_other()` says so), on the game's thread: a `GcSource`, then `GcLevel::load`.
   - The textures: the level's own, decoded, by kind (terrain, ties, shrubs, in the file's order).
   - The names, which classes use which: `names_of`, from the disc's `LevelCore` or from `world.mrpw`. **Not from memory**: the load
     writes GS addresses over them.
   - `far_pictures`, from the GS's 4 MB once the level's textures are uploaded.
   - `false`: the level is the game's to draw. `left_out` names the classes that could not be read: say so in the log.
4. Every frame, on the game's thread, after the tie lighting: `refresh`, `read_lit` (RAC2: see below), `colours.update`, `read_view`,
   `cull_world(level.world(), view, list)`, `leave_unlit(list)`, then a `WorldFrame` into `WorldFrames::put(frame, level)`.
5. On the drawing thread: `WorldFrames::take(id)`; outside a rendering `LevelDrawer::begin_frame`; inside one, where the game's world
   passes are, `LevelDrawer::draw`.

### Ties the game moves

Some buildings turn or go up and down after the load: the game writes over their 0x40 bytes at `tie_places` (RAC2's Maktar has 341 to
348 of them). `refresh` sees which changed, in their matrix or their sphere, and the drawing has to be told:

- the game's thread: `frames.put(std::move(frame), level)`, **not** `put(frame, level.colours)`, which tells of colours alone;
- the drawing's: `drawer.begin_frame(slot, model, taken->relit(), wind, error, taken->moved)`.

`LevelModel` keeps the places of the load; `GcLevel::placements` and `GcLevel::world()` have them as they are now. A frame that is never
drawn loses nothing. Only the ties: shrubs and ground stay where the load put them.

## Mobys

1. At the level's start: `moby_sources` from the disc's core, plus the armors and gadgets (`read_moby_mesh`, `read_moby_class`) under
   names of the game's choice, their textures after the level's in `OwnTextures::of[kMobys]`; then `make_moby_models`.
2. Every frame, for each moby the game draws: its skinning record gives the light rows (+0x40) and the parts (+0xc0). All the class's
   high or low packets: `Class::high` or `low`; otherwise one object a part, from `Class::pieces`. `moby_object` makes the object.
3. The pose is the game's, taken when a record is posed: one 4 x 4 matrix a joint, from the scratchpad. The skinning and the moby
   program are then not run for that moby.
4. `cull_objects`, then `MobyDrawer::begin_frame` and `draw`, after the world.

Left to the game for now: a class with `plain` set (what mirrors, pictures the game makes), the metal packets, the classes whose mesh is
in another file and was not added, and the mobys drawn in another pass than the world's.

## The sky

At the level's start, from the disc (the game writes over its textures' records): `read_sky` and `read_sky_textures` at the core's
`sky`, then `make_sky`. Every frame, after the game has turned the shells, `sky_parts(memory, the sky's address)`; RAC2 keeps the angles
elsewhere, three floats a shell, for `sky_part`, and its shells' headers are `SkyLayout::Rac2`. `SkyDrawer::draw` goes in
`LevelDrawer::draw`'s `between`. RAC3: the sky's address is in 0x1e0e70 (level 1), 0x1df7f0 (level 2).
Level 33 of RAC3 has 798 triangles whose texture is 255: the game draws them with the last texture it had set; here they are left out.

## What ties mirror

A packet with a nonzero +0x0b in its entry is drawn a second time over itself: another of the class's textures, looked up by the
vertices' normals, its light added as much as the alpha the first time left (`Cs x Ad + Cd`; a few by a constant). In RAC2 some
pictures take the place of what the first time drew (`ShineRange::replaces`): level 10's, ALPHA 0xa8, and what moves in the pipes of
level 26, ALPHA 0x20. The first time covers
whatever its alpha is (its ALPHA gives the source as it is): the alpha there only says how much is mirrored, so it is never a cutout.

`MeshBuilder::shine` makes it, `LevelDrawer` loads it, and the world's renderer draws it once it has the shaders:
`drawer.renderer().set_shine(scene_shader_ids(first).shine)`. Without that call nothing mirrors. (The shaders' ids grew by two at
the end: what a game puts after them starts at `scene_shader_ids(first).end`.) One draw more for each thing that does,
at the same depth, with both textures: the target's alpha is neither needed nor touched.

| How (+0x0e of the entry) | Where in the picture | Packets |
|---|---|---|
| 2, RAC3 and Deadlocked | the way from the eye to the thing's place, turned back by the normal, in the view: 0.5 + 0.3 x | 3050; 1979 |
| 4, RAC3 | the way from the eye to the vertex, in the thing's axes, the whole sphere in a disc of 0.48 | 4 |
| neither, RAC3 | its own places, moved by a matrix (below) | 93: 7 classes of levels 7, 8 and 27 |
| 1, RAC2 | the normal in the view, by two floats at `GcTables::tie_mirror` (level 1: 1ad3f0) | not counted |

RAC2's checked on level 22: the matrix is the one the game's code uses, `(normal in the view) x 0.48 + 0.5`.

**A tie may only add its light** (`Cs x FIX + Cd`, ALPHA 0x68: the fronts of level 22's towers, half of theirs over the lit panels behind;
or `Cs x As + Cd`, 0x48: the screens of level 9's buildings):
`TextureUse::adds`, then `scene::Surface::Add`. It is drawn after all that covers and before what mirrors, and writes its depth when its texture
is opaque (`Range::hides`): under the pass's AREF the GS writes the colour alone, and the water drawn after level 9's panels covers them.

Checked: every normal's length on every level, and on level 2 of RAC3 how much light a window gets (the game's shot 114 137 87, the
engine's 108 136 84, without 80 105 57).

**The places in the picture are the game's.** A dump of level 2 in play has what the game's code worked out for its packets: 61 packets of
28 things (classes 41 and 50), 2702 vertices, the same as the formula's to 0.0007, from 0.2 to 0.8 across the picture.

RAC3's own renderer did not show it in that frame: a bug of the game's, found there. Its original program's picture has the two bright spots.

### Pictures that move

A packet's places in its textures, the first time or the second, can go by one of 16 matrices the game's code changes: u x its first row
+ v x its second + its last. `GcTables::tie_matrices` is the address of the table's pointer. The table of colours then starts with a copy
of the matrices, which `colours.update` keeps up as it does the shrubs' colours: nothing else to call, no draw more. With the address at 0
the first time's pictures stay still and the second's are not drawn (`MeshBuilder::still` counts both).

Used the second time by RAC3 (above), the first time by Deadlocked: 23 classes of levels 11, 14, 31, 34 and 51. RAC3's address is
1daaf0 on level 1, 1da9b0 on 2 and, by its level map, 1daa30 on 7, 1da970 on 8, 1daa70 on 27. Deadlocked's is not known yet.
RAC2's, read in the code only: 1ad3d0 on level 1.

Checked with level 1's dump changed to use a matrix: by the identity the picture is the same to the bit, by whole textures too where they
repeat. No dump of a level that really uses them has been tried.

**RAC2 must set `tie_mirror`**: it is also what says the entries are RAC2's, whose bits mean other things. Read with no RAC2 data so far.

**A game hides a shrub with its colours**: all 24 alphas at 0 (RAC2's signs and pylons once broken: 12 of level 22's 290 in its giant
fight, none on levels 0 and 14). Such a one, or one whose record's +0x16 has bit 1, is in no zone group: neither drawn nor cast.

**RAC2 sets `shrub_cutout` to 0.25**: its shrubs' pass tests alpha >= 0x20 of 0x80 (TEST 5320b: under it the colour alone is written), and
what it draws later, its ground included, covers the pixels that left no depth. With the renderer's own 0.75 the thin lines of level 2's
floor panel lost their edges: 7,460 pixels of 1280x720 off by more than 32, 5 with 0.25 (2026-12-16, 890M, shrubs alone by the engine).

## Particles

`particle_textures` from the disc's core at the level's start; every frame `read_particles` from the game's pool, then
`ParticleDrawer`, after the mobys. The records, their sizes and their fades are RAC1's, read in RAC3's own pass (0x45e810 in level 1).
Deadlocked's pass
(0x5bec98) is RAC3's instruction for instruction; RAC2's (0x325b58) has the same records, but not the longer range of a far field of 15:
`far_15` is false there. Read in the code only: no memory of RAC2 or Deadlocked with a live particle has been tried.

| | RAC3 level 1 | RAC3 level 2 | RAC2 level 1 | Deadlocked level 1 |
|---|---|---|---|---|
| pool | 0x1e02f8 | 0x1dec78 | 0x1b2770 | 0x222e08 |
| last | 0x1e0300 | 0x1dec80 | 0x1b2778 | 0x222e10 |
| far | 0x1e0308 | 0x1dec88 | 0x1b2780 | 0x222e18 |
| sine | 0x2bfda0 | 0x2bd960 | 0x25fc10 | 0x3b5c50 |

Deadlocked's sky is probably at the pointer 0x223630 (its `mrp_addresses.md`: the level pointer, RAC3's 0x1e0e70); not tried.

`view.depth` and `view.near_z` must give the depths of what else is drawn in the picture. On the GS's facade device
(`gs_hooks.h SceneTarget`): reversed, `near_z = target.near_z / w_scale`, with `w_scale` the GS's w over the depth in the view.

The gain is only there when the game's own passes are **not** run: their chains not made, their VU work and their draws left out.
Keep the old path behind the switch, and compare the two pictures before changing the default.

### Round shadows and single quads (RAC3)

`rac/level/gc_quads.h`. The pass 0x402830 draws a list the game fills every frame, the round shadows under things: `read_shadows`, put
before the particles in what `ParticleDrawer::begin_frame` is given. It draws each with 0x405a58, which 76 other places of level 1's code
call too: `read_quad` in a hook on it (a0 the record, a1 the placement or 0) makes the quad, or says it is the game's to draw.
Their textures are the **effects'** bank, not the particles': `particle_textures` has them after the particles', `QuadTables::set_textures`
says from where.

| | level 1 | level 2 |
|---|---|---|
| `shadow_count` | 1dfa60 | 1de3e0 |
| `shadows` | 1e8d00 | 1e75c0 |
| `textures` | 1e7d00 | by the level map |

Checked on level 1: the 105 records of textures are the disc's, and shadows written into the dump by hand come out round and lie on the
ground. Neither dump has a live one, `read_quad` has not been run on a real call, and the fog goes by quad where the game's goes by corner.

### The sea (RAC3)

`rac/level/gc_sea.h`. Twelve levels have the code (2, 4, 5, 9, 12, 14, 17, 18, 19, 20, 22, 29): a moby whose draw function makes a fan of
vertices to the horizon with a VU1 program of its own. Here the fan is made for the view it is given, so any shape of picture is covered.

- Hook the function (level 2's 0x310500, a0 the moby) and do not run it: `read_sea` with *(moby + 0x68). Or `find_sea`, from the game's list
  of what it draws between the ties and the shrubs.
- `SeaDrawer::begin_frame` with the particles' textures (what it mirrors is the effects' number 100 + the moby's), `draw` after what
  covers and before what mixes.

| `SeaTables` | level 2 | |
|---|---|---|
| `waves` | 26ec00 | eight of 0x1c bytes |
| `clock` | 1de540 | level 1's 0x1dfbc0 |
| `shade` | 1e0154 | |
| `draw_count`, `draws`, `draw_mobys`, `function` | 1de390, 1e71c0, 1e72c0, 310500 | for `find_sea` |

**A bug in RAC3 to mind when comparing:** the generated code of that function does not know the jump table at 0x310964 (nor the one at
0x31117c), so what follows runs without its floating point registers: the time is 0 and **the water stands still**, with no shade.
The same in all twelve levels. Here it moves, as the original's code says.
RAC3's generator has a fix since 15 December 2026, not yet seen running: builds and dumps from before it have the still water.

Checked: the eight waves' heights and phases at the fan's first point are the game's packet's, at time 0 (at most 0.0003
radians off); the water's colour in two pictures of one place, not the same view to the pixel, 3 to 8 of 255 apart; `tests/level/sea.cpp`
(every `run.sh`): no water without sea in 216 views. Not checked: the moving water against the original's, the bottom's picture and
its shade (level 2's is covered by what it mirrors), the other levels, a mirrored level (0x1d5477), the sea's own time on a GPU.

### Pools of lava and sludge (RAC3)

`rac/level/gc_pools.h`. A moby whose draw function (level 2's 0x3a10e8, a0 the moby) draws a flat strip of up to 64 points once in a
colour and then once for each of up to four pictures that move over it. Two by two, the first picture only writes the frame's alpha and
the second one adds its light (or takes it) by that alpha. Here that is one draw, whose shader puts the pictures together
(`SurfaceBatch::layers`); where each picture is another texture (+0x10 is 0), one draw a picture.

- Hook the function and do not run it: `read_pool` with the moby. Or `find_pools`, from the game's list. Both add to a list of vertices
  and one of batches: `SeaDrawer::begin_frame`'s last two arguments, with the sea or without.
- The function does two things besides drawing, which a hook has to do itself where the moby's data (+0x68) asks: if +0x90 is not 0 the
  pool goes up and down, and +0x94 is an angle that gets +0x9c degrees a frame (kept within half a turn, not while the game is paused:
  0x1d6694); if +0x98 is not -1, the first point's height goes to the water volume of that number, *(gp + 0x216c) + 0x100 x it + 0x18.

| `PoolTables` | level 2 | |
|---|---|---|
| `shapes` | 21c780 | the outlines' addresses |
| `sizes` | 1dc988 | |
| `scale` | 1ddce0 | 32 |
| `clock` | 1de540 | the sea's |
| `hero_state`, `fog_state`, `fog` | 1a71a4, 1c, 1d60f8 | |
| `draw_count`, `draws`, `draw_mobys`, `function` | 1de390, 1e71c0, 1e72c0, 3a10e8 | for `find_pools` |
| `later_count`, `later`, `later_mobys` | 1de388, 1e6dc0, 1e6ec0 | the game's list for after the shrubs, where the pools one sees through are |

Compared with the game's own picture on level 2, the two pools put before the camera and their data changed four ways: the place and the
pictures are the game's. Where they take light (+0x34 not 0: (Cd - Cs) Ad + Cd) the two differ on purpose: the game's renderer has no blend
factor 1 + Ad and leaves it 1 (its `gs_draw.cpp`, `blend_state`), so it only darkens; the engine's shader works the sum out.

### The sun's maps

A game draws, poses and sends only what its view takes. Shadows made from its draws then come and go as the camera turns, or as a thing passes
its draw distance. `casters.h` draws the level and its mobys into the maps from the engine's own meshes instead, whether the view sees them or not.

- **The models**, once a level: a `GcLevel` of its own through `make_casting` (what lets light through or gives its own is left out, the solid
  ranges of a mesh become one draw), the mobys' classes through `casting_mobys`.
- **A frame**, on the game's thread, only while `CastFrames::wanted()`: `GcLevel::refresh`; `GcMobyCasters::begin` before the mobys' pass, `drawn` and
  `posed` from the game's draw and pose observers during it, `put` after it; then `CastFrames::put`. While `ready()` is false the game's own draws of
  the world cast; from then on they need not.
- **The maps**, on the drawing's thread: `LevelCaster::begin` once a frame in the game's command buffer, then `draw` inside each map's rendering, which
  the game began (Vulkan, by `Device::begin_external` and `join_rendering`). The boxes are `look::CascadeFit`'s.
- **The kept maps** (`LevelCaster::keep`, before a cascade's rendering, then `draw` with its number): what never moves of the level is drawn once into a map
  1.25 times as wide, and each frame's map begins from it, in one draw, whatever stands in it. Both have the same texels and the boxes go by whole ones, so
  it is the same map as drawn whole, to the depths' rounding (`tests/casters/kept_test.cpp`). It is drawn again when the box has left it, when the eye went a tenth
  of the cascade's length (the details go by the distance), when something is hidden or shown, or moves for the first time. What the wind sways, what the game
  ever moved and the mobys are drawn every time. It costs 4 bytes a texel (a map of 2048: 25 MB) and pays where the level's triangles
  are the cost: a game asks for the cascades where measuring says so. One that keeps leaving soon is drawn less and less often, at least once in 31 maps.
- **Which mobys.** One the game drew this frame casts from the game's draws; if those lack what the clipping cut off (`MobyRules::clipped`: RAC2's do,
  RAC3's whole models do not), one across the view's edge is put here as well. The others stand in the pose they were last drawn with; one never drawn in
  that of another of its class, and until there is one, what has joints casts nothing. Hidden, faded and broken ones do not cast. A game whose
  mobys may wear another class's model (RAC3) says which by `MobyRules::wears`.
- **The game's own shadows** (`scene/own_shadows.h`): `drawn(true)` with every frame that has the sun's, `hidden()` in every pass of the game's. In RAC1, RAC2 and
  RAC3 the pass itself must still be called when the draw loop split its chain, with its count at 0: it closes the chain between the two halves.

### What is left to the game's path on purpose

The lens flare (0x3f4068) and the screen effects (0x3f4fe0) are a few quads the game places on the screen itself. RAC3's own timing
(its `native-plan.md`) has them, the shadows and the particles together at 0.04 to 0.05 ms of an 11.5 ms frame, so a native copy gains
nothing: draw them with the 2D. One thing to keep: the flare fades by reading the GS's depth back, so the native world has to be in that
depth (the `kScene` marker, docs/gs.md section 15), or the flare shows through walls.

## Ratchet & Clank 3

Checked on memory dumps of levels 1 and 2 (`tests/level`): classes and chunks equal to the disc's, names equal to `world.mrpw`'s,
placements inside the game's spheres. The addresses (level 1's overlay; another level's go through the game's level map):

| `GcTables` | level 1 | level 2 | | level 1 | level 2 |
| --- | --- | --- | --- | --- | --- |
| `tie_count` | 1e0f50 | 1df8d0 | `terrain` | 1e0f10 | 1df890 |
| `tie_classes` | 23c580 | 2395c0 | `terrain_count` | 1e0f14 | 1df894 |
| `tie_places` | 1e0f5c | 1df8dc | `terrain_lods` | 1e0f30 | 1df8b0 |
| `tie_most` | 1e0f94 | 1df914 | `terrain_most` | 1e0f40 | 1df8c0 |
| `tie_instances` | 1e0f54 | 1df8d4 | `zones` | 1ea8c0 | 1e7f00 |
| `tie_colours` | 1e0f64 | 1df8e4 | `camera` | 1e2900 | 1e11c0 |
| `shrub_count` | 1e0e40 | 1df7c0 | `projection` | 1e7600 | 1e5ec0 |
| `shrub_classes` | 2384f0 | 235530 | `fog_colour` (`fog_step` 4) | 1e7850 | 1e6110 |
| `shrub_places` | 1e0e50 | 1df7d0 | `fog_range` | 1e7828 | 1e60e8 |
| `shrub_colours` | 1e0e54 | 1df7d4 | `fog_clear` | 1e7838 | 1e60f8 |
| `shrub_most` | 1e0e58 | 1df7d8 | `shrub_corners` | 2eee60 | 2ec9e0 |

- The lit colours are in memory after the lighting, so `read_lit` is enough: no hook in the lighting itself.
- The frame is read once the world passes are done (`src/mrp/frame_hooks.h`, the pass observer) and drawn at the first of their marks
  (`mrp_world_draw_mark`); the other world marks then draw nothing.
- Still to settle in the game: the depth its marks share with the mobys and the effects, and the chains not being made.

## Ratchet & Clank 2

The same tables under the names of `image_table.h`. It has its own adapter for the ties (`src/native`), which this replaces:
`tie_mesh` by `MeshBuilder`, `tie_light` by `ColourTable`, `world_frames.h` by the engine's. What differs from RAC3:

- `tie_instances` stays 0: a class's +0x20 is the address of its first instance, not a number.
- The lit colours are only in the scratchpad while a tie is lit: keep the hook (`tie_lit`) and call `colours.light(tie_at(record), ...)`
  in place of `read_lit`.
- `fog_step` 1, `shrub_corners` is `depth_range1` + 0xd0.
- Shrubs and ground come with it. They have not been checked on a RAC2 dump: run the comparison first.

## Deadlocked

Its classes, ground, sky and particles are RAC3's, and so are the calls. Three things differ, and the game must say so:

- **The texels' order.** Set `LevelCore::texels = TexelOrder::Blocks` before any texture is decoded, and give `read_sky_textures` the same
  order. All its textures lie as the GS's memory has them, but for the third mip (from `gs_ram`), which is in rows. Read as RAC3's they come
  out as a fine grid of stripes. The game's own `src/formats/level_core.cpp` reads them in rows too.
- **The mobys' records.** Give `moby_object` `kDeadlockedMobys`: the scale is at +0x70 and the class's number at +0xbc.
- **The skinning records.** They start with 16 bytes, not 64: how many parts (two bytes), the moby's place in the list (two bytes), and for a
  posed one its joints' count and two addresses. The eight rows of light are at +0x10, the parts at +0x90; the next record is
  `0x10 + 16 * ((parts >> 1) + 9)` bytes on.

The addresses, of the two levels that were tried, found by the same code around their uses as in RAC3's level 1 (`fog_step` is 4):

| | level 1 | level 2 |
|---|---|---|
| `tie_count` | 0x223684 | 0x223104 |
| `tie_classes` | 0x34e640 | 0x34b1c0 |
| `tie_places` | 0x223690 | 0x223110 |
| `tie_most` | 0x2236d8 | 0x223158 |
| `tie_instances` | 0x223688 | 0x223108 |
| `tie_colours` | 0x223698 | 0x223118 |
| `shrub_count` | 0x2235f4 | 0x223074 |
| `shrub_classes` | 0x34bba0 | 0x348720 |
| `shrub_places` | 0x223604 | 0x223084 |
| `shrub_colours` | 0x223608 | 0x223088 |
| `shrub_most` | 0x22360c | 0x22308c |
| `shrub_corners` | 0x3b9cf0 | 0x3b28b0 |
| `terrain` | 0x223640 | 0x2230c0 |
| `terrain_count` | 0x223644 | 0x2230c4 |
| `terrain_lods` | 0x223660 | 0x2230e0 |
| `terrain_most` | 0x223670 | 0x2230f0 |
| `zones` | 0x243480 | 0x240000 |
| `camera` | 0x230080 | 0x22cc00 |
| `projection` | 0x23fe40 | 0x23c9c0 |
| `fog_colour` | 0x240090 | 0x23cc10 |
| `fog_range` | 0x240068 | 0x23cbe8 |
| `fog_clear` | 0x240078 | 0x23cbf8 |
| `mobys` | 0x222d14 | 0x222794 |
| `moby_ring` | 0x222bb0 | 0x222630 |
| `sky` | 0x223630 | 0x2230b0 |
| `particles` | 0x222e08 | 0x222888 |
| `particle_last` | 0x222e10 | 0x222890 |
| `particle_far` | 0x222e18 | 0x222898 |
| `particle_sine` | 0x3b5c50 | 0x3ae820 |
| `tie_matrices` | 0x2200f0 | 0x21ffb0 |
| `quad_textures` | 0x240940 | 0x23d4c0 |

Tried on two dumps in play (frame 9600): every class and chunk is the disc's (86 ties, 12 shrubs, 414 chunks; 62, 40, 612), the skies' shells
and the textures' records too, and the mobys' records are as many as the mobys drawn (66 and 7), each naming its own. The pictures were looked
at, not compared with the game's. Not tried: `tie_matrices` (no picture moves in those levels), a pose, the other levels' addresses. Round
shadows: RAC3's table was not found here. Some mobys (what is held in the hand) have no texture in the level's files and come out plain: leave
those with `plain` set to the game, as RAC3's.

## Checking

`tests/level/run.sh <game> <sources> <a build's _deps> <iso> <level> <memory dump> <tables> [<GPU> <picture.ppm>]` loads the level from
the dump, compares it with the disc and draws the frame outside the game.

- A game that keeps the colours it lit leaves in the dump only what that frame lit: big ties seem missing (`leave_unlit`).
  `LEVEL_UNLIT=1` draws them too, in the colours of no light.
- For a chunk, tie or shrub reaching the near plane, the `NEAR` variants of `world.vert` read a triangle's three indices and
  clip it at `View::near_z` in view units, before the divide. They interpolate colour and fog along the cut edges, then straight
  across the screen. A tie or shrub gives at most two triangles. For ground crossing the near plane the original also cuts to
  the sides of the GS drawing area (four times the picture's half). The strip's newest corner goes first into the clipper.
  Keep that order when making the fan, since even an off-screen corner changes the colour along a diagonal. A chunk reaching
  only a side still takes detail 0 and the ordinary indexed draw. Objects keep their own fallback in `world.frag`.
  `tests/scene/run_gpu.sh` checks a floor against the colours and fog computed on the CPU, both with vertices behind the eye and
  with them between the eye and the near plane. In a game, compare the floor in RAC2's level 14 at vsyncs 2700, 3000 and 3300.
