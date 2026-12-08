# Inventory: the host modules rac1 and rac3 both carry

First draft, 2026-11-28. It is read only: nothing was built or run. Re-run it at every new pin with
`tools/inventory/inventory.sh` (see "Method").

## Pins

| repo | branch | commit | date | note |
|---|---|---|---|---|
| rac1-native-game | `native/1.0` | `b5a4274f` | 2026-11-28 00:24 | worktree `rac1-native-game-native`; the survey (rac3 `docs/native-plan.md`) used `9fa51610`, 2 commits earlier (one changed line in `src/host/orig_main.cpp` in the modules below) |
| rac3-native-game | `main` | `66f6bf6` | 2026-11-28 | M26 merged |
| rac2-native-game | `polish` | `fdf0418` | 2026-11-25 | the checked-out branch |

**Re-check for A0 (2026-12-05), `pad_hw` only**, read-only git: rac1 `native/1.0` `7d914d55` (also `5d9d21f9`) and main
`4b03be95` hold the same four blobs (`dualsense.cpp` 9dee0360, `dualsense.h` 3f32bd13, `rumble.cpp` b24db2a6, `rumble.h`
27962a15), last changed by `1ef49f0b` (2026-10-30). Against rac3 `124035e`: raw 6 / 12 / 4 / 12 lines (dualsense.h,
dualsense.cpp, rumble.cpp, rumble.h), renamed 0 / 0 / 0 / 8 (rumble.h's header comment), code 0. The class stays "renames
only"; the module moved to `src/rac/pad/` (DESIGN.md section 8, "Done").

**Re-check for A1 (2026-12-07): `audio_limiter`, `io`, `vk_safety`, `platform`**, read-only git: rac1 `native/1.0`
`c49b96ba` (2026-12-06) and main `4b03be95` against rac3 `508d412` (raw / renamed / code lines, as the Method below):

| file | rac1 blob (both branches unless noted) | raw | renamed | code | the differences |
|---|---|---|---|---|---|
| `src/host/audio_limiter.h` | 66375bce, last 67d74af2 (2026-11-06) | 10 | 6 | 2 | the namespace (`rac1` / `rac3::host`), the header comment |
| `src/host/vk_safety.cpp` | b9cf79d1, last 814c718a (2026-11-05) | 10 | 0 | 0 | names |
| `src/host/vk_safety.h` | 66f3035d | 18 | 2 | 0 | names; "Options > Display" / "Graphics" in a comment |
| `src/io/byte_reader.h` | b1465c74 | 14 | 4 | 4 | rac1's wrap-safe bounds check (2 lines: `bytes > size - offset`); rac3 has no user |
| `src/io/mapped_file.h` | fd18e9fe | 4 | 0 | 0 | names |
| `src/io/asset_paths.*` | native/1.0 only | | | | rac1's assets lookup (`RAC1_ASSETS`): not in rac3, stays in rac1 |
| `src/platform/platform.h` | native/1.0 cd9541c4, main 9e649c7e | 85 | 67 | 33 | rac1 adds `write_file_replace` (inline), `memory_reserve` / `commit` / `discard` / `release`, `set_environment(const char*, const std::string&)`; since the inventory (86c042a6, 2026-11-20, not on main) `can_relaunch_self`, `relaunch_self`, `set_environment(const char*, const char*)`; rac3 adds `set_thread_name` and M39's `ThreadKind` / `place_thread` / `placement_report` |
| `src/platform/platform_posix.cpp` | native/1.0 49b7553a, main 9aa54199 | 555 | 543 | 486 | the above; rac1's asm coroutine (`ctx_switch.h`, `coroutine_*.S`; `RAC1_COROUTINE=ucontext` to compare) and ThreadSanitizer fiber notes against rac3's ucontext; rac1's macOS branches (`__APPLE__`); rac3's M39 placement (~290 lines, `RAC3_PERF_AFFINITY*`, `RAC3_AFFINITY_*`) |
| `src/platform/platform_win32.cpp` | native/1.0 170f36b4, main 1448f881 | 157 | 147 | 111 | the API additions above; two behaviours: rac1 resumes the fiber from any thread (`ConvertThreadToFiberEx` at each resume), and lists the threads from a snapshot kept and retaken on a thread of its own every 5 s, rac3 takes a snapshot at each sample |
| `src/platform/gpu_select.h` | native/1.0 only | | | | rac1's GPU row (namespace `rac1`, declarations its game code defines): game code, stays in rac1 |
| `src/platform/win32/*` | | | | | the program's manifest and resource: they name the program, stay in each game |

Nothing found changes rac3's behaviour once the two Windows behaviours and the coroutine are knobs (`RAC_KNOB_COROUTINE`,
`RAC_KNOB_WIN32_THREAD_LIST`, rac3 0): every other rac1 difference is an addition rac3 does not call, a macOS branch, or a
comment. `inventory.sh` at these pins (native/1.0 against rac3): platform 9 / 5 / 3 files, raw 797, renamed 757, code 630
(406 / 366 / 292 at the first pins); io 18 / 4 / 4; vk_safety 28 / 2 / 0; audio_limiter 10 / 6 / 2. The four modules moved to
the engine (DESIGN.md section 7, "A1 done"). The other rows are still at the first pins.

**Re-check for A2 (2026-12-07): `jobs`, `profiler`, `vk_context`**, read-only git: rac1 `native/1.0` `c49b96ba` and main `4b03be95`
against rac3 `1805d9d` (`inventory.sh`, native/1.0 against rac3):

| module | lines rac1 / rac3 | raw | renamed | code | the differences |
|---|---|---|---|---|---|
| `jobs` | 218 / 217 | 45 | 23 | 4 | rac1's `one_caller` mutex (`RAC_KNOB_JOBS_ONE_CALLER`); rac3's M39 `place_thread` for the workers. The same blobs on both rac1 branches (last 436e36cb, 2026-10-27). rac3 has no caller of the pool |
| `profiler` | 1368 / 1329 | 421 | 385 | 296 | the stage, worker and bound lists (per game: the `.def`); rac1 adds the workers' parts (`PartTimer`), `frame_hold`, `frame_picture`, more columns, the job workers' trace tracks, `perf_switch.h`; rac3 adds the counters, the split's idle (`split_gap`), `detail_on`, 2048 timestamps a frame. The same blobs on both rac1 branches (last 2822395e, 2026-11-12) |
| `vk_context` | 3116 / 3453 | 753 | 703 | 636 | rac1: ray tracing read from `RT` (`RAC_KNOB_VK_RAY_TRACING`), the `kAcquire` zone, and since 86c042a6 (2026-11-20, `native/1.0` only) the GPU row (`list_gpus`, `set_gpu_choice`, `device_name`, `RAC1_GPU`). rac3: M23's `get_scissor` / `read_image_region`, M34 to M52's feature checks, `submit_split`, `push_target_deferred`, the state cache, `transition_pair`, the kept read-back buffers, `FencedRead`, the counters |

The three modules moved to the engine from rac3's copies (DESIGN.md section 7, "A2 done"); the table below is still at the first
pins for the others.

**Re-check for A3 (2026-12-08): `behav_trace`, `bridge_guard`, `tools_trace`, `tools_guard`**, read-only git: rac1 `native/1.0` `c49b96ba`
against rac3 `dd030f3` (`inventory.sh`). rac1's main `4b03be95` has none of these files.

| module | lines rac1 / rac3 | raw | renamed | code | the differences |
|---|---|---|---|---|---|
| `behav_trace` | 361 / 334 | 491 | 471 | 385 | the recorder's fields (per game; rac1's now come from its hero, camera and inventory views). The writer: the same bytes; rac3 flushes each frame and locks the sounds' queue. rac1 last 56439e11 (2026-12-01): the format not touched |
| `bridge_guard` | 1303 / 517 | 1204 | 1180 | 941 | rac1 beyond rac3: the ranges derived from tables (`name@`), the `spr` mode, the lent words (eefb15e0, 2026-12-01), the walk past the accessors by call frame, the census written at exit without a mapping. The R1BGUARD layout the same. rac1 last 7d914d55 (2026-12-05) |
| `tools_trace` | 668 / 928 | 660 | 660 | 570 | `verify_trace.py`: rac1's three own lines are its docstring, the summary without the game's name, `--dir` without digests. Unchanged there since 2026-11-11 |
| `tools_guard` | 178 / 190 | 38 | 24 | 21 | `guard_report.py`: the anchor's name and the binary's path. rac1 also has `spr_census.py`. Unchanged there since 2026-11-14 |

The trace's writer, the guard's core, `verify_trace.py` and `guard_report.py` moved from rac3's copies (DESIGN.md section 7, "A3 done");
the recorders, the range sets and `run_tours.py` stay per game.

## Method

`inventory.sh <repoA> <commitA> <repoB> <commitB> [modules.txt] [--files]` takes each commit with `git archive`, never the
working tree. It pairs the files of each module listed in `tools/inventory/modules.txt`, and counts changed lines (`<` and `>`
lines of `diff`) three ways:

- **raw**: the files as they are.
- **renamed**: after the game names are made equal: `RAC<n>`, `rac<n>` and `Rac<n>` become `RACX`, `racx` and `Racx`; `R<n><Capital>`
  becomes `RX<Capital>`. This covers env prefixes, namespaces, include guards, macros and the `R1BT`/`R2BT` magic.
- **code**: the renamed text with comments, trailing blanks and blank lines removed, compared with `diff -w`. `//` comments are
  removed in C and C++, `#` lines in Python, CMake and shell. A file is **code-identical** when this count is 0.

The "lines" column sums only the files present in both repos.

Classes used below:

- **identical**: no raw difference.
- **renames only**: the code count is 0, so the files differ only in names and comments.
- **parameterised**: a few code lines differ, each with a single explainable cause (a default, an added function, a fix one side
  has).
- **diverged**: anything else.

## Summary

Of the 32 modules compared:

- **2 are identical**: `glad` and `gamecontrollerdb`.
- **2 differ by renames only**: `vk_safety` and `pad_hw` (dualsense + rumble).
- **7 are parameterised**: `io`, `jobs`, `audio_limiter`, `vk_context`, `sif`, `host_input` and `dependencies`. `989snd`
  sits between parameterised and diverged.
- **The rest have diverged**: `platform`, `profiler`, the PS2 runtime (`ee`, `vu`, `iop`, `ipu`, `gs`, `kernel`), the trace
  recorder, the guard, the tools, the oracle, the devtools, the settings, the renderer and the formats.

By lines:

- **Identical or renames only: about 7,000 lines.** That is glad 3.6k, gamecontrollerdb 2.3k, pad_hw 0.86k and vk_safety 0.18k.
  It also includes code-identical files inside diverged modules: `ee_thread`, `ee_timer`, `vu_native.h`, `vu_interpreter.h`,
  `vu_prof.h`, `vu_xgkick.h`, `ee_types.h`, `load_prof.h`, 32 of 989snd's 47 files, and `vu2cpp*.py` / `r5900dis.py`.
- **Parameterised: about 4,600 lines.** `vk_context` alone is 3k of it.
- **Diverged: everything else.** The renderer alone is 27k lines in rac1 against 11k in rac3.

The leaf host libraries barely diverged. The PS2 runtime diverged moderately, with the size of the difference set by who
extended which file: rac1's VU interpreter is 3x rac3's, while rac3 has its own kernel/IOP layer. The game-facing code
cannot be compared line by line. This matches native-plan.md section 2.

## Module table (rac1 `b5a4274f` vs rac3 `66f6bf6`)

| module | rac1 paths | rac3 paths | files A / B / both | lines A / B | raw | renamed | code | class | game-specific knowledge |
|---|---|---|---|---|---|---|---|---|---|
| platform (moved in A1) | `src/platform/` | `src/platform/` | 8 / 5 / 3 | 1162 / 872 | 406 | 366 | 292 | diverged (rac1 ⊃ rac3) | none in logic; the app directory name (`rac1-native` / `rac3-native` in `config_dir()` / `data_dir()`), the Win32 manifest. rac1 adds an asm coroutine switch (x86-64, AArch64: `RAC1_COROUTINE`, macros `RAC1_CTX_ASM` / `_UCONTEXT`), `memory_reserve/commit` (the session heap), `write_file_replace`, `set_environment`; rac3 adds `set_thread_name` and runs the game coroutine on ucontext |
| io (moved in A1) | `src/io/` | `src/io/` | 4 / 2 / 2 | 157 / 157 | 18 | 4 | 4 | parameterised | none. `byte_reader.h`: rac1 has the wrap-safe bounds check (2 lines); `mapped_file.h` renames only (uses `platform::map_file` / `unmap_file`). rac1 also has `asset_paths.*` (K1, `RAC1_ASSETS`). rac3 uses `mapped_file.h` in one file (`src/formats/level_container.h`) and `byte_reader.h` nowhere |
| jobs (moved in A2) | `src/jobs/` | `src/jobs/` | 2 / 2 / 2 | 218 / 215 | 43 | 21 | 2 | parameterised | none; env `JOBS`, macro `*_JOBS_MXCSR`. rac1 adds a `one_caller` mutex (two callers serialised). Depends on the profiler (zones) |
| profiler (moved in A2) | `src/profiler/` | `src/profiler/` | 3 / 2 / 2 | 1368 / 1222 | 310 | 274 | 204 | diverged | **the zone and worker enums are per game** (rac1: `kGameMobyPass`, `kShadowCascades`, `kRtTrace`...; rac3: `kSinkDrain`, `kMrpTfrag`...; workers chain/scene vs sink); env `PROFILER_CSV/DUMP/TRACE`; macros `*_PROF_ZONE`, `*_PROF_CAT(2)`. rac1 adds `perf_switch.h` |
| sample_prof | `src/host/sample_prof.*` | `src/_devtools/sample_prof.*` | 2 / 2 / 2 | 138 / 181 | 261 | 261 | 213 | diverged | none (a sampling profiler) |
| vk_context (moved in A2) | `runtime/vk/` | `runtime/vk/` | 2 / 2 / 2 | 2969 / 3008 | 105 | 55 | 49 | parameterised | none. rac3 forces `rt_asked = false` (no ray tracing; rac1 reads `RAC1_RT`), adds `get_scissor` and `read_image_region` (the lens flare's Z read-back); rac1 has one more profiler zone. Env `VK_FAIL`, `VK_NO_PRESENT_WAIT`, `VK_PIPELINE_CACHE`, `VK_VALIDATION`; the dialog text names the options page ("Display" vs "Graphics") |
| vk_safety (moved in A1) | `src/host/vk_safety.*` | same | 2 / 2 / 2 | 179 / 179 | 28 | 2 | 0 | renames only | none; env `VK_MARKERS`, `VK_FAIL`; the page name in a comment |
| pad_hw | `src/host/{dualsense,rumble}.*` | same | 4 / 4 / 4 | 862 / 864 | 34 | 8 | 0 | renames only | none; env `DUALSENSE_OUT` (testing). rac3's comment says RAC3 drives no triggers / light bar (`Output::dualsense` false): a use, not a code difference |
| audio_limiter (moved in A1) | `src/host/audio_limiter.h` | same | 1 / 1 / 1 | 88 / 88 | 10 | 6 | 2 | parameterised | none; namespace `rac1` vs `rac3::host` |
| audio_out | `src/host/audio_out.cpp` | `src/host/audio_out.{cpp,h}` | 1 / 2 / 1 | 637 / 478 | 703 | 701 | 503 | diverged | the mixer's sources (rac1: movie, its own stash/streams; rac3: the IOP 989snd driver's mirror, 5.1/7.1) |
| host_input | `src/host/host_input.*` | same | 2 / 2 / 2 | 1083 / 1095 | 94 | 74 | 45 | parameterised | **defaults per game** (mouse look on/off, `MouseMode` Direct vs Stick), rac3 adds `vibration`; the action names; env `CONTROLS_FILE` |
| ee | `runtime/ee/` | `runtime/ee/` | 9 / 7 / 7 | 1257 / 1158 | 319 | 271 | 200 | diverged; `ee_thread`, `ee_timer` renames only | `ee_interpreter` (68 rac1-only / 54 rac3-only lines): rac1 hard-codes RC1's three VU0 MPG packet addresses (0x100894, 0x100aec, 0x10e4cc), rac3 sets them (`ee_interp_set_vu0_mpg_packets`: already a game-description knob); rac3 sends hardware registers to its `ee_hw`, adds `ee_exec_alu` for the generated code, and does its own mirror mapping; `ps2_fpu.h`: rac1 ⊃ rac3 (66 / 0); rac1 adds `game_thread.*`. Reached by every generated level unit (`ee_interpreter.h`, `ps2_fpu.h`) |
| vu | `runtime/vu/` | `runtime/vu/` | 12 / 14 / 11 | 3409 / 2203 | 1596 | 1450 | 1277 | diverged; 4 headers renames only | `vu_interpreter.cpp` rac1 ⊃ rac3 (1081 / 4 one-sided lines); `vu0`/`vu1` program registries per game (env `VU1_*`, `VU0_*`); rac3 adds `vif_unpack`, `vu_cop2.h` (its COP2 for generated code). `vu_native*.h`, `vu_xgkick.h`, `vu_interpreter.h`, `vu0.h`, `vu_cop2.h` are reached by generated units |
| sif | `runtime/sif/` | `runtime/sif/` | 2 / 2 / 2 | 114 / 127 | 27 | 15 | 10 | parameterised | rac3 runs the RPC end callback (`ee_call_back`; rac1 prints "not run"), saves/restores the client map, env `SIF_LOG`: rac3 runs the real IOP sends, rac1 stands in for them |
| iop | `runtime/iop/` | `runtime/iop/` | 8 / 8 / 6 | 1344 / 1391 | 1001 | 967 | 569 | diverged | the 989snd command set (RAC3's group volume, duckers); rac1 adds `stash_iop`, rac3 adds `iop_modules` (the module sends) and env `CLOCK` |
| ipu | `runtime/ipu/` | `runtime/ipu/` | 2 / 2 / 2 | 717 / 625 | 182 | 154 | 114 | diverged | the movie player stand-in, per game's movie calls |
| gs | `runtime/gs/` | `runtime/gs/` | 13 / 9 / 4 | 2970 / 5327 | 5829 | 5781 | 4442 | diverged | **OpenGL lives here and in the renderers: no separable GL module in either repo** (rac1: `gs_renderer`, `gs_draw`, `src/game/render/shader_manager`, `gl_draws`; rac3: `gs_draw` (GL + VK), `src/host/gs_display.cpp`). rac3 has the GS replica in the frame on the sink thread (`gs_state`, `gs_store`), rac1 the static geometry cache |
| kernel | `runtime/kernel/` | `runtime/kernel/` | 15 / 16 / 7 | 1433 / 876 | 1295 | 1239 | 992 | diverged; `ee_types.h`, `load_prof.h` renames only | `ee_memory` (both: the EE image; rac1 adds the session heap, mods; rac3 the guard hooks `ee_guard.h`, watches); rac3's own kernel (`ee_kernel`, `ee_hw`, `ee_callback`), rac1's `bootstrap`, `mods`, `disc` (688 vs 172 lines). `ee_memory.h`, `ee_types.h`, `ee_hw.h` reached by generated units |
| behav_trace (the file moved in A3) | `src/host/behav_trace.*` | same | 2 / 2 / 2 | 360 / 334 | 490 | 470 | 384 | diverged | **the R1BT v1 format is shared byte for byte** (header word: game 0 in rac1, 3 in rac3); the recorder's field addresses are per game (rac3: player 0x1a4be0, hero 0x1a71a4, moby list `LV(0x1e009c)`, camera `LV(0x1e2a40)`...; rac1: 0x13f350 ...). rac1 exports audio hooks from the header; rac3 hooks the IOP's command stream |
| bridge_guard (the core moved in A3) | `src/game/bridge/guard.*` | same | 2 / 2 / 2 | 1192 / 517 | 1097 | 1073 | 853 | diverged (rac1 ⊃ rac3 core) | the R1BGUARD census layout is shared; range sets per game (rac3: player, items, rand, mobys, camera; rac1 adds collision and scratchpad scopes, `SprScope`, env `BRIDGE_SPR_*`) |
| tools_trace (`verify_trace.py` moved in A3) | `tools/behav_trace/` | same | 2 / 2 / 2 | 668 / 928 | 660 | 660 | 570 | diverged | `verify_trace.py`: rac3 = rac1 + the digests (R1BD; 3 rac1-only / 133 rac3-only lines), reads both games' traces; `run_tours.py`: the tours (pad scripts, levels, frames) are per game |
| tools_guard (`guard_report.py` moved in A3) | `tools/bridge/` | same | 2 / 1 / 1 | 178 / 190 | 38 | 24 | 21 | near parameterised | `guard_report.py`: the anchor's name, the binary's path (not the generated functions' names, as first written here) |
| oracle | `tests/oracle/` | `tests/oracle/` | 162 / 9 / 5 | 1546 / 633 | 1237 | 1207 | 1007 | diverged | the harness (`oracle_env`, `ovl_oracle`) is shared in shape; the batches are per game (rac1 ~540, rac3 4) |
| devtools | `src/_devtools/` | `src/_devtools/` | 11 / 8 / 6 | 3559 / 1836 | 3557 | 3519 | 3178 | diverged | the debug menu's state addresses and tabs per game |
| settings | `src/game/enhance/` | `src/enhance/` | 58 / 16 / 8 | 4630 / 1334 | 5578 | 5574 | 4161 | diverged | the same preference files and keys (`graphics_options.txt`, `advanced_options.txt`, `console.txt`), rac3's a subset; pages built on each game's GUI widgets (addresses); rac1's `enhance/` also holds the open engine |
| render | `src/game/render/` | `src/render/`, `src/mrp/` | 74 / 24 / 16 | 27293 / 10784 | 33649 | 33621 | 29215 | diverged | the GPU side is generic; the inputs read each game's EE layout (rac1 `mrp_scene` DMA harvest, `mrp_world_static`; rac3 `view_widen`, `src/mrp/*_mrp` on RAC3's VU programs) |
| formats | `src/formats/` | `src/formats/` | 47 / 12 / 6 | 2276 / 983 | 2449 | 2425 | 2024 | diverged | rac1 RC1-shaped (level_core, gameplay, collision, tie/shrub/sky/moby, R1LC `level_cache`); rac3 GC/UYA-shaped, taken from rac2 (`wad_lz` code-identical to rac2's) |
| codegen | `tools/codegen/` | `tools/codegen/` | 24 / 33 / 7 | 1884 / 1859 | 593 | 585 | 438 | diverged; `vu2cpp.py`, `vu2cpp_fast.py`, `r5900dis.py` code-identical | rac3's `tools/codegen/**` is the codegen fingerprint's input: any change there needs a regeneration (rac3 gate row "codegen") |
| glad | `third_party/glad/` | same | 5 / 5 / 5 | 3577 / 3577 | 0 | 0 | 0 | identical | none |
| gamecontrollerdb | `third_party/gamecontrollerdb/` | same | 3 / 3 / 3 | 2287 / 2287 | 0 | 0 | 0 | identical | none |
| 989snd | `third_party/989snd/` | same | 47 / 47 / 47 | 6799 / 6865 | 274 | 274 | 222 | 32 files identical, 15 differ | OpenGOAL's driver; rac3 adds RAC3's group volume and duckers |
| dependencies | `cmake/dependencies.cmake` | same | 1 / 1 / 1 | 95 / 83 | 34 | 34 | 21 | parameterised | same pins: GLFW 3.4, GLM 1.0.1, Dear ImGui 1.91.4-docking, miniaudio 0.11.25, Vulkan-Headers / volk 1.3.296; rac1 adds TinyGLTF 2.9.7 and the Metal ImGui backend |

Not compared, because there is no counterpart file:

- **window**: rac1 has `src/host/host_window.cpp`, while rac3 keeps it in `src/host/main.cpp` and `gs_display.cpp`.
- **settings store**: there is no separate module in either game.
- **Metal**: rac1 only (`runtime/mtl`).
- **rac3's `src/perf/vu0l*`**: the VU0 copies.

## The candidates for stage A, file by file

Three tests matter for a first move. A file passes only if it meets all three:

1. **Not reached by the generated level units.** This is checked from the units' includes, followed transitively.
   - The generated level units reach these runtime headers: `runtime/ee/{ee_interpreter.h, ps2_fpu.h}`,
     `runtime/kernel/{ee_memory.h, ee_types.h, ee_hw.h}` and `runtime/vu/{vu0.h, vu_cop2.h, vu_interpreter.h, vu_native.h,
     vu_native_fast.h, vu_xgkick.h}`.
   - Moving any of them recompiles the 41 generated units: 1.5 GB of C++, 4 to 5 minutes per level unit at -j1.
   - Moving a header that has an `orig: 0x` line, or anything under `tools/codegen/`, also changes the codegen fingerprint.
   - Moving `platform`, `io`, `jobs`, `profiler`, `vk` or `src/host/*` recompiles no generated unit.
2. **Behaviour-neutral for rac3.** The engine copy must make rac3 run what it runs today.
3. **Low in the dependency graph.** The module must not depend on a module that stays in the game.

| file(s) | lines | code diff | generated units | behaviour for rac3 if the engine copy is taken | depends on | verdict |
|---|---|---|---|---|---|---|
| `src/host/dualsense.{h,cpp}`, `rumble.{h,cpp}` | 864 | 0 | no | identical | the OS only (hid.dll / setupapi / xinput loaded at run time) | **first** |
| `src/host/vk_safety.{h,cpp}` | 179 | 0 | no | identical | `platform` (`config_dir`) | after platform |
| `src/host/audio_limiter.h` | 88 | 2 (namespace) | no | identical | none | good, tiny |
| `src/io/byte_reader.h` | 115 | 4 | no | rac1's wrap-safe check (no rac3 user) | none | plumbing-only dry run |
| `src/io/mapped_file.h` | 42 | 0 | no | identical | `platform::map_file` / `unmap_file` | with platform |
| `src/jobs/job_pool.*` | 215 | 2 | no | rac1's `one_caller` mutex changes timing only | `profiler` (zones) | after profiler |
| `runtime/vk/vk_context.*` | 3008 | 49 | no | rac3 needs `rt_asked = false` and its two functions | `platform`, `profiler`, volk, glfw | stage A, later |
| `src/platform/*` | 872 | 292 | no | the coroutine (asm vs ucontext) changes what the game runs on | root | union with knobs; not first |
| `runtime/ee/ee_thread.*`, `ee_timer.*` | 158 | 0 | `ee_thread.h` no; check before moving | identical | `platform` (switch) | stage A, later |
| `vu_native.h`, `vu_xgkick.h`, `ee_types.h` ... | | 0 | **yes** | identical | | last of stage A (one gated rebuild) |

## Environment variables, include guards and macros

There are three kinds of names. Only the first is an interface users and scripts depend on.

- **Real environment variables**: the names passed to `getenv`. The table below lists the suffix after `RAC1_` / `RAC3_`.
- **Include guards**: `RAC3_IO_BYTE_READER_H` and similar. They are internal and free to rename.
- **Macros**: `RAC3_PROF_ZONE`, `RAC3_PROF_CAT(2)`, `RAC3_JOBS_MXCSR`, and rac1's `RAC1_CTX_ASM` / `_UCONTEXT` /
  `_TSAN_FIBERS`. They are internal, but each is used across many files.

| module | rac1 env | rac3 env |
|---|---|---|
| platform | `COROUTINE`, `PYTHON` | `PYTHON` |
| io | `ASSETS` (asset_paths) | - |
| jobs | `JOBS` | `JOBS` |
| profiler | `PROFILER_CSV`, `PROFILER_DUMP`, `PROFILER_TRACE` | same |
| vk_context | `RT`, `VK_FAIL`, `VK_NO_PRESENT_WAIT`, `VK_PIPELINE_CACHE`, `VK_VALIDATION` | same without `RT` |
| vk_safety | `VK_FAIL`, `VK_MARKERS` | same |
| pad_hw | `DUALSENSE_OUT` | same |
| host_input | `CONTROLS_FILE` | same |
| ee | `FPU_NEAREST`, `GT_JOIN_SLEEP`, `PERF_FPU_RAW`, `PERF_VU0_RAW` | `FPU_NEAREST` |
| vu | 20 (`VU1_*`, `VU0_*`, `VU_*`, `PERF_XGKICK`, `PERF_VU1_LOOKUP`) | the same 19 without `PERF_VU1_LOOKUP` |
| sif | - | `SIF_LOG` |
| behav_trace | `BEHAV_TRACE` | same |
| bridge_guard | `BRIDGE_GUARD`, `BRIDGE_RANGES`, `BRIDGE_VERBOSE`, `BRIDGE_SPR_RESTORE`, `BRIDGE_SPR_WATCH` | the first three |

Every shared module reads the same suffixes in both games. Only the prefix differs. Namespaces follow the same pattern:
`rac1::platform` / `rac3::platform`, `rac1::jobs`, `rac1::prof`, `rac1::vk`, `rac1::dualsense`, `rac1::rumble`,
`rac1::vk_safety`. The exceptions are `audio_limiter` (`rac1` vs `rac3::host`) and rac1's extra `rac1::io` and
`rac1::perf`.

## The moving target: how fast the shared modules change in rac1

Last commit touching each path on `native/1.0` (`b5a4274f`), and the number of commits in the 14 days before:

| path | last change | commits in 14 days |
|---|---|---|
| `src/platform` | 2026-11-27 | 1 |
| `src/io/mapped_file.h`, `byte_reader.h` | 2026-10-12, 2026-10-27 | 0 |
| `src/jobs` | 2026-10-27 | 0 |
| `src/profiler` | 2026-11-12 | 0 |
| `runtime/vk` | 2026-11-10 | 0 |
| `src/host/{dualsense,rumble}.*` | 2026-10-30 | 0 |
| `src/host/vk_safety.*` | 2026-11-05 | 0 |
| `src/host/audio_limiter.h` | 2026-11-06 | 0 |
| `src/host/behav_trace.cpp`, `tools/behav_trace` | 2026-11-11 | 0 |
| `src/game/bridge`, `tools/bridge` | 2026-11-14 | 0 |
| `runtime/ee/ee_interpreter.cpp` | 2026-11-21 | 1 |
| `runtime/kernel` | | 29 commits in the 30 days before |
| `src/game/render` | | 126 commits in the 30 days before |
| `src/game/ovl` | | 285 commits in the 30 days before |

The leaf modules have been quiet for two to four weeks. The game code and the renderer change daily. That is why the
extraction starts at the leaves and leaves the game code alone until rac1's stages 7 and 8.

## rac2

rac2-native-game (`polish`, `fdf0418`) is another codebase: a recompiler (`runtime/recomp/rc_*`), with its own GPU path
(`runtime/mrp`). It uses namespace `rac2`, the prefix `RAC2_` (211 distinct names) and its own trace format, **R2BT**, not
R1BT. Its own host files are `settings.cpp` / `settings.ini`, `game.cpp`, `debug_overlay`, and `profiler/stall_dump`.

It shares the same ancestry for the leaf files. Compared against rac3 with `tools/inventory/modules_rac2.txt`:

- **Renames only against rac3**: `io` (`byte_reader.h` and `mapped_file.h`: rac2's has no wrap fix, so it is the same as
  rac3's), `ee_thread`, `ee_timer`, `formats/wad_lz.cpp` (rac3 took rac2's), and `gamecontrollerdb`.
- **Closer to rac1 than to rac3**: the interpreters. `ee_interpreter.cpp` differs from rac1 by 39 code lines and from rac3 by
  137; `vu_interpreter.cpp` differs from rac1 by 68 and from rac3 by 1145.
- **Closer to rac3**: `ps2_fpu.h`, 7 code lines from rac3 against 77 from rac1.
- **Diverged in all three**: `platform` (250 against rac3), `profiler` (997) and `989snd` (1093).

So rac2 can consume the same stage-A leaves (io, pad hardware if it wants it, jobs) and the interpreters once they are
unified. It also joins the GC/UYA formats layer with rac3. Its game code joins only through the stage-D game description,
like rac3's.

rac-native-launcher describes each game in `games/<id>.json`: repo URL, branch, `setup.sh` / `setup.cmd` with `--iso`,
`--update`, `tools/setup.py --check`, the exe path and a settings schema (rac2). The engine does not change that contract; see
DESIGN.md "Build integration".
