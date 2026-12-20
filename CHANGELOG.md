# Changelog

rac-engine's releases. Each is an annotated tag `v<version>` on `dev`; the games pin their `engine/` submodule to a tag,
never to a commit between two of them, and move to a newer one on purpose (a game's own commit "engine: v<version>").
The version is in CMakeLists.txt (`project(rac-engine VERSION ...)`, `RAC_ENGINE_VERSION`). Until 1.0 the minor number
rises when a game has to change to follow (a header, a knob, a module's contract), the patch number for fixes alone.

## Unreleased

- **net**: packed state pages at a join (`engine.state_pack`, rac/net/state_pack.h, `state_pages_block_packed`,
  `Session::state_pack_with`; docs/online.md 9.23): negotiated in the Hello, raw pages to a peer without it. A game that
  does not call it is unchanged but for one more capability in its Hello.

## 0.1.2 (2026-12-20)

The Wii U (RAC1's port), from the branch port/wiiu: nothing changes on the other hosts. The games on Linux, Windows and macOS
need no change but their pin.

- **Platform**: the Wii U (Cafe OS through wut, `CMAKE_SYSTEM_NAME CafeOS`): platform_wiiu.cpp, the coroutine's switch on
  32-bit PowerPC (coroutine_ppc.S), the slow storage's helpers (keep_in_memory, read_kept, read_packed: inline no-ops
  elsewhere), the GamePad's motor (rumble), the profiler's thread flags without thread-local storage, the jobs' FPSCR.
- **PS2 runtime** (ps2, RAC1's forms disc, iop, vu1 and movie): the Wii U's disc reads, its stream audio and VU1 parts, the FPU
  mode and SIMD shim; movie: a built-in MPEG-2 decoder (mpeg2_dec.h) behind `RAC_KNOB_MOVIE_DECODER 2`.
- Checked: on Linux the four games' engine objects byte-identical to 0.1.1's (the Wii U port's check); on Windows (clang and
  MinGW-w64, RAC1's toolchain and modules) the 74 engine objects byte-identical to 0.1.1's.

## 0.1.1 (2026-12-19)

A fix alone (no game has to change but its pin).

- **Sound** (ps2 iop forms rac1 and rac3, so also RAC2's and Deadlocked's): a stream held while the mirror plays alone (the
  catch-up, `<PREFIX>MIRROR_CATCHUP`) has its voices' volume at 0 too, sliding there over the voices' smoothing (1/120 s), and
  back from 0 when it plays again. At pitch 0 alone a voice played its last sample on: a stall was a level in the output (RAC3's
  Florana stall up to 2940, RAC1's co-op guest RMS 1636). Now RAC3 is back at its no-hold baseline (music loop gap still closed)
  and RAC1's guest stall is at RMS 168 with no level. RAC1's catch-up stays off by default. Test: tests/sound/hold.sh.

## 0.1.0 (2026-12-19)

The first release: the engine as the four ports use it on this day, with every fix made until now. Not complete (1.0 is
the goal); what follows is what it holds.

Pinned by: RAC1 `dev`, RAC2 `native/1.0`, RAC3 `wip/shared-code`, Deadlocked `native/engine` (until this day they pinned
four different commits: RAC1 2ef0dff, RAC2 eb4d00c, RAC3 477194c, Deadlocked 86a670a, all contained here).

- **Base**: core (the game's description, env prefix, views and players), platform, io, jobs, profiler with lanes, verify,
  audio, pad (DualSense, rumble, Bluetooth on Windows), input.
- **GPU**: vk (device context, safety net, GPU choice integrated/discrete), the `rac::gpu::Device` facade on Vulkan and on
  Metal (mtl), gs and gs_gpu (the GS replica, the MRP renderer, ties, tfrags, AO).
- **PS2 runtime** (ps2): the A4/A5 chain, EE memory, FPU, interpreter, VU0/VU1 forms, SIF, IOP, movie, disc, the shared
  sound driver mirror (989snd) with its streams held while a player plays alone (the catch-up variant is off by default).
- **Game parts**: level (incl. the ties' own cutout for RAC2), scene, moby, anim, collision, content, formats, math, sound,
  movie, skin, script.
- **Controls** (control): the movement and aiming styles (Modern), remap, Lock-Strafe Mode with mouse angles, Aim Height.
- **Menus** (ui): `rac::ui`, the mouse pointer in menus (RAC1, RAC2, Deadlocked).
- **Online** (net): sessions, join, chat, the Directory client of rac-native-network, the pacing fix.
- **Edit and mods** (edit): the edit mode's engine side.

Left out on purpose (still on their own branches): design/modding's later steps, agy/* (Detail Layers and materials, under
review), tools/smoke, the Wii U platform branches.
