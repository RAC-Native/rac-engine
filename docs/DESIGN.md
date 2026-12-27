# rac-engine: design (first draft, 2026-11-28)

This is a shared engine for the native Ratchet & Clank ports: rac1-native-game, rac2-native-game, rac3-native-game, and later
Deadlocked. The repository starts empty of code. Each game keeps its own repo and attaches to a pinned engine commit.

**Status (2026-12-10): `engine-1.0`, the branch both games pin until the final merge into `main`, holds stages A0 to A3 and rac1's
attachment as options ([compat.md](compat.md)). Stages A0 to A3 were done in rac3 first** (the stage-A plan approved by the user on 2026-12-05). `rac::core`
(`RAC_ENV`) and `rac::pad` (the DualSense report and the rumble) came in A0 (section 8, "Done"); `rac::audio` (the limiter),
`rac::platform`, `rac::io` and `rac::vk` (the Vulkan safety net) in A1; `rac::profiler`, `rac::jobs` and `rac::vk`'s device
context in A2; `rac::verify` (the behaviour trace's file, the bridge guard's core) and its tools in A3 (section 7, "A1 done" to
"A3 done"). rac3 attaches the engine as `engine/` and builds them from it. rac1 and rac2 are not attached yet.

Inputs:

- the inventory of what rac1 and rac3 share ([inventory.md](inventory.md));
- rac3 `docs/native-plan.md` sections 2 and 4, the survey and its "staged convergence";
- rac1 `rac1-scratch/native/DESIGN.md` section 9, the native stages.

rac1 `native/1.0` still moves daily, so everything here assumes a moving target. Modules move only when they are quiet. Every
copy records its source commit, and the inventory is re-run at each new pin.

## 1. What goes where

Each layer, what it holds, and when it reaches the engine:

- **Leaf host libraries**: platform, io, jobs, profiler, the Vulkan context, pad hardware, audio limiter. They reach the engine
  in stage A, with rac3 consuming them first, then rac1 and rac2.
- **Verification**: the R1BT trace format and its reader / verifier, the bridge guard core, `verify_trace.py`, `guard_report.py`.
  These also move in stage A. The recorders and range sets stay per game.
- **PS2 runtime**: the EE, VU, SIF, IOP and GS interpreters and replicas, and `ee_memory`. These come last in stage A. They are
  diverged, and some headers are reached by rac3's generated units.
- **Facades**: `lvd::`, collision hits, moby and hero views. The engine holds the contracts in stage B. Each game implements
  them.
- **Game code** (hero, cameras, mobys, levels). It is ported per file in the game repos during stage C, and moves into the
  engine in stage D (after rac1's native stages 7 and 8) as shared code driven by a per-game description.
- **Stays per game for good**: the disc's code ports, level tables, address maps, tours, goldens, the mod SDK (rac1), the
  setup, and the launcher entry.

## 2. Repo layout

```
rac-engine/
  CMakeLists.txt             entry point; added by a game with add_subdirectory (never configured alone)
  cmake/RacEngine.cmake      the game description's CMake side: checks, the generated rac_game_config.h
  cmake/rac_game_config.h.in the description's compile-time values (id, env prefix, app name, knobs)
  src/rac/<module>/          one directory per module; include as <rac/<module>/x.h>; target rac::<module>
    core/                    env lookup with the game's prefix, the description header (the only module all others may use)
    platform/ io/ jobs/ profiler/ vk/ pad/ audio/      stage A: leaf host libraries
    verify/                  stage A: trace format and reader, bridge guard core
    crash/                   what the player is told when the game crashes: a report and a message (docs/crash-reports.md; opt-in)
    safe_start/              the next start's question after a crash: normally, or in safe mode (docs/crash-reports.md; opt-in)
    content/                 the content file system: mods' mounts and overrides (docs/modding.md; opt-in)
    input/                   the host's controls: keyboard, mouse and gamepads to the pad's packet, the bindings (docs/a5.md; opt-in)
    ui/                      the mouse in the games' own menus: the pointer, the items under it, the cursor (docs/menu-pointer.md; opt-in)
    settings/                the machine's display and graphics settings and their file (docs/options-menu.md, section 6; opt-in)
    script/                  mod code as WebAssembly on the game's wasm3 (docs/modding.md, section 5; opt-in)
    ps2/{ee,vu,sif,iop,gs,kernel}/                     stage A, last: the PS2 runtime
    facade/                  stage B: contracts (declarations, concepts, docs) the games implement
    engine/                  stage D: shared game code driven by the description
  tools/behav_trace/ tools/bridge/   stage A: verify_trace.py, guard_report.py (game-neutral parts)
  tools/inventory/           inventory.sh + modules.txt: the shared/diverged table at a pin (read only)
  tests/                     engine tests that need no game data
  docs/DESIGN.md docs/inventory.md docs/compat.md (the bump matrix, from the first bump on)
```

Each module is its own static (or header-only) target. Dependencies between modules are declared in CMake and point
downwards only: `core` ← `platform` ← `io`, `profiler` ← `jobs`, `vk`, and so on. A module never includes a game header.

## 3. How a game plugs in

There is one game per binary. The engine is compiled inside each game's build with that game's description, and the binding
happens at compile time. The facades are inline accessors read every frame, so a virtual or runtime dispatch is not
acceptable. Exactness also depends on each game's own compile flags (section 4).

This design reads "the engine runs all four games" as **one engine source, built once per game**. A single binary that runs
several games would need per-game symbol namespaces, or run-time dispatch at the facades. That is an open question for the
user, not decided here. The launcher already picks the game.

What the description contains, by stage:

- **Stage A: CMake variables, set before `add_subdirectory(engine)`.** The engine turns them into `rac_game_config.h`, which is
  included only by the engine's own `.cpp` files and linked PRIVATE.
  - `RAC_GAME_ID`: 1, 2, 3, 4. This is not R1BT's header word: rac1's goldens hold 0 there and rac3's hold 3, so the trace
    keeps its own value, `RAC_GAME_TRACE_ID` (0 in rac1, 3 in rac3).
  - `RAC_GAME_NAME` (`rac3`), `RAC_GAME_APP_NAME` (`rac3-native`: the config and data directory names in `platform`),
    `RAC_GAME_ENV_PREFIX` (`RAC3_`), `RAC_GAME_NAMESPACE` (`rac3`).
  - `RAC_GAME_MODULES` (optional): the modules the game uses; the engine adds the ones they need and configures no other, so a
    game sets the knobs and targets of its own modules only. Unset: all of them but the opt-in ones (`net`: online.md
    section 9). `vk_safety` is a module of its own
    (`src/rac/vk/safety`), so a game can take it without the device context.
  - `RAC_GAME_ENGINE_API`: the engine API level the game was written against (section 5).
  - **Knobs**: one per divergence the inventory found. Each is an integer, because a bare word evaluates to 0 in `#if`; CMake
    refuses anything else. Each defaults to the game's current behaviour:
    - `RAC_KNOB_COROUTINE`: 0 rac3's coroutine (ucontext; on Windows the fiber resumed from the thread that started it),
      1 rac1's (the asm switch on x86-64 / AArch64 with ucontext elsewhere and `<PREFIX>COROUTINE=ucontext` to compare,
      ThreadSanitizer's fiber notes, the Windows fiber resumed from any thread). Since A1, in `platform`;
    - `RAC_KNOB_COROUTINE_WIN32` (optional, unset: `RAC_KNOB_COROUTINE`'s): Windows' form apart from POSIX's, 0 the fiber
      resumed from the thread that started it, 1 from any thread (rac2: the asm switch on POSIX, 0 on Windows);
    - `RAC_KNOB_WIN32_THREAD_LIST`: 0 a system snapshot at each sample of `process_threads` (rac3), 1 rac1's snapshot kept
      and taken again on a thread of its own at most every 5 s (Windows only). Since A1, in `platform`;
    - `RAC_KNOB_VK_RAY_TRACING`: 0 off (rac3), 1 read from `RT` (rac1). Since A2, in `vk`;
    - `RAC_KNOB_VK_GPU_CHOICE`: 0 the Automatic choice only (rac3, and the default when unset), 1 rac1's GPU row (`list_gpus`,
      `set_gpu_choice`, `device_name`, `<PREFIX>GPU`, the `[gpu]` lines), 2 as 1 and a kind too (`<PREFIX>GPU=integrated` or
      `=discrete`, `set_gpu_choice("integrated", "")`: the first device of that kind; for a machine whose integrated GPU is the
      performance target while a discrete eGPU is kept for other work). Unpicked, every value keeps the Automatic choice
      (discrete 100, integrated 50). In `vk`. The row's short names are `rac/vk/gpu_name.h`, a header alone (tests/gpu_name);
    - `RAC_KNOB_VK_PERF`: 1 rac3's M34 .. M58 as rac3 has them (the default when unset), 0 rac1's device and frames: the extra
      features never turned on and each of those switches off unless set to 1. In `vk`;
    - `RAC_GAME_VK_APPLE_SOURCES` (optional): on macOS the game's own implementation of `rac/vk/vk_context.h` (rac1's Metal renderer)
      in place of `vk_context.cpp`;
    - `RAC_KNOB_PROFILER_GL`, `RAC_KNOB_VK_GLFW`, `RAC_KNOB_VK_IMGUI` (optional, unset: 1, rac1's and rac3's): 0 a game with no
      OpenGL, GLFW or Dear ImGui (rac2's and Deadlocked's SDL3 with Vulkan / Metal): the profiler's GPU side only through
      `set_gpu_api`, the window through the game's `rac::vk::WindowSystem` (`set_window_system`, `init_window`), no
      `render_imgui`; the targets glad, glfw and imgui then not needed. In `profiler` and `vk`;
    - `RAC_KNOB_SIF_END_CALLBACK`: 0 printed and skipped (rac1), 1 run (rac3);
    - `RAC_KNOB_JOBS_ONE_CALLER`: 0 none (rac3), 1 rac1's mutex. Since A2, in `jobs`;
    - `RAC_KNOB_JOBS_PLACED`: 1 the job workers placed on cores (rac3, and the default when unset), 0 never (rac1). In `jobs`;
    - `RAC_KNOB_GUARD_FULL`: 0 the bridge guard's core (rac3, and the default when unset), 1 with rac1's additions. In `verify`;
    - `RAC_KNOB_TRACE_FLUSH`: 1 the behaviour trace flushed at each frame (rac3, and the default when unset), 0 not (rac1). In `verify`;
    - `RAC_GAME_PROFILER_ZONES` (since A2): the path of the game's `rac_game/profiler_zones.def`, X-macro lists of its
      profiler's stages, workers, counters, trace tracks and own bottlenecks (`rac/profiler/zones.def` gives the format and the
      ids the engine's code needs). The public header needs the enums, so the file reaches both sides without a definition or
      an include path of the engine's making: the game's targets find `<rac_game/profiler_zones.def>` on their own include path
      (rac3: `src/`), the engine's `.cpp` files through a one-line file CMake writes beside `rac_game_config.h`;
    - `RAC_GAME_RENDERER_ROW` (since A2): where the game's options choose the renderer, words for the log when the GPU is lost;
    - `RAC_GAME_VU0_MPG_PACKETS` (rac3 already sets these at run time).
- **Stage B: facade implementations.** For each contract in `src/rac/facade/` (for example `level_data.h`, `collision.h`), the
  game supplies `<rac_game/facade/level_data.h>` on its own include path. The engine header includes it, aliases it as
  `rac::game::lvd`, and checks it with C++20 `requires` expressions that the functions exist with the contract's signatures.
  rac1's `lvd::` and collision hit facade (stage 5: L1, C4, C6) are the reference API. rac3 implements the same names on
  RAC3's addresses (`LV()`). Each game keeps a check mode comparing the facade with the original EE reads, as rac1's
  `RAC1_LD_VERIFY` and `RAC1_COLL_STATE_CHECK` do.
- **Stage D: a full game description.** Each game supplies, as constexpr tables and hooks in its repo:
  - the record layouts (the moby's class at +0xa6 vs +0xaa, the update function at +0x74 vs +0x64, the pvars);
  - the address tables (player block 0x13f350 vs 0x1a4be0, hero state, moby list, camera);
  - the level table (rac1's 19 planets; rac3's 34 levels plus the multiplayer program; ids, names, overlay units, address maps,
    disc files);
  - the settings schema (pages, rows, the preference files' keys, which are shared today: `graphics_options.txt`,
    `advanced_options.txt`, `console.txt`). The launcher's `games/<id>.json` `settings` could be generated from it;
  - the format family (RC1-shaped vs GC/UYA-shaped decoders, both as engine modules);
  - the trace recorder's field map and the guard's range sets;
  - the tours.

**Rules for game differences:**

- No `#if RAC_GAME_ID == n` and no game names in engine logic. Every difference goes through the description: a knob, a table,
  or a hook. `tools/checks/game_names.py` enforces this (since A1): it strips comments, then refuses `rac<n>` / `RAC<n>` /
  `Rac<n>` / `R<n>B<X>` words and `RAC_GAME_ID` tests in `src/`, `cmake/` and `CMakeLists.txt` (the description's own
  `cmake/RacEngine.cmake` excepted), and since A3 in `tools/behav_trace/` and `tools/bridge/`. There and in `src/rac/verify/` the
  words `R1BT`, `R1BD` and `R1BGUARD` pass: they are the names of file formats every game writes. The engine cannot configure alone, so it is a script, not a CTest: rac3's gate runs it
  in its engine row.
- Names stay the game's own. The engine uses namespace `rac::<module>`. During migration a game keeps its names through
  forwarding headers at the old paths:

  ```cpp
  #include <rac/pad/rumble.h>
  namespace rac3 { namespace rumble = ::rac::rumble; }
  ```

  A namespace alias cannot be reopened, so a module moves whole. A game-specific addition to it either joins the engine or
  goes into a namespace of the game's own.

## 4. Build integration

**Choice: a git submodule at `engine/` in each game repo, added with `add_subdirectory(engine)`.**

The pin is the submodule's gitlink in the game's tree: visible in `git status`, bisectable, one commit to bump. An engine
change cannot be made silently inside a game repo, because the gate refuses a dirty submodule.

| option | for | against |
|---|---|---|
| **submodule** (chosen) | exact pin in the tree; edits must go to the engine repo; works offline once cloned | an extra init step; GitHub's "Download ZIP" omits submodules |
| subtree | no extra step for the launcher or users | engine code becomes editable in every game repo, which recreates the drift this repo removes; the pin is implicit |
| FetchContent at a commit | already used for GLFW, ImGui and the rest | needs the network at configure time, or `FETCHCONTENT_SOURCE_DIR_*` for offline and local work; the pin hides in a CMake file |

What the choice requires:

- **The submodule's URL is relative** (`../rac-engine.git`), so each game resolves it against its own origin. This needs the
  engine's remote decided first (section 8, step 1).
- **The launcher's contract does not change.** It clones `repo`/`branch` and runs `setup.sh --iso ...` and `--update`. Each
  game's `tools/setup.py` runs `git submodule update --init --recursive` in both paths, and `--check` reports a missing or
  dirty `engine/`. Release packages include the engine's sources.
- **Local engine work:** `-DRAC_ENGINE_DIR=/path/to/rac-engine` points the game at a local engine checkout. The gate prints the
  engine commit and fails on an override, a dirty `engine/`, or a gitlink that differs from the checkout.
- **Flags:**
  - The engine adds no compile options and no `CMAKE_CXX_FLAGS`. It inherits the game's directory options, because the game
    adds it after its `add_compile_options`. rac3 has `-frounding-math -ffp-contract=off -fno-strict-aliasing`; rac1 has its
    own set.
  - The CPU switch is the same for every game (2026-12-10, from RAC3's `RAC3_ARCH`): `cmake/RacArch.cmake`'s `rac_engine_arch()`,
    called by the game next to its `add_compile_options`, adds `-march=<value>` from a cache variable (`RAC_ARCH`, or the game's
    own name: `rac_engine_arch(CACHE_VAR RAC3_ARCH)`). Empty, the default, adds nothing (every object as before; `tests/build`'s
    flags identical). The float options hold at any `-march`, so the game's state is the same (RAC3, x86-64-v3: ~10 % faster,
    exact on its RAM and shot checks; rac3 docs/perf.md). `rac_engine_check_game()` fails when the `-march` is not among the
    inherited options. `tests/build` takes `-DRAC_ARCH=x86-64-v3` (rac3's modules built so: 2026-12-10).
  - No engine target has PUBLIC compile definitions or adds directory-scope include paths.
  - Engine targets are linked PRIVATE by the program and the tools, never by rac3's `rac3_game` or level units. rac3 already
    does the same for Vulkan (`rac3_vk` PRIVATE) so the generated units' flags never change.
  - The only planned exception is the stage-A runtime headers that the generated units include (`ee_types.h`, `vu_native.h`
    and others). They move in one gated wave of their own.
  - (A1) A moved header that a target with generated units includes (rac3: `platform.h` from `rac3_game`'s `libmc.cpp`;
    `mapped_file.h` from the setup's exporters, which compile generated VU units; until A2 `platform.h` from `rac3_vk`, which
    compiles the generated shaders) cannot have the engine's include path given to that target: its `flags.make` would
    change and every unit in it compile again. The game's forwarding header then reaches the engine's header by its path
    in the submodule (`#if __has_include(<rac/...>)`, else `"../../engine/src/rac/..."`), and the engine's link reaches
    those targets as `$<LINK_ONLY:rac::platform>`. An engine header that such a target can reach includes its engine
    neighbours by their relative path (`rac/io/mapped_file.h`: `"../platform/platform.h"`), so it needs no include path.
    The one source of such a target that includes the header compiles again (rac3: `libmc.cpp`); its machine code is
    compared as every moved object's.

## 5. Versioning and compatibility

Each game pins a commit, and a pinned game is never affected by later engine commits. That gives backward compatibility.
Forward compatibility comes from the rules below:

1. **An engine bump is its own commit in the game repo.** It changes the gitlink plus only the consumer edits it needs. It is
   merged only after **that game's gate passes against its unchanged goldens**:
   - rac3: `tools/native/gate.sh`, every row PASS;
   - rac1: its wave gate, meaning the oracle, the 9 tours byte-identical, the shots and `check_hooks.py`.

   Goldens are never refreshed in a bump.
2. **The engine copy reproduces each game's current behaviour by default.** When a module differs between games, every
   divergence becomes a knob set to each game's current value, or an addition the other game does not call. An extraction
   that changes what a game executes is not a stage-A move. It becomes a separate change, with its own proof, in the game that
   wants it.
3. **Changes are additive.** An existing function's behaviour does not change in place. New behaviour arrives behind a knob or
   a new function. The old path is removed only once every attached game's pin is past the change and has switched. Pending
   removals are listed in `docs/compat.md`.
4. **An engine commit lands on the engine's `main` after the proposing game's gate passes with it.** Other games are not
   blocked, since they stay pinned. When another game's later bump fails, the fix goes into the engine (a knob or a shared
   fix), never into a local patch in the game.
5. **API level.** `RAC_ENGINE_API` (an integer, in `CMakeLists.txt`) is raised on any breaking change to a public header: a
   removal, a rename or a signature change. A game declares `RAC_GAME_ENGINE_API`. The engine accepts the current level and
   the one before, and stops at configure time with a message naming the change otherwise.
6. **`docs/compat.md` is the matrix.** It records, for each game, the engine commit its gate last passed on, the date, and the
   gate's summary line. Each bump updates it.

## 6. Environment variables and other names

- **Real environment variables keep their exact names.** Engine code names a variable by its suffix only:
  `std::getenv(RAC_ENV("JOBS"))`. `RAC_ENV(s)` is `RAC_GAME_ENV_PREFIX s`, a concatenation of string literals, so it gives
  `"RAC3_JOBS"` in rac3 and `"RAC1_JOBS"` in rac1. Docs, scripts, the gate, the goldens' manifests and the launcher all use
  these names, so no existing variable is renamed.
- **The macro leaves the machine code unchanged.** The call is the same `getenv` of the same literal as before, so a moved
  module's instructions stay the same (the first extraction's proof depends on this). It works during static
  initialisation. Because callers name only the suffix, a run-time prefix could replace the macro's body later without
  changing them. `RAC_ENV` is used only in the engine's `.cpp` files, which see `rac_game_config.h`.
- **The prefix is the description's `RAC_GAME_ENV_PREFIX`**: `RAC1_`, `RAC2_`, `RAC3_`, and `DL_` for Deadlocked (section 11.4).
- **No unprefixed and no shared `RAC_` environment variables.** Two games started from the same shell or launcher never read
  each other's settings.
- **A new engine variable** is named `<MODULE>_<WHAT>` after the prefix. It is listed in the engine's docs, and each game's env
  docs list the engine's variables as inherited.
- **Macros** in the engine use `RAC_` (`RAC_PROF_ZONE`). Include guards are `#pragma once`, or `RAC_ENGINE_<PATH>_H`. A game
  may keep its old macro names as aliases during migration (`#define RAC3_PROF_ZONE RAC_PROF_ZONE`).

## 7. Staged migration

Every step is done in rac3 first. rac1 is only read, from pinned commits.

**Stage A: identical leaf libraries.** Order by the inventory's three tests:

- not reached by the generated units;
- behaviour-neutral for rac3;
- low in the dependency graph.

| step | modules | proof added |
|---|---|---|
| A0 (done 2026-12-05, rac3) | the plumbing (`core`: env, description), `pad` (dualsense + rumble) | section 8 |
| A1 (done 2026-12-07, rac3) | `audio` (limiter), `platform` + `io` together. `platform` needs the coroutine knob and the union of the two APIs: rac1's `memory_reserve`, `write_file_replace`, `set_environment`; rac3's `set_thread_name`. `byte_reader.h` takes rac1's wrap-safe check, with no rac3 user. Then `vk_safety` | gate; `mapped_file` users: the setup's exporters re-run with their outputs compared byte for byte (the gate does not run the setup) |
| A2 (done 2026-12-07, rac3) | `profiler` (zones from the game's `.def`), `jobs`, `vk` (knobs for ray tracing; rac3's `get_scissor` / `read_image_region` added) | gate, plus a Vulkan headless tour, since the gate's tours use OpenGL |
| A3 (done 2026-12-08, rac3) | `verify`: the R1BT / R1BD format, `verify_trace.py` (rac3's, a superset of rac1's), `guard_report.py`, the guard core with per-game range sets | gate, plus both games' traces read by the engine's tool |
| A4 | the runtime headers the generated units reach (`ee_types.h`, `vu_native.h`, `vu_xgkick.h`, `vu_interpreter.h` first, in the game's namespace: 12.7; then `vu_native_fast.h`, the union of rac1's NEON twins and rac3's `fin_m`), then `ee_thread`, `ee_timer` | the same objects (debug information aside) for units compiled with the old and the moved headers; the game's gate with its full rebuild of the 41 units, one heavy process at a time |
| A5 ([a5.md](a5.md)) | the interpreters and replicas (`ee_interpreter`, `vu_interpreter` (rac1's is 3x rac3's), `sif`, `iop`, `gs`, `ee_memory`) | not stage-A-identical: each one changes what a game runs. Oracle batches, `RAC3_VU_SELFCHECK`, gate |

**A1 done (2026-12-07, rac3).**

- **The pins re-checked** (read-only git): rac1 `native/1.0` at `c49b96ba` (2026-12-06) and main `4b03be95`, rac3 `508d412`.
  `audio_limiter.h`, `vk_safety.{h,cpp}`, `byte_reader.h` and `mapped_file.h` are the same blobs on both rac1 branches and
  as the inventory found them (limiter: the namespace only; vk_safety: renames and one comment word; `byte_reader.h`: rac1's
  wrap-safe check, 4 lines; `mapped_file.h`: renames). `platform` moved on both sides since the inventory: rac1 added
  `can_relaunch_self`, `relaunch_self` and `set_environment(const char*, const char*)` (86c042a6, 2026-11-20, beside its
  older `set_environment(const char*, const std::string&)`) and `gpu_select.h` (its GPU row: game code, it stays in rac1);
  rac3 added M39's `place_thread` / `placement_report` (`ThreadKind`, `RAC3_PERF_AFFINITY*`). A mode that leaves the last fast core to the system
  (`PERF_AFFINITY=2`, sets `Fs` / `F1s`) came later behind `RAC_KNOB_AFFINITY_SPARE` (unset 0: not compiled, rac1's and rac3's
  objects unchanged). The Windows file differs in
  two behaviours (the fiber resumed from any thread; the thread list's cached snapshot): both became knobs. rac1's `io/
  asset_paths.*` is rac1's assets lookup (`RAC1_ASSETS`): it stays there for now.
- **The engine** (`a1`): `rac/audio/limiter.h` (`rac::audio::AudioLimiter`, header-only); `rac/platform/` (`rac::platform`,
  rac3's two files with rac1's additions: `write_file_replace`, `memory_reserve` / `commit` / `discard` / `release`,
  `can_relaunch_self`, `relaunch_self`, both `set_environment`, the macOS branches, and behind `RAC_KNOB_COROUTINE` 1 rac1's
  coroutine, `ctx_switch.h` and the two `.S` files; rac1's additions sit after rac3's functions in `platform_posix.cpp`);
  `rac/io/` (`rac::io::MappedFile`, `rac::io::ByteReader` with rac1's check, header-only); `rac/vk/vk_safety.{h,cpp}`
  (`rac::vk_safety`; target `rac::vk`, which gets the device context in A2). Every environment variable by `RAC_ENV`
  (`PERF_AFFINITY`, `PERF_AFFINITY_MAP`, `AFFINITY_REPORT`, `AFFINITY_SYSFS`, `PYTHON`, `COROUTINE`, `VK_MARKERS`,
  `VK_FAIL`), the folders by `RAC_GAME_APP_NAME`, the placement thread's name by `RAC_GAME_NAME "-place"`, all as literal
  concatenations (the same `.rodata`). `platform` refuses to configure without its two knobs. The Windows manifest names
  the program and stays in each game. `THIRD_PARTY_NOTICES.md` records the coroutine switch's rac2-native origin.
- **rac3** (`wip/a1`): `src/platform/platform.h` and `src/io/mapped_file.h` forward (`rac3::platform` an alias,
  `rac3::MappedFile` a using-declaration), with the path fallback of section 4 for `rac3_game`, the exporters and
  `rac3_vk`; `rac3_platform` is an INTERFACE target (`src/`, `$<LINK_ONLY:rac::platform>`); the host libraries that include
  the headers link the engine's targets PRIVATE. `audio_out.cpp` and `main.cpp` include `<rac/audio/limiter.h>` and
  `<rac/vk/vk_safety.h>` directly, `host_pad.cpp` `<rac/pad/rumble.h>` (A0's forwarding `rumble.h` is gone). Knobs:
  `RAC_KNOB_COROUTINE 0`, `RAC_KNOB_WIN32_THREAD_LIST 0`. `tools/setup.py` accepts `--update` (the launcher's name for a
  plain run); the gate's engine row runs `tools/checks/game_names.py`.
- **The proof** is recorded in rac3's `docs/status.md` (A1) and in [compat.md](compat.md): the configure changed no
  `flags.make` of `rac3_game`, the levels, `rac3_vu0l`, the oracle or the exporters; the build compiled 58 objects (host
  libraries, the program's 15 that include a moved header, the exporters' own 4 sources, `rac_pad`'s `dualsense.cpp` for
  the description header's new knobs, and the one declared exception, `libmc.cpp`: section 4), all the same machine code
  as main's once the names are normalised (rac1's additions in `platform_posix.cpp` the only new functions); the setup's exporters' outputs byte-identical; a Vulkan tour with
  the safety net on and the high-precision mix (the limiter) identical in RAM, trace, shots and WAV; the gate.
- **rac2** (read only, `polish` 9883cd7): its `io` is rac3's (renames only), so `rac::io` fits it as is (it gains rac1's
  check). Its `platform` is a third form: a general fiber API (`fiber_host` / `fiber_create` / `fiber_switch`,
  `fiber_posix.cpp` on the hand-written switch that rac1's came from), `set_thread_name` and `set_environment(const char*,
  const char*)` as here, no M39 placement or relaunch. It needs the fiber API added (a third `RAC_KNOB_COROUTINE` value or
  an addition beside the coroutine) before it can take `rac::platform` (compat.md).

**A2 done (2026-12-07, rac3).**

- **The pins re-checked** (read-only git): rac1 `native/1.0` `c49b96ba` and main `4b03be95`, rac3 `1805d9d`; rac3's copy is the
  base everywhere ([inventory.md](inventory.md)). `jobs` differs by rac1's mutex and rac3's thread placement. `profiler` and
  `vk_context` moved apart: rac3 grew with M41 to M56 (counters, the split's idle, the split submit, deferred clears, the state
  cache, the fenced read); rac1 has profiler features of its own and, on `native/1.0` only, the choice of the GPU. What rac1
  has and the engine does not is listed in [compat.md](compat.md), not written unproven.
- **The engine** (`a2`): `rac/profiler/host_profiler.{h,cpp}` (`rac::prof`), `rac/profiler/zones.def`; `rac/jobs/job_pool.{h,cpp}`
  (`rac::jobs`); `rac/vk/vk_context.{h,cpp}` (`rac::vk`, in the target that held `vk_safety`). Every environment variable by
  `RAC_ENV`, names unchanged. The game's own third-party targets are used (`glad`, `glfw`, `volk`, `imgui`): a module refuses to
  configure without them, its knobs or its description values.
- **The shaders stay the game's.** The context took one thing from the game's generated header, whether there are shaders. The
  game now says so: a build without them calls `vk::init_no_shaders()` (the same log line and `InitFailure::kNoShaders`) instead
  of `vk::init()`. Both are chosen by a constant, so nothing of `init` changed.
- **rac3** (`wip/a2`): `src/profiler/host_profiler.h` and `runtime/vk/vk_context.h` forward. `rac3::prof` is an alias; `rac3::vk`
  is a namespace of rac3's with a using-directive, because the generated shaders open `rac3::vk::shaders` and an alias cannot
  be reopened. `src/rac_game/profiler_zones.def` holds its lists; `src/jobs/` is gone (nothing in rac3 calls the pool: main's
  binary already held none of it). `rac3_vk` is the shaders' unit alone, with the flags it had; `rac3_profiler` and `rac3_jobs`
  are gone.
- **The proof** is recorded in rac3's `docs/status.md` (A2) and in [compat.md](compat.md).

**A3 done (2026-12-08, rac3).**

- **The pins re-checked** (read-only git): rac1 `native/1.0` `c49b96ba` (main `4b03be95` has none of these files), rac3 `dd030f3`
  ([inventory.md](inventory.md)). The R1BT and R1BGUARD formats have not moved since rac3 took them; rac3's copies are the base.
- **The engine** (`a3`): `rac/verify/trace.{h,cpp}` writes the R1BT file (the layout, the mobys' order, the sounds' queue): a game
  fills a `TraceFrame` and the mobys once a frame. The header's game word is `RAC_GAME_TRACE_ID`, which **no comparison checks**
  (neither tool ever did): rac1 must set it to 0. `rac/verify/guard.{h,cpp}` is rac3's guard whole; a game gives it a
  `GuardGame` (its range sets, its address map and that map's generation, its accessors' names, its anchor function) and calls
  `guard_access` from its memory's slow path. `tools/behav_trace/verify_trace.py` (R1BD is made and read there only) and
  `tools/bridge/guard_report.py` are rac3's.
- **Why the guard moved:** it was expected to need more glue than it shares. It does not: about 420 lines moved and 60 stayed
  (range sets, accessors, the hook). The hot test, `ee_ram_ptr_slow`'s one pointer, is untouched; with the guard on, the map's
  generation is now read through a pointer.
- **`guard_report.py` never depended on how generated functions are named** (the inventory's `lv1_<addr>_tr`): it prints what the
  symbol table holds. Its two game values, the binary's default path and the anchor's name, are parameters of `main()`.
  Two tables in the tools still know games (`GAME_NAMES`, the words printed for the game word; `group_of`, rac1's range names for
  `--static`): their output had to stay the same.
- **`.gitignore`**: a game imports `verify_trace.py` from its submodule, and Python's `__pycache__` there made `engine/` look changed
  to the game's gate.
- **rac3** (`wip/a3`): `src/host/behav_trace.cpp` keeps RAC3's fields and sound commands, `src/game/bridge/guard.{h,cpp}` RAC3's sets,
  map, accessors and hook (the header with section 4's path fallback). `run_tours.py` and `gate.sh` use the engine's tools; thin files
  at the old paths keep the documented commands and imports working. The gate's guard row now also wants the census's report
  not empty: a report tool that is missing passed before.
- **The proof** is recorded in rac3's `docs/status.md` (A3) and in [compat.md](compat.md).

**Stage B: facades as the compatibility point.** The engine declares the contracts:

- `lvd::` paths, volumes, box lists, cameras, rails, groups and grids;
- the collision hit facade and the `CollisionScene` builder's input;
- `MobyView` / `HeroView` once rac1's stage 7 defines them.

The declarations are taken from a pinned rac1 commit. rac3 implements them on its addresses, with a verify mode. Code written
above the facades is game-neutral by construction.

**Stage C: game code ported per file, in the game repos.**

- Code is copied and adapted from a pinned rac1 commit along xmatch pairs, keeping rac1's file names and module split
  (`src/game/collision/`, `src/game/level/`, `shared_*`).
- Each port records `from rac1 <commit> <file>:<function>` in a port table in the game repo. A later rac1 fix is then found
  with `git log <pin>..<new> -- <file>`.
- Code stays in the game repos in this stage. The facades make a later move into the engine mechanical.

The camera's way there, the first such piece, is planned in [camera.md](camera.md).

**Stage D: the real engine, after rac1 closes native stages 7 and 8** (native `MobyPool`, `ClassRegistry`, `RenderSnapshot`).

- These parts move into `src/rac/engine/`, with the per-game description from section 3: the moby system, the renderer on
  `RenderSnapshot` inputs, the shared engine ports, and the open engine.
- rac2's game code (a recompiler with its own formats and the R2BT format) and Deadlocked join through the description and the
  GC/UYA formats layer. rac2 already shares the stage-A leaves (section 11).
- Until rac1's stage 7 exists, the description is only the outline above.

## 8. First extraction (stage A0): `pad`, the DualSense output and rumble

**What moves.** `src/host/dualsense.{h,cpp}` and `src/host/rumble.{h,cpp}`, 864 lines, go to `src/rac/pad/` as target
`rac::pad`. Together with them comes `rac::core`, header-only for now, with `RAC_ENV` (section 6). `dualsense.cpp`'s three
`std::getenv("RAC3_DUALSENSE_OUT")` become `std::getenv(RAC_ENV("DUALSENSE_OUT"))`: the same literal after preprocessing.

**Why it is safe:**

- It differs by renames only in both games at the pins (0 code lines).
- Its last rac1 change was on 2026-10-30.
- No generated unit includes it, so no level unit recompiles and the codegen fingerprint is untouched.
- It depends on nothing but the OS. `hid.dll`, `setupapi` and `xinput` are loaded at run time, and it needs no `platform`, so
  there is no dependency inversion.
- It has one consumer in rac3, `src/host/host_pad.cpp`, which includes `host/rumble.h`. `dualsense.h` is internal to
  `rumble.cpp`.
- It runs on the main thread after the frame and never touches game state.
- It exercises the env rule from day one through `RAC3_DUALSENSE_OUT`.

**What rac3 changes:**

1. Add the submodule `engine/` at the engine commit that contains `src/rac/pad/`.
   - Its URL in `.gitmodules` must be one that launcher users can clone. A relative `../rac-engine.git` resolves against
     rac3's own origin, so it works once the engine exists next to it (for example under the RAC-Native organisation).
   - A local path breaks every clone. The remote was decided on 2026-11-29 (section 11: `github.com/RAC-Native/rac-engine`,
     private), so the URL is the relative `../rac-engine.git`, and A0 merged into rac3's main (`0b30034`).
2. In `CMakeLists.txt`:
   - set `RAC_GAME_ID 3`, `RAC_GAME_NAME rac3`, `RAC_GAME_APP_NAME rac3-native`, `RAC_GAME_ENV_PREFIX RAC3_`,
     `RAC_GAME_NAMESPACE rac3` and `RAC_GAME_ENGINE_API`;
   - add `add_subdirectory(engine)` after `add_compile_options` and `include(cmake/dependencies.cmake)`;
   - remove `src/host/rumble.cpp` and `src/host/dualsense.cpp` from `RAC3_HOST_SOURCES`;
   - link `rac::pad` PRIVATE to `rac3-native`.
3. Turn `src/host/rumble.h` into a forwarding header (`#include <rac/pad/rumble.h>`, plus the alias
   `namespace rac3 { namespace rumble = ::rac::rumble; }`) and delete `dualsense.h`. A later clean-up can point `host_pad.cpp`
   at `<rac/pad/rumble.h>` and drop the forwarding header.
4. In `tools/setup.py`, run `git submodule update --init` on setup and on `--update`, and report `engine/` in `--check`.
5. In `tools/native/gate.sh`, add an `engine` row: the submodule's commit, clean, no `RAC_ENGINE_DIR` override.
6. In `docs/input.md` and `docs/architecture.md`, note where the files went.

**How it is proved:**

- **Build.** Run `cmake build`, then `tools/native/gate.sh`. The rows must be:
  - codegen PASS (no input changed);
  - build PASS with no level unit compiled (make's dry run shows only host objects; this is the evidence that the generated
    units are untouched);
  - oracle PASS;
  - tours PASS (trace, RAM hash and shots identical to the current goldens);
  - guard PASS.
- **The moved code itself.** Repeat docs/input.md's `vibe` run: the tour with `vibration_strength 0.5` and
  `RAC3_DUALSENSE_OUT=<file>`. Compare its reports with main's binary's.
  - `rumble.cpp` refreshes the running motors every 500 ms of `steady_clock`, which is wall-clock time, not `RAC3_CLOCK`. The
    number of reports (336 in M21's run) can therefore vary between runs with no code change.
  - First run main's binary twice. If the two report files are byte-identical, the candidate's must be too.
  - Otherwise compare the sequence of distinct consecutive reports (repeats dropped). It must be the same in all three runs.
- **Machine code.** Compare `objdump -d --no-show-raw-insn` of `dualsense.o` / `rumble.o` before and after, with symbol names
  normalised (`rac3::` → `rac::`). The instructions must be the same, and the `.rodata` strings too (`RAC_ENV` keeps the
  literal).

**The alternative.** A dry run with only `byte_reader.h` has no rac3 user, so it proves the submodule and CMake plumbing with
zero run-time effect. It proves nothing about the env rule or a moved consumer, so `pad` is the better first step.

**Done (2026-12-05).**

- **The pins re-checked.** rac1 had moved since the inventory (`native/1.0` at `7d914d55`, main at `4b03be95`), but its
  four files are the same blobs on both branches (and at `5d9d21f9`), last changed by `1ef49f0b` on 2026-10-30. Against
  rac3 `124035e` they differ in names only: after the inventory's renames, 8 changed comment lines in `rumble.h`
  (rac3's header text), 0 code lines.
- **The engine.** `src/rac/core/env.h` (`RAC_ENV`); `rac::core` is header-only with no dependency of its own, so
  `rac_game_config.h` is found only by engine `.cpp` files (each module links `rac_game_config` PRIVATE). `src/rac/pad/`
  holds rac3's four files with `rac3::` → `rac::`, the includes as `<rac/pad/...>`, the three `getenv` as
  `RAC_ENV("DUALSENSE_OUT")`, and game-neutral header comments with the provenance. `rac_engine_add_module` gained
  `PRIVATE_DEPS` (`pad` takes `rac::core` that way).
- **rac3** (its branch `wip/a0`): the six items above. Its `tools/setup.py` had neither `--update` nor `--check` (a plain
  re-run is its update path), so every run now starts with `git submodule update --init --recursive` (skipped without
  `.git`, as in a release package, where `engine/` must already be there) and a new `--check` reports `engine/` only. The
  `RAC_ENGINE_DIR` override is a cache path, empty by default; the gate's `engine` row fails when it is set.
- **The proof** is recorded in rac3's `docs/status.md` (A0) and in [compat.md](compat.md).

## 9. How rac1 adopts it later

- This work never touches rac1: no commit, branch, worktree or file. rac1 is read from pinned commits only, and the engine is
  populated from those reads.
- **When:** a quiet point the user chooses: after a `native/1.0` wave is pushed with no worker mid-task, or after 1.0 merges
  to main.
- **How:** one branch in rac1, by the user or with his explicit approval.
  - Add the submodule at the engine commit rac3 uses, and replace the same modules (`pad` first).
  - Set the knobs to rac1's current behaviour.
  - Prove it with rac1's own gate (oracle, the 9 tours byte-identical, shots, `check_hooks.py`) and the PAL before/after
    check, as rac1's waves do.
- **If rac1's gate fails,** the fix is an engine knob or shared fix. rac3's pin is unaffected.
- **Until then,** rac1 keeps its copies. When rac1 changes a module that has already moved, the change is ported into the
  engine (found by `inventory.sh` at the new pin and the provenance lines), and rac3 takes it at its next bump.

## 10. Risks

- **A "same" module that is not the same in behaviour.** Examples: the coroutine (asm vs ucontext), job serialisation, rac3's
  forced-off ray tracing, the SIF end callback. Mitigation: rule 5.2, the per-file code diff, the gate on every bump.
- **Rebuild cost.** A header the generated units reach recompiles 41 units: hours at -j1, and the RAM budget allows one heavy
  process at a time. Mitigation: these headers move last (A4), in one wave.
- **The codegen fingerprint.** rac3's `tools/codegen/**` is a generator input. Shared generator tools (`vu2cpp*.py`,
  `r5900dis.py`, all identical) stay in the games until stage 4's equivalent retires codegen.
- **Flag or definition leaks into the generated units.** Mitigation: section 4. Engine targets are PRIVATE to the program,
  with no PUBLIC definitions and no compile options of their own.
- **The moving target.** rac1 can change a module after it has moved. Mitigation: quiet modules first, provenance lines,
  `inventory.sh` at each pin, rac1's changes ported into the engine. There are two sources of truth until rac1 adopts.
- **Submodule friction.**
  - The launcher's clone and update paths depend on `setup.py` initialising the submodule.
  - ZIP downloads have no submodules.
  - The Windows setup (`.toolchain/msys64`) needs git with submodule support.

  Mitigation: `setup.py --check` and release packages that include the engine.
- **Gate cost per bump.** About 26 minutes for rac3, more for rac1. Bumps are batched rather than made per engine commit.
- **Designing stage D before rac1's stage 7 exists.** Its description stays an outline until then.
- **Ownership and licence.** rac1 and rac3 are MIT with one copyright holder; rac2 is MIT under "rac2-native contributors".
  The engine's holder must suit every game before any code moves.

## 11. Decisions (2026-11-29)

1. **The remote.** Private `github.com/RAC-Native/rac-engine`, next to the games; submodule URL relative, `../rac-engine.git`.
   It stays private until a published game needs it. rac1-native-game is public, and a public repository cannot use a
   private submodule, so the engine becomes public when rac1 adds the submodule.
2. **The licence.** MIT, "Copyright (c) 2026 Daino Selvatico" (the LICENSE here).
   2026-12-21: "RAC-Native contributors" added as the first holder in every RAC-Native repository (CREDITS.md);
   the earlier lines stay.
3. **The name.** `rac-engine`, namespace `rac::`, macro prefix `RAC_`.
4. **Deadlocked's prefix.** `RAC4_` was reserved; since 2026-12-10 `DL_` instead (a naming choice, easily undone). Deadlocked's port
   already reads `DL_*` everywhere (`DL_LEVEL` ...), and section 6 renames no existing variable; `DL_` is as distinct from
   the others as `RAC4_`, so two games from one shell still never read each other's settings.
5. **Per-game binaries or one binary.** Still open; this design builds one engine source once per game (section 3).
6. **rac2 in stage A: yes.** rac2 consumes the stage-A leaves (io, pad, jobs, ee_thread, ee_timer, then the unified
   interpreters) like rac1 and rac3. Each stage-A step is checked on rac2 too, by rac2's own tests and R2BT traces; the
   verify step (A3) reads R1BT and leaves R2BT to rac2 until the formats are merged. rac2's prefix stays `RAC2_`.
7. **The order relative to rac3's M27-M29.** The first extraction (A0) comes after rac3's performance work.

## 12. Decisions for rac2 and Deadlocked (2026-12-10)

Read from Deadlocked's port at `8fb60ae` (2026-11-10, paused; not attached) and rac2 at polish `9883cd7`. None needs their code
in the engine now; each is cheaper now than as an API break later.

1. **No GLFW, OpenGL or Dear ImGui required.** rac2 and Deadlocked are SDL3 with Vulkan (Metal through MoltenVK). Since branch
   `no-glfw`: `RAC_KNOB_PROFILER_GL`, `RAC_KNOB_VK_GLFW`, `RAC_KNOB_VK_IMGUI` (section 3; unset 1). The pad needs no target: it
   takes the pad's GUID as a string, and GLFW's GUIDs are SDL's format (bus, vendor, product), which an SDL3 game passes as
   it is; to confirm on the first SDL3 game. A new module adds no GLFW dependency that a knob cannot take away.
2. **The renderer contract: a thin device interface, with `rac::vk` beneath it.** rac2's and Deadlocked's renderers draw
   through a small device (`gs_device`: images, upload, copy, read back, passes, draws, present); rac1's and rac3's record into
   `rac::vk`'s context directly. The engine's shared renderers (stage D) are written against the thin interface, a facade
   `src/rac/facade/gpu_device.h` drawn from rac2's `gs_device` at a pin; `rac::vk` is its Vulkan implementation (and rac1's
   Metal renderer, through `RAC_GAME_VK_APPLE_SOURCES`, its Metal one). rac1 and rac3 keep calling `rac::vk` until their
   renderers move, so nothing they run changes. The interface keeps to what MoltenVK runs: no 64-bit floats in shaders, the
   provoking vertex stated. Written as a facade before any rendering facade of stage B or D.
   Sketch: [gpu-device.md](gpu-device.md) (branch `design/gpu-device`, `src/rac/facade/gpu_device.h`, `rac::gpu`).
3. **N players and N views in the contracts.** Split-screen (Deadlocked's co-op and local multiplayer) needs a view per
   player. Every contract that names "the camera", "the hero" or "the pad" takes a view or player index from its first
   version: the camera's C2 (camera.md), the hero's view, the pad's input. A game's description gives `kMaxViews` (1 for rac1
   and rac2; 4 for RAC3, whose multiplayer program is split screen for two to four players: [online.md](online.md) section 1,
   corrected 2026-12-10). One view stays the only case run until a game draws two. Players, views and pad slots are separate
   indices ([online.md](online.md) section 4). Since 2026-12-10 (branch `design/deadlocked`) the description has
   `RAC_GAME_MAX_VIEWS` and `RAC_GAME_MAX_PLAYERS` (unset: 1, and as many players as views). `rac/core/views.h` has the
   distinct types `PlayerId`, `ViewId`, `PadSlot` and `PerView<T, N>`, with no count, so a game's units may include it.
   `rac/core/game.h` gives `kMaxViews` and `kMaxPlayers` to the engine's `.cpp` files.
4. **The prefix**: `DL_` (11.4 above).
5. **Online play stays out**: Deadlocked's port stubs it offline at the SCE-RT boundary; the engine has no network module.
   The design of a future one, `rac::net`, and what the contracts must allow for it now: [online.md](online.md) (2026-12-10,
   design only).
6. **A4 / A5 read every copy.** The PS2 runtime's inventory reads Deadlocked's `runtime/` too (read only): three or four
   copies to reconcile, not two.
7. **The PS2 runtime keeps each game's namespace for now (A4, 2026-12-10).** The headers the generated units reach open
   `RAC_PS2_NS`, the game's `RAC_GAME_NAMESPACE`, which the target `rac::ps2` passes as its one definition
   (`rac/ps2/ns.h`, the seam). A real `rac::ps2` would change every mangled name of the generated units (`rac3::f(VUState&)`
   becoming `rac3::f(rac::ps2::VUState&)`), so rac3's objects could not stay the same, and its declared functions whose
   definitions stay in the game until A5 would have to move with them. With the seam, a game's objects are the same as
   before (debug information aside), proved per unit. **Planned:** the move to a real `rac::ps2` namespace (each header's
   `namespace RAC_PS2_NS` replaced, `ns.h` and the definition removed), proved by each game's full gate with the rebuild of
   its units. It is scheduled before any collection or cross-game build (Daino's goals: one binary with every game,
   content loaded across games), ideally in the audit after the ports. Nothing else may use `RAC_PS2_NS`.
8. **One profiler with lanes (planned after A5).** rac2's profiler is a third design (lanes per thread with self time
   and phases, zones without a token, GPU times pushed by the game, vsync marks, a sampler and a stall dump); rac2 keeps it
   until `rac::profiler` grows a lane model that both rac1 / rac3's frames and rac2's lanes come out of, unchanged. That
   profiler serves Deadlocked and the performance work after the ports. Its design, steps L1 .. L5 and the replay that proves
   rac1 / rac3 / rac2 unchanged: [profiler-lanes.md](profiler-lanes.md) (2026-12-10).
9. **The order after the ports' stage A (2026-12-10).** The lane profiler (8), then `rac::net` as [online.md](online.md)
   proposes (a shared session layer, the games' own protocols on it), after the contracts that take a player or view index
   (3). Until then every per-view state (the camera's included) is kept per view, so RAC3's split screen (up to four
   views) and Deadlocked's need no change of contract.
