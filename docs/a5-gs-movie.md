# A5's last groups, gs and movie: a plan (2026-12-11)

This is a plan only, with no code yet. It covers the two A5 groups docs/a5.md leaves for later: `gs` (the GS replica and its
drawing) and `movie` (the movie hardware). For each it says what the files reach into, which part should become a form and
which part stays in the game, and what the engine needs first. The sources read are rac3 `wip/a5-forms` (acdd3f4) and rac1
`rac1-native-game-native` HEAD (6893276f). For Wii U, rac1's `wiiu/engine-a5` was compared as well.

## Summary

- **`movie`: a form for each game, small.** It does not reach the renderer. The renderer pulls the picture through
  `movie_hw_shown()`. The group needs the game's disc as hooks, a `load_prof` header in the engine, and FFmpeg as an optional
  target the game provides. The Wii U port's own MPEG-2 decoder makes the decoder a choice (a knob), not a fixed dependency.
- **`gs` splits in two.**
  - The **replica** (`gs_emu`, rac3 `gs_store`, rac1 `gs_memory` and `gs_types`) becomes a form group named `gs_emu`. It
    collects primitives as plain data and calls the game only through hooks that already exist.
  - The **drawing** (rac3 `gs_draw` and `gs_draw_vk`; rac1 `gs_draw`, `gs_blend`, `gs_renderer` and `static_geom_cache`) stays
    in the game. It is each game's GL and Vulkan renderer. Its engine future is `rac::gs_gpu` (rac2's core through the facade,
    docs/gs-g6.md), not a third renderer frozen as forms.
- **A correction to docs/a5.md.** Its row has `movie` reaching "gs, iop". It reaches neither: `iop` calls into `movie` (the
  `movie_hw_audio_*` hooks the iop forms declare), and the game's display reads `movie_hw_shown()`.

## 1. `movie`

**Files.** `runtime/ipu/movie_hw.{h,cpp}`: rac3 has 73 and 554 lines, rac1 has 83 and 634. They differ in 140 lines. rac1 adds
a separate audio stream (`audio_lba`), `movie_hw_last_time_code`, and the setup's track reading (`movie_hw_file_tracks`,
`movie_hw_file_track`).

**What it reaches.**

| Reach | rac3 | rac1 | As a form |
|---|---|---|---|
| The disc: `disc_read`, `disc_is_open`, `disc_open` | yes | yes | Game hooks declared in the .cpp, as the iop forms do. `disc_read` has the same signature as iop's. |
| `runtime/kernel/load_prof.h` (`LoadProf`, timing a load step under `RACn_LOAD_PROF`) | yes | yes | A new shared header `rac/ps2/load_prof.h` (header-only, `RAC_ENV("LOAD_PROF")`). The games' forwarders keep their other users unchanged. |
| `platform::place_thread` | rac3 | no | The engine's `::rac::platform::place_thread`, as in ee_hw. |
| FFmpeg's libavcodec and libavutil, behind `RACn_HAVE_AVCODEC` | yes | yes | See "The decoder" below. |
| Env: `RACn_MOVIE_VOLUME`, `RACn_NO_MOVIES` | yes | yes | `RAC_ENV`. |

**What reaches it.**
- The iop forms' `movie_hw_audio_take`, `movie_hw_audio_add` and `movie_hw_audio_add_f` become engine-internal once the movie
  forms define them. The declarations stay where they are, with the same namespace and signatures, so iop needs no change.
- The game's player (rac3 `src/game/lib/libmovie.cpp`) and display (rac3 `src/host/gs_display.cpp`, rac1
  `src/host/orig_main.cpp`) call through the header, which becomes a forwarder.

**The decoder.** Today a game sets `RACn_HAVE_AVCODEC` on its runtime target when pkg-config finds libavcodec. The form needs:
- A knob `RAC_KNOB_MOVIE_DECODER` with three values: `0` none (open fails, which is the game's "Can't Open movie" path), `1`
  avcodec, `2` the built-in decoder.
- For `1`, the game provides a target `ffmpeg_avcodec` before the engine, as it does for `opengoal_989snd`. `rac_ps2` links it
  PRIVATE, and CMake refuses to configure when the knob is 1 and the target is missing.
- For `2`: rac1's Wii U branch (`wiiu/engine-a5`) has its own MPEG-2 decoder, `runtime/ipu/mpeg2_dec.h` (1,441 lines), plus
  194 changed lines in `movie_hw.cpp` (`next_picture(rgba, render_rgba)`, `movie_hw_show_swap`, `movie_hw_shown_serial`).
  The rac1 form should take those changes behind the knob, so the Wii U port can use the form instead of keeping its own copy.
  That needs the RAC1 Wii U thread to agree on which tree is the source.

**Proof.** The usual method: each .cpp with its game's flags gives the same object, and the header's users give the same
objects. The knob value matches each game's build, so rac3 and rac1 on Linux use avcodec.

## 2. `gs`

**Files.**

| | rac3 | rac1 |
|---|---|---|
| Replica | `gs_emu` 649 / 2,054, `gs_store` 34 / 136 | `gs_emu` 232 / 878, `gs_memory` 174 / 762, `gs_types` 160 |
| Drawing | `gs_draw` 217 / 5,221, `gs_draw_vk.h` 42 | `gs_draw` 28 / 1,832, `gs_blend` 29 / 128, `gs_renderer` 24 / 192, `static_geom_cache` 83 / 93 |

The replicas of the two games diverge widely (docs/a5.md: 1,756 lines differ in `gs_emu` alone). Both are separate from the
engine's `rac::gs` (rac2's and Deadlocked's replica, module `gs`), which is why the group's name is `gs_emu`, not `gs`.

**The seam is already there.** The dependency runs one way:
- The replica (`class Gs` in `gs_emu.h`) walks the GIF data and collects `Primitive`s, which are plain data: vertices, the
  state each was kicked with, textures as local memory held them, and VU1 batches.
- The drawing reads them through free functions, `draw(const Gs&, ...)` in `gs_draw.h`. Nothing in `gs_emu.cpp` calls the
  drawing.
- The replica reaches the game's renderer only through hooks the game's host sets: `set_store_image_hook` (rac3
  `gs_display.cpp` fills local memory before a GS-to-host read), the Z hook (`gs_store.h`, occlusion queries), and
  `set_join_hook`.

**The replica as forms (group `gs_emu`).**

| Reach | rac3 | rac1 | As a form |
|---|---|---|---|
| `vu1.h` | yes | yes | Group `vu1`, already in the chain (a5-vu1). |
| `ee_memory.h` | yes | yes | Group `ee_memory`. |
| `ee_hw.h` (VIF1 readback, `hw_set_gs_readback`) | yes | no | Group `ee_hw`, rac3's. |
| Host profiler zones (`RAC1_PROF_ZONE`, `::prof::k...`) | no | yes | The engine's `RAC_PROF_ZONE`, with the game's zones from `RAC_GAME_PROFILER_ZONES`. Proven the same way for rac1's other users first: the zone ids must be the game's. |
| `profiler/perf_switch.h` (`rac1::perf::switch_value` and dual-mode accounting) | no | `gs_memory` | Either the game's header declared as a hook, or a shared `rac/ps2/perf_switch.h`. Shared is better: rac1 tooling, header-only. |
| Env: `RAC3_PERF_*`, `*_TRACE`, `TEX_VERIFY`, `HUD_LOG`; `RAC1_PERF_GS_MEM`, `PERF_UPLOAD_MEMO*` | yes | yes | `RAC_ENV`. |
| `<immintrin.h>` (SSE in texture reads) | rac3 | no | rac3's form only. rac1's form must stay portable for Wii U. |

**The texture snapshots' bound (rac3's form).** The replica keeps every texture it decoded, by TEX0 and TEXA, with the bytes it
was decoded from (`tex_snaps_`). A texture with an animated CLUT or an address of its own each time added one for good. Past
512 MB (`RAC_ENV("TEX_SNAPS_MB")`) or 65,536 snapshots (`RAC_ENV("TEX_SNAPS")`), the least recently used are forgotten, down to
half of both, before a new one is added. A primitive holds the image it sampled, and a forgotten texture is decoded again from
the memory: the picture does not change. `tests/ps2/run.sh` asks for more textures than small limits keep, while the memory
changes, and compares each with `texel()`. The levels stood in for (`absent_`, `set_absent_levels`) have a bound of the same kind:
16 M texels (`RAC_ENV("TEX_ABSENT_PX")`) or 4096 pictures.

Namespaces: `rac3::gs` and `rac1::gs` become `RAC_PS2_NS::gs`, as `vu1` did.

**Wii U.** `wiiu/engine-a5` changes `gs_memory` (329 lines, big-endian local memory) and `gs_emu` (17 lines). As with movie,
take those changes into rac1's form behind `RAC_KNOB_EE_WORDS_BE`, which already exists for the Wii U, or the knob it implies.
That needs the RAC1 Wii U thread's agreement.

**The drawing stays in the game.** Reasons:
- It is the renderer: GL through glad, Vulkan through the game's generated shaders (`runtime/vk/vk_shaders.h`, from
  `tools/gen_vk_shaders.py`), and game-specific code such as rac1's level textures, sky model, `texture_decode` and the MRP's
  hooks.
- rac3's is 5,221 lines. As forms, it would freeze a third GS renderer in the engine beside `rac::gs_gpu`. The engine's
  renderer is `rac::gs_gpu` (docs/gs-g6.md), and these games reach it by feeding it, not by moving their renderers into the
  engine.
- After `gs_emu` lands, `gs_draw` in each game includes the forms' headers through forwarders and is unchanged.

**What the engine needs for the drawing later (not this group).** The path from a game's `gs_emu` primitives to
`rac::gs_gpu` is a primitive adapter: rac2's replica hands its core the same kind of primitives through `Hooks`, and
docs/gs.md section 13 does it for rac2's marks. That is a G-series step per game, decided with RAC1 and RAC3 when they move
off GL. It is outside A5.

**Proof.** Each replica .cpp with its game's flags gives the same object. The headers' users give the same objects in and
outside the build: rac3 has 14 users of `gs_emu.h`, rac1 has 9. `gs_draw.cpp` is among the users, unchanged, as a check
that the seam holds.

## 3. Order and what is needed first

1. **`movie`, rac3 then rac1, avcodec only** (knob value 1). This needs `rac/ps2/load_prof.h` and the `ffmpeg_avcodec` target
   rule. It's small, with the same shape as iop.
2. **`gs_emu`, rac3** (`gs_emu`, `gs_store`). This needs the chain through `ee_hw` and `vu1` landed first, so the forms build
   on what RAC3 already took.
3. **`gs_emu`, rac1** (`gs_emu`, `gs_memory`, `gs_types`). This needs the shared `perf_switch.h`, the profiler zones proven
   the same, and the answer from RAC1's Wii U thread about its big-endian `gs_memory`.
4. **The built-in decoder for movie** (knob value 2), from the Wii U branch, when RAC1 says so.

Each is its own branch in the same chain, with a patch per game in `tests/build/<game>/`. RAC3 stays byte-identical
throughout, and nothing touches any repository's main.

## Questions for the coordinator

- Is it right that `gs_draw` stays in the games? The other choice, the drawing as forms with the game's shaders and glad as
  targets, would work mechanically. It would be about 7,000 lines of renderer in the engine that `rac::gs_gpu` would later
  replace.
- Should the Wii U changes go into rac1's forms (movie's decoder, `gs_memory` in big-endian), or should the Wii U port keep its
  own copies for now? This is the RAC1 Wii U thread's call.
