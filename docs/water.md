# Water that reacts

A sheet of water around the view whose waves are real: what walks in it, falls into it, shoots through it or bursts over it pushes
it, and the rings spread, cross and die; what lies under is seen bent through them. The idea is the water of the Insomniac Museum in
Ratchet & Clank 2. The formulas are the usual ones (the wave equation on a grid, Snell's law), written anew: nothing of a disc.

Two pieces, and a game may take the first alone:

| Piece | What it is |
|---|---|
| module `water` (`src/rac/water/waves.h`) | The waves on the CPU: no graphics, no game, no thread. Opt-in: name it in `RAC_ENGINE_MODULES` |
| `rac/look/water_glsl.h` (module `look`) | The GLSL that shows them, for a game with the shared materials (`material_glsl.h`) |

First game: RAC1 (`src/game/render/mrp_waves.cpp`, Options > Graphics > Reactive Water, off by default; its docs/materials.md,
"Reactive water").

**Drawing only.** Nothing here may be read by a game's simulation: the grid follows a view, so two players online see different
ripples.

## The waves (`Waves`)

- A square of heights, 256 x 256 cells of 0.125 units (`WaveParams`), around the view. `centre()` moves it by whole cells and the
  waves stay where they are in the world.
- `step()` is one tick of the wave equation over a cell's eight neighbours (the corners weigh a quarter of the sides: a ring stays
  round), with a loss that halves a wave in 0.9 s and a border of 24 cells that swallows what reaches it. Heights are kept within
  `max_height`, and the speed under what the grid can carry (0.84 cells a tick), whatever a game asks for.
- The foam: a second value a cell (`foam()`). A crest steeper than 0.4 makes it little by little, and it stays where it was made, spreading
  a little and halving every 0.8 s, after the wave has gone on. `texels()` gives height and foam side by side for the texture.
- `drop()` pushes the water in a circle and takes the same amount from around it: no water is added, so the sheet never rises.
- `quiet()` is true when no wave is worth drawing: skip the upload and give the shader a strength of 0.
- One tick (the grid moved, twelve bodies, the step, the texture's 512 KB made and copied) takes 0.2 ms on one core of a 2.1 GHz server
  processor, 0.4 ms when the rest of the frame has emptied its caches. The inner loops are written four numbers at a time: the games compile
  with `-O2 -frounding-math`, where the compilers leave plain loops one number at a time and the same step took 0.6 to 0.95 ms. The result
  is the plain formula's to the last bit (a test compares them). Rows with nothing in them are skipped; a quiet grid costs nothing.
- `tests/water/bench.sh` times it on any machine without a game, `tests/water/bench.sh <commit>` also as it was in that commit.

## What moves in it (`Surface`, `Bodies`)

- `Surface` keeps the water's own triangles near the grid and answers how high it stands at a point. A game gives it what it draws.
- `Bodies` turns upright capsules into waves. The water has a hollow where the surface cuts a body; each tick the hollow is taken
  from where the body was and made where it is. So a body that stands still makes nothing, one that walks draws a wake, one that falls
  in makes a ring. One so fast that it is over the water a tick and under it the next makes its ring where it went through.
  What comes down from the air makes a splash besides, the higher the faster it falls. A body seen for the first time, or that jumps far
  (a teleport), makes nothing; one not seen for up to 30 ticks goes on from where it was last.

The order of the calls in a tick is at the top of `waves.h`.

## On the screen (`water_glsl.h`)

`kMatWaves` goes after `kMatRelief` and before `kMatSurface`, in a shader that defines `RAC_LOOK_WAVES`; without the define the text
and the water are what they were (RAC1's 51 other shaders compile to the same SPIR-V). The head gives three uniforms (`uWvMap`,
`uWvBox`, `uWvLook`: described in the header), and the game calls `wv_over(pm, as)` last, where it puts the water over the picture.

- `wv_slope`: the slope of a cubic B-spline over 4 x 4 heights (four `textureGather`), so no cell's edge shows in the glints. Seen
  flat, a pixel covers a long thin strip of water: there the slope is the mean of three along the strip. Faded at the grid's edge
  and where a pixel, or a third of a strip, covers more than 0.08 to 0.3 units: farther off a ring would only glitter. It is added
  to the water's ripples, so every reflection the game has moves with it.
- `wv_bent`: what lies under, read from the frame's picture along the ray bent into the water (index 1.33). Only the difference from a
  still surface is applied, since that is how the game's picture has the bottom. Less and less towards the picture's edges, and
  not at all where the ray would end on something standing over the water.
- `wv_crest`, `wv_near` (`uWvLook.w`, 0 for none): dark water has nothing to mirror nor to bend, so the waves show by themselves too: a band
  of light along the crests, the foam the grid keeps, and a steeper slope near the grid's middle for the glints and reflections
  (not for what lies under, which it would tear apart). The light keeps the hue of the game's own, but never its darkness. The foam is
  threads of three octaves of noise, each gone where it is finer than the pixel, soft at its edges, and only a little brighter than the
  water as lit: at night it is dark.
- `wv_layer`, before `wv_over`: for water drawn as several layers over one another.
- `wv_flat`: at a flat angle the water hides more of what lies under.

With `uWvBox.w` 0 and `uWvLook` 0 every term is 0: the pixels are the same as without.

## Tests

`tests/water`: the waves spread at their speed and in a ring, die, stay in bounds, come back from no border, keep their place when
the grid moves; no water is added; bodies still, walking, falling in, fast, teleported. `tests/look/glsl_test.py` compiles the GLSL
with and without the hook.
