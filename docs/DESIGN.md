# rac-engine: design (first draft, 2026-11-28)

This is a shared engine for the native Ratchet & Clank ports: rac1-native-game, rac2-native-game, rac3-native-game, and later
Deadlocked. The repository starts empty of code. Each game keeps its own repo and attaches to a pinned engine commit.

**Status (2026-12-05): stage A0 done in rac3** (approved by the user on 2026-12-05). `rac::core` (`RAC_ENV`) and `rac::pad`
(the DualSense report and the rumble) are the first code here; rac3 attaches the engine as `engine/` and builds `rac::pad`
from it (section 8, "Done"). rac1 and rac2 are not attached yet.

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
  - `RAC_GAME_ENGINE_API`: the engine API level the game was written against (section 5).
  - **Knobs**: one per divergence the inventory found. Each is an integer, because a bare word evaluates to 0 in `#if`; CMake
    refuses anything else. Each defaults to the game's current behaviour:
    - `RAC_KNOB_COROUTINE`: 0 ucontext (rac3), 1 the asm switch (rac1);
    - `RAC_KNOB_VK_RAY_TRACING`: 0 off (rac3), 1 read from `RT` (rac1);
    - `RAC_KNOB_SIF_END_CALLBACK`: 0 printed and skipped (rac1), 1 run (rac3);
    - `RAC_KNOB_JOBS_ONE_CALLER`: 0 none (rac3), 1 rac1's mutex;
    - `RAC_GAME_PROFILER_ZONES` (a `.def` X-macro file the game supplies, because the zone and worker enums are per game);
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
  or a hook. A grep check in the engine's tests enforces this.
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
  - No engine target has PUBLIC compile definitions or adds directory-scope include paths.
  - Engine targets are linked PRIVATE by the program and the tools, never by rac3's `rac3_game` or level units. rac3 already
    does the same for Vulkan (`rac3_vk` PRIVATE) so the generated units' flags never change.
  - The only planned exception is the stage-A runtime headers that the generated units include (`ee_types.h`, `vu_native.h`
    and others). They move in one gated wave of their own.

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
- **The prefix is the description's `RAC_GAME_ENV_PREFIX`**: `RAC1_`, `RAC2_`, `RAC3_`, and `RAC4_` proposed for Deadlocked.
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
| A1 | `audio` (limiter), `platform` + `io` together. `platform` needs the coroutine knob and the union of the two APIs: rac1's `memory_reserve`, `write_file_replace`, `set_environment`; rac3's `set_thread_name`. `byte_reader.h` takes rac1's wrap-safe check, with no rac3 user. Then `vk_safety` | gate; `mapped_file` users: the setup's exporters re-run with their outputs compared byte for byte (the gate does not run the setup) |
| A2 | `profiler` (zones from the game's `.def`), `jobs`, `vk` (knobs for ray tracing; rac3's `get_scissor` / `read_image_region` added) | gate, plus a Vulkan headless tour, since the gate's tours use OpenGL |
| A3 | `verify`: the R1BT / R1BD format, `verify_trace.py` (rac3's, a superset of rac1's), `guard_report.py`, the guard core with per-game range sets | gate, plus both games' traces read by the engine's tool |
| A4 | the runtime headers the generated units reach (`ee_types.h`, `vu_native*.h`, `vu_xgkick.h`, `vu_interpreter.h`), then `ee_thread`, `ee_timer` | one gated wave with a full rebuild of the 41 units, one heavy process at a time |
| A5 | the interpreters and replicas (`ee_interpreter`, `vu_interpreter` (rac1's is 3x rac3's), `sif`, `iop`, `gs`, `ee_memory`) | not stage-A-identical: each one changes what a game runs. Oracle batches, `RAC3_VU_SELFCHECK`, gate |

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
   - A local path breaks every clone. Until the remote exists, a local `git config submodule.engine.url <path>` override is
     enough for development, but A0 cannot merge to rac3's main before the remote is decided.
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
3. **The name.** `rac-engine`, namespace `rac::`, macro prefix `RAC_`.
4. **Deadlocked's prefix.** `RAC4_`, reserved.
5. **Per-game binaries or one binary.** Still open; this design builds one engine source once per game (section 3).
6. **rac2 in stage A: yes.** rac2 consumes the stage-A leaves (io, pad, jobs, ee_thread, ee_timer, then the unified
   interpreters) like rac1 and rac3. Each stage-A step is checked on rac2 too, by rac2's own tests and R2BT traces; the
   verify step (A3) reads R1BT and leaves R2BT to rac2 until the formats are merged. rac2's prefix stays `RAC2_`.
7. **The order relative to rac3's M27-M29.** The first extraction (A0) comes after rac3's performance work.
