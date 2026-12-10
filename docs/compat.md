# Compatibility matrix

For each game, the engine commit its gate last passed on (docs/DESIGN.md section 5, rule 6). A game's engine bump is its own
commit in the game's repository, merged only after that game's gate passes against its unchanged goldens; each bump adds a
row here.

| game | engine commit | game commit (merge) | date | gate | notes |
|---|---|---|---|---|---|
| rac3-native-game | `a4e3c94` (a0-pad) | `wip/a0` `03c07ca` (status line `d2d8551`), merged into main as `0b30034` | 2026-12-05 | `gate.sh` PASS, 1363 s: engine, codegen `38603b01f036`, build, oracle 15 checks, 14 tours, guard | the first attachment: `rac::core`, `rac::pad`; also the vibe run byte-identical and objdump of the moved objects the same (DESIGN.md section 8) |
| rac3-native-game | `999dee2` (a1; code `948bf74`) | `wip/a1` `6d42b30` (status line `32b7850`), merged into main as `f8b0f56` | 2026-12-07 | `gate.sh` PASS, 1046 s: engine (with the game-names check), codegen `110613da225f`, build 0 objects, oracle 15 checks, 14 tours, guard | A1: `rac::platform`, `rac::io`, `rac::audio`, `rac::vk` (vk_safety), knobs `RAC_KNOB_COROUTINE 0`, `RAC_KNOB_WIN32_THREAD_LIST 0`; also all 58 recompiled objects the same machine code as main's (names normalised; rac1's additions the only new functions), the setup's exporters' 7,432 files byte-identical, a Vulkan tour with the safety net and the high-precision mix identical (RAM, trace, shots, WAV) (DESIGN.md section 7, "A1 done") |
| rac3-native-game | `c465ecc` (a2; code `1749652`) | `wip/a2` `40db1c3` (code `cb45c83`), merged into main as `5a96d8f` | 2026-12-07 | `gate.sh` PASS, 1015 s: engine, codegen `110613da225f`, build 0 objects, oracle 15 checks, 14 tours, guard | A2: `rac::profiler`, `rac::jobs`, `rac::vk`'s device context, knobs `RAC_KNOB_JOBS_ONE_CALLER 0`, `RAC_KNOB_VK_RAY_TRACING 0`; also all 24 recompiled objects the same machine code as main's (names normalised; `init_no_shaders` the only addition), nine main / A2 comparisons identical in RAM, trace and shots (eight on Vulkan, two of them the 20,000-frame tour; one on OpenGL; lone picture differences shown to be main's own), the profiler's outputs, Vulkan's failure paths and validation as main's (rac3's `docs/status.md`, A2) |
| rac3-native-game | `b5019f1` (m57) | `wip/m57` `d4483a5` (code `5d46d99`, the bump `c7e1cc6`), merged into main as `dd030f3` | 2026-12-08 | `gate.sh` PASS on `5d46d99`, 1011 s: engine, codegen `110613da225f`, build 0 objects, oracle 15 checks, 14 tours, guard (the docs commit after it changes no code) | M57: `vk::create_image_uncompressed`, `has_compression_control`, `vendor_id`. `VK_EXT_image_compression_control` is now turned on at every game's device creation where the device has it; no image changes unless a game calls the new function. rac3 calls it for its depth targets on AMD: on the Radeon 890M (RADV) single 8 x 8 tiles of compressed depth went wrong (rac3's `docs/rendering.md`, M57). A game that draws its 3D through `rac::vk` on such a GPU may have the same fault: not looked at in the others |
| rac3-native-game | `d581898` (a3; code `b6d4625`) | `wip/a3` `45a7930` (code `33b808c`), merged into main as `52d4d12` | 2026-12-08 | `gate.sh` PASS, 1006 s: engine, codegen `110613da225f`, build 0 objects, oracle 15 checks, 14 tours, guard; and it fails on damaged copies of the goldens, on an empty census report, on a changed `engine/` | A3: `rac::verify`, `tools/behav_trace/verify_trace.py`, `tools/bridge/guard_report.py`, `RAC_GAME_TRACE_ID 3`; also raw traces of four tours byte-identical to main's, the guard's census the same for every function on two levels, its traps and the tools' failing cases as main's, two Vulkan pairs identical (rac3's `docs/status.md`, A3) |
| rac3-native-game | `9512332` (m58) | `wip/m58` `4918dbc` (code `1baed4d`, the bump `55d068c`), merged into main as `64a3044` | 2026-12-08 | `gate.sh` PASS on `dc17c1b`, 990 s: engine, codegen `110613da225f`, build 0 objects, oracle 15 checks, 14 tours, guard (the docs commit after it changes no code) | M58: a rendering begun on attachments an earlier one stored, with no transition of their image since, now has a memory barrier: a fix of a real hazard for every game, no picture changed in rac3 and no cost that could be measured there (`<PREFIX>VK_BEGIN_BARRIER=0`: as before). `<PREFIX>VK_VALIDATION=2` and `3` (testing). rac3 also calls `create_image_uncompressed` for its colour targets: compressed colour lost pixels on the Radeon 890M (RADV; rac3's `docs/rendering.md`, M58): not looked at in the others |
| rac1-native-game | `4d203c4` (rac1-a2; = `engine-1.0`'s code) | `wip-engine` `9ac87129` (steps 1 and 2: pad, platform, io, audio, vk_safety, profiler, jobs, vk, verify), then `native/1.0` `39677a71` pinned to `engine-1.0` `433a309` | 2026-12-10 | rac1's gate (w76) PASS, 2026-12-09 20:54 to 2026-12-10 05:29: build 0 errors 0 warnings, oracle 0 fails, the run list 44,482 / 44,482 ok (307 runs; five lines first read as different were a log race, 7 NUL bytes before "exit 0": stripped, all 307 match), the 9 tours byte-identical, saves, sections and the cameras' check 0 differs | the first attachment of rac1, with the knobs of `tests/build/rac1.cmake`; its Windows build checked by its own cross build. macOS not checked |
| rac2-native-game | `cbe56a9` (platform-fibers) | `native/1.0` `95e5010` (platform and io, the knobs of `tests/build/rac2.cmake`) | 2026-12-10 | rac2's own check: its 525 compile commands unchanged, the machine code the same but for the coroutine's ucontext flag, the boot and the tours of levels 1, 2, 7, 11 and 22 identical | rac2's first attachment |

## The first common engine: `engine-1.0`

The branch both games pin until the final merge into `main` (the user's rule, 2026-12-09: `main` stays as it is until then). It is
`rac1-a2` (stage A0 to A3, `modules`, `profiler`, `jobs`, `vk`, `verify`), then (2026-12-10) `platform-fibers`, `no-glfw` and `deadlocked-design`: every change in it is an option whose
unset value is rac3's behaviour, so rac3 takes it with its description unchanged.

| game | its description for `engine-1.0` | where it stands |
|---|---|---|
| rac3-native-game | unchanged (`tests/build/rac3.cmake`); nothing new to set | pinned at `9512332` (m58) on `native/1.0` `b316b92`. Checked here: every engine object it builds is byte-identical to `9512332`'s. Its bump is its own commit, with its `gate.sh` |
| rac1-native-game | `tests/build/rac1.cmake` (the modules `pad platform io audio vk_safety profiler jobs vk verify` and every knob at rac1's value) and `tests/build/rac1/rac_game/profiler_zones.def`; on macOS `RAC_GAME_VK_APPLE_SOURCES` (its Metal renderer, now in `rac::vk`'s namespace) | attached: `native/1.0` `39677a71` pins `engine-1.0` `433a309`, its gate passed on the same engine code (`4d203c4`, table above); a playable build |
| rac2-native-game | `tests/build/rac2.cmake` (modules `io platform`, `RAC_KNOB_COROUTINE 1`, `RAC_KNOB_COROUTINE_WIN32 0`, `RAC_KNOB_WIN32_THREAD_LIST 0`, `RAC_KNOB_FIBERS 1`, `RAC_KNOB_THREAD_NAMES 1`); its own profiler kept (below) | attached: `native/1.0` `b425177` pins `engine-1.0` `c147186` |
| Deadlocked | not attached (DESIGN.md 12; prefix `DL_`) | |

rac2 keeps its own profiler until the engine's has a lane model (2026-12-10). Its profiler is a third design, not a variant:
lanes per thread (main, game, VU, GS, draw, audio) with self time and phases, `zone_begin` / `zone_end` without a token, GPU
times pushed by the game, vsync marks, `sample_prof` and `stall_dump`. Mapping it onto `rac::profiler` would change its
outputs (DESIGN.md section 5, rule 2). Planned after A5: one profiler with lanes, serving rac2, Deadlocked and the
performance work (DESIGN.md 12.8). Its renderer likewise waits for the `gpu_device` facade (12.2).

Not checked anywhere yet: macOS (no Mac on this machine, no cross toolchain); Windows only compiled (MinGW, syntax), never run here.

Branches waiting for a game's gate (each now inside `engine-1.0`; kept until `main` holds them):

| branch | for | what it changes | checked here |
|---|---|---|---|
| `modules` | rac1's first attachment | `RAC_GAME_MODULES`; `rac::vk_safety` a target of its own, which `rac::vk` links | with rac3's description every object byte-identical to `9512332`'s; rac1's five first modules configure and compile (at `9512332` the configure stops: it asks for the profiler's zones) |
| `profiler` (on `modules`) | rac1's profiler | the game's options in its `.def` (`rac/profiler/zones.def` lists them): what rac1's has beyond rac3's, and what rac3's has beyond rac1's, each on or off. rac1's file is ready: `tests/build/rac1/rac_game/profiler_zones.def` | with rac3's description every object byte-identical to `9512332`'s; with rac1's the object has the same functions and strings as native/1.0 `c49b96ba`'s own, the same code but in `csv_row` and `summarize` (the preparation's sum and the longest wait, now made from the `.def`'s lists); rac1's sources that include the header compile with it (those that need no generated header) |
| `jobs` (on `profiler`) | rac1's job pool | `RAC_KNOB_JOBS_PLACED` (unset: 1, as before) | with rac3's description every object byte-identical to `9512332`'s; with rac1's the same machine code, function by function, as native/1.0 `c49b96ba`'s own |
| `vk` (on `jobs`) | rac1's device context | `RAC_KNOB_VK_GPU_CHOICE` (unset: 0, as before), `RAC_KNOB_VK_PERF` (unset: 1, as before), the profiler's option `RAC_PROF_ACQUIRE` (unset: 0), `RAC_GAME_VK_APPLE_SOURCES` (unset: as before). rac1's side: `tests/build/rac1.cmake`'s last four lines, `RAC_PROF_ACQUIRE 1` in its `.def` | with rac3's description every object byte-identical to `9512332`'s (`vk_context.cpp.o` included). rac1's description (native/1.0 `dad0add0`, its `vk_context.cpp` the same as at `c49b96ba`): configures and compiles with no new warning; the object holds rac1's log texts (`[gpu]`, `RAC1_GPU`, `rac1-native`, `RAC1_RT=1 ignored`, its Renderer row) and none of M34 .. M51's. Compiled for Windows (MinGW, syntax only) with both descriptions, and the two other knob pairs (syntax only); macOS not (no Mac here: `RAC_GAME_VK_APPLE_SOURCES` is untested). Every hunk of the diff against rac1's own read: what `RAC_KNOB_VK_PERF 0` leaves of rac3's is new functions rac1 does not call, state kept for them, the profiler's counters (nothing with rac1's `RAC_PROF_EVENTS 0`), and one change not switched: the descriptor pools also hold 2048 storage images and 2048 input attachments (more pool memory, nothing drawn differently). Not run: rac1's gate is the proof. Merged with `verify` for rac1, `tests/build/rac1.cmake` takes both lists: modules `pad platform io audio vk_safety profiler jobs vk verify` and both branches' knobs |
| `verify` (on `modules`, apart from `profiler` and `jobs`) | rac1's bridge guard and trace | `RAC_KNOB_GUARD_FULL` (unset: 0, as before), `RAC_KNOB_TRACE_FLUSH` (unset: 1, as before). rac1's side is ready: `tests/build/rac1/game/bridge/guard.{h,cpp}` | with rac3's description every object byte-identical to `9512332`'s. rac1's guard, in a test program with its own `ee_memory.cpp` and the level map a stand-in: the old one and the engine's with that file gave the same exit code, log and counts by function in 22 runs (census, trap, `spr`, derived ranges, lent words, a full table, wrong values), each at -O1 and -O2. The fast walk past the accessors never took effect there, in either (every such access is unwound): its code is rac1's, not exercised. Compiled for Windows (MinGW, syntax only); macOS not |
| `rac1-a2` (`vk` merged with `verify`) | rac1's attachment of `profiler`, `jobs`, `vk` and `verify` together | nothing beyond its two parents; `tests/build/rac1.cmake` takes both lists (modules `pad platform io audio vk_safety profiler jobs vk verify`, all the knobs) | with rac3's description every object byte-identical to `9512332`'s; rac1's description configures and compiles its 11 objects with no new warning |
| `platform-fibers` (on `engine-1.0`) | rac2's first attachment (`io`, `platform`) | `RAC_KNOB_FIBERS` (unset: 0, as before): rac2's fiber API in `rac::platform` (`fiber_posix.cpp`, `fiber_win32.cpp`, from rac2 polish `9883cd7`); `tests/build/rac2.cmake` (its knobs checked against polish `9883cd7`: `RAC_KNOB_COROUTINE 1`, `RAC_KNOB_WIN32_THREAD_LIST 0`, and the new optional `RAC_KNOB_COROUTINE_WIN32 0`: Windows' coroutine form apart from POSIX's, unset follows `RAC_KNOB_COROUTINE`) | with rac1's and rac3's descriptions every object byte-identical to `engine-1.0`'s, and with MinGW (`-O2`) every Windows platform object of rac1's, rac3's and rac2's descriptions identical before and after `RAC_KNOB_COROUTINE_WIN32`; rac2's compiles; a fiber test on Linux (x86-64, the hand-written switch): the switches in order and each fiber's rounding kept apart from the host's. Windows: MinGW syntax only. Then rac2's last four platform behaviours: `utc_time` (inline in `platform.h`, so no object changes until a game calls it) and `RAC_KNOB_THREAD_NAMES` (unset: 0; rac2 1: names cut to 15 characters on Linux, the thread's description on Windows, macOS's threads through Mach in `process_threads`, rac2's code as it is); `gpu_client_info` off Linux was already rac2's stub (no `/proc/self/fdinfo`: false, empty). rac1's and rac3's objects byte-identical again, on Linux and with MinGW; rac2's compile with the knob (Linux, MinGW). macOS's Mach code not compiled here (no macOS SDK) |
| `no-glfw` (on `engine-1.0`) | rac2's and Deadlocked's builds without GLFW / OpenGL / Dear ImGui | `RAC_KNOB_PROFILER_GL`, `RAC_KNOB_VK_GLFW`, `RAC_KNOB_VK_IMGUI` (each unset: 1, as before); `rac::vk::WindowSystem`, `set_window_system`, `init_window` (the GLFW build has no `set_window_system`); `tests/build` `-DNO_GL=ON` (no glad, glfw or imgui target, the three knobs 0) | with rac1's and rac3's descriptions every object byte-identical to `engine-1.0`'s (11 and 9). rac1's description with `NO_GL=ON` configures without the three targets and compiles its 11 objects with no warning; its `host_profiler` object calls no GL function, its `vk_context` none of GLFW's or ImGui's. Not run: no SDL3 game uses it yet |
| `profiler-l1` (on `design/profiler-lanes`, from engine-1.0) | The lane profiler's step L1 (docs/profiler-lanes.md) | `rac::prof::end()` without a token and `rac::prof::Phases` (header; `RAC_PROF_LANES_STEP 1`); `detail::zone_end_top`. Nothing for a game to change | `tests/profiler_replay/run.sh` against engine-1.0: rac3's and rac1's zones.def give the same dump, CSV and trace (the new forms used for half of the zones) |
| `profiler-l2` (on `profiler-l1`) | The lane profiler's step L2 (docs/profiler-lanes.md) | the game's option `RAC_PROF_LANES 1` with `RAC_PROF_LANE` / `RAC_PROF_STAGE_LANE` lines (rac/profiler/zones.def), `lane_attach`, `lane_name`, `stage_lane`; `FrameRec` / `Summary` lane fields. Off (every game today): nothing compiled, nothing for a game to change | replay against engine-1.0: rac3's and rac1's zones.def the same dump, CSV and trace; the lanes' replay (five lanes) checks every frame's lane times, none differ |
| `profiler-l3` (on `profiler-l2`) | The lane profiler's step L3 (docs/profiler-lanes.md) | the game's option `RAC_PROF_GPU_LANES 1` with `RAC_PROF_GPU_LANE` lines, `gpu_time`, `gpu_unavailable`, `gpu_lane_name`; `vsync_mark` / `vsyncs_total` for every game (unused: no change) | replay against engine-1.0: rac3's and rac1's zones.def the same dump, CSV and trace; the lanes' replay with GPU lanes and vsyncs checks every frame |
| `profiler-l5` (on `profiler-l3`) | rac2's sampler and stall dump (L5) | `RAC_KNOB_PROFILER_TOOLS` (unset: 0): `rac/profiler/sample_prof.{h,cpp}`, `rac/profiler/stall_dump.{h,cpp}` (`rac::stall`), the game's prefix for their env | `tests/profiler_replay/tools/run.sh`; rac1's and rac3's `host_profiler.cpp` objects identical to engine-1.0's |

Pending removals (an old path kept until every attached game has switched): none.

## The games not attached yet (what each needs at its first bump)

- **rac1-native-game** (read at native/1.0 `c49b96ba`, main `4b03be95`; read again on 2026-12-08: native/1.0 the same, main
  `0e1a7d28` with nothing of these modules changed): A0's `pad` and A1's modules take its code as is,
  with `RAC_KNOB_COROUTINE 1` and `RAC_KNOB_WIN32_THREAD_LIST 1` (its CMake option `RAC1_UCONTEXT` becomes the engine's
  `RAC_PLATFORM_FORCE_UCONTEXT`; its `RAC1_COROUTINE=ucontext` keeps its name through `RAC_ENV`). It keeps
  `src/platform/gpu_select.h` (its GPU row), `src/io/asset_paths.*` and its Windows manifest; its `MappedFile` /
  `ByteReader` users (namespace `rac1` there) take the `rac::io::` names (a using-declaration in a forwarding header, as rac3's).
  It names the modules it takes in `RAC_GAME_MODULES` (`pad platform io audio vk_safety` at first), and links `rac::vk_safety`.
  Where a list below says rac1 would get something new, the rule holds instead (no game changes): it becomes an option, off for
  rac1. Also found on 2026-12-08: the profiler's CSV columns, its trace's tracks, its Vulkan memory line and its timestamps a frame
  (256 in rac1, 2048 here); the guard's census when its table fills (rac1 looks at every slot and counts every access, the
  engine 64 slots and the accesses that got one); on macOS rac1 builds `vk_on_metal.mm` in place of `vk_context.cpp`.
  A2's modules are rac3's copies and lack what follows; each joins the engine, with rac1's gate as its proof, before rac1
  takes that module:
  - `rac::jobs`: ready on the branch `jobs` (above), with `RAC_KNOB_JOBS_ONE_CALLER 1` and `RAC_KNOB_JOBS_PLACED 0`. It needs
    `rac::profiler`: rac1 takes the two together, or the profiler first.
  - `rac::profiler`: ready on the branch `profiler` (above). rac1 copies `tests/build/rac1/rac_game/profiler_zones.def` to its
    `src/rac_game/` and forwards `src/profiler/host_profiler.h` (the alias `rac1::prof`, `RAC1_PROF_ZONE`).
    `src/profiler/perf_switch.h` stays in rac1.
  - `rac::vk` (`RAC_KNOB_VK_RAY_TRACING 1`, `RAC_KNOB_VK_GPU_CHOICE 1`, `RAC_KNOB_VK_PERF 0`, `RAC_GAME_RENDERER_ROW "Options > Display >
    Renderer"`, and `#define RAC_PROF_ACQUIRE 1` in its `.def`): ready on the branch `vk` (above). The GPU row (`GpuInfo`, `list_gpus`,
    `set_gpu_choice`, `device_name`, the variable `GPU`, the `[gpu]` log lines) is rac1's code under `RAC_KNOB_VK_GPU_CHOICE`; the
    `kAcquire` zone under the profiler's option `RAC_PROF_ACQUIRE`. rac3's M34 to M58 changes (extra device features turned on, one
    barrier for two images' transitions, the viewport's and scissor's state cache, kept read-back buffers, M57's compression control,
    M58's barrier where a rendering begins) are off for rac1 by the rule: with `RAC_KNOB_VK_PERF 0` none of those features is turned
    on or named in the log, and each switch (`VK_BEGIN_BARRIER`, `PERF_VK_STATE_CACHE`, `PERF_COPY_BARRIERS`, `PERF_READ_STAGE`,
    `PERF_WORLD_DYN`) is off unless set to 1, so rac1 can measure each and take it later. M58's barrier is a fix of a real hazard:
    when rac1 takes it, where it draws into a view of its own (a layer, a cube face, a level) it sets `RenderTarget::color_image` /
    `depth_image`, or each such rendering gets a barrier it does not need (correct, only slower). On macOS it gives its Metal renderer
    as `RAC_GAME_VK_APPLE_SOURCES` (`runtime/mtl/vk_on_metal.mm`, compiled in `rac::vk` in place of `vk_context.cpp`, its includes
    and frameworks added to `rac_vk` by its CMake). Its host calls
    `vk::init_no_shaders()` when its build has no shaders (the Metal build has them by design); its generated shaders keep
    `rac1::vk::shaders` with rac3's using-directive header.
  A3's module, `rac::verify`, with `RAC_GAME_TRACE_ID 0` (the default would be 1, and no comparison would notice: its goldens
  hold 0):
  - `rac/verify/trace.h` takes its recorder as it is: the frame's fields and the mobys into a `TraceFrame` and `TraceMoby`s, the three sound
    hooks into `trace_audio`. The file comes out the same (its existing traces, read and written again by the engine's writer, are
    byte-identical); with `RAC_KNOB_TRACE_FLUSH 0` the log lines too.
  - `verify_trace.py` reads its traces; the summary's line gains "R&C1, ". `guard_report.py`: its thin file gives `main()` its
    binary and `rac1_bridge_guard_anchor`.
  - `rac/verify/guard.h`: ready on the branch `verify` (above), with `RAC_KNOB_GUARD_FULL 1` and `RAC_KNOB_TRACE_FLUSH 0` (no flush at
    each frame, rac1's log lines). rac1 copies `tests/build/rac1/game/bridge/guard.{h,cpp}` (from native/1.0 `dad0add0`'s) over its own;
    its sets, derived tables, accessors' names and `spr` mode stay there. One text changes: the walk's "off" line says "the slow
    path" for `ee_ram_ptr_slow`.
- **rac2-native-game** (read at polish `9883cd7`, paused: not touched): `rac::io` fits it (its copies are rac3's; it gains
  rac1's wrap-safe check, a behaviour change only for a read past the end). Its `platform` is a third form: a general fiber
  API (`fiber_host`, `fiber_create`, `fiber_switch`; `fiber_posix.cpp` on its hand-written switch) instead of the one
  coroutine, `set_thread_name` and `set_environment(const char*, const char*)` like ours, no M39 placement and no relaunch.
  Before it can take `rac::platform` the fiber API joins the engine (an addition, or a third `RAC_KNOB_COROUTINE` value);
  its `vk_safety` / limiter: it has neither. Its profiler and Vulkan renderer are its own (not compared for A2). Its trace is R2BT, its own
  format: `rac::verify` is not for it until the formats are merged (DESIGN.md section 11).
