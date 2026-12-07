# Compatibility matrix

For each game, the engine commit its gate last passed on (docs/DESIGN.md section 5, rule 6). A game's engine bump is its own
commit in the game's repository, merged only after that game's gate passes against its unchanged goldens; each bump adds a
row here.

| game | engine commit | game commit (merge) | date | gate | notes |
|---|---|---|---|---|---|
| rac3-native-game | `a4e3c94` (a0-pad) | `wip/a0` `03c07ca` (status line `d2d8551`), merged into main as `0b30034` | 2026-12-05 | `gate.sh` PASS, 1363 s: engine, codegen `38603b01f036`, build, oracle 15 checks, 14 tours, guard | the first attachment: `rac::core`, `rac::pad`; also the vibe run byte-identical and objdump of the moved objects the same (DESIGN.md section 8) |
| rac3-native-game | `999dee2` (a1; code `948bf74`) | `wip/a1` `6d42b30` (status line `32b7850`), merged into main as `f8b0f56` | 2026-12-07 | `gate.sh` PASS, 1046 s: engine (with the game-names check), codegen `110613da225f`, build 0 objects, oracle 15 checks, 14 tours, guard | A1: `rac::platform`, `rac::io`, `rac::audio`, `rac::vk` (vk_safety), knobs `RAC_KNOB_COROUTINE 0`, `RAC_KNOB_WIN32_THREAD_LIST 0`; also all 58 recompiled objects the same machine code as main's (names normalised; rac1's additions the only new functions), the setup's exporters' 7,432 files byte-identical, a Vulkan tour with the safety net and the high-precision mix identical (RAM, trace, shots, WAV) (DESIGN.md section 7, "A1 done") |

Pending removals (an old path kept until every attached game has switched): none.

## The games not attached yet (what each needs at its first bump)

- **rac1-native-game** (read at native/1.0 `c49b96ba`, main `4b03be95`): A0's `pad` and A1's modules take its code as is,
  with `RAC_KNOB_COROUTINE 1` and `RAC_KNOB_WIN32_THREAD_LIST 1` (its CMake option `RAC1_UCONTEXT` becomes the engine's
  `RAC_PLATFORM_FORCE_UCONTEXT`; its `RAC1_COROUTINE=ucontext` keeps its name through `RAC_ENV`). It keeps
  `src/platform/gpu_select.h` (its GPU row), `src/io/asset_paths.*` and its Windows manifest; its `MappedFile` /
  `ByteReader` users (namespace `rac1` there) take the `rac::io::` names (a using-declaration in a forwarding header, as rac3's).
- **rac2-native-game** (read at polish `9883cd7`, paused: not touched): `rac::io` fits it (its copies are rac3's; it gains
  rac1's wrap-safe check, a behaviour change only for a read past the end). Its `platform` is a third form: a general fiber
  API (`fiber_host`, `fiber_create`, `fiber_switch`; `fiber_posix.cpp` on its hand-written switch) instead of the one
  coroutine, `set_thread_name` and `set_environment(const char*, const char*)` like ours, no M39 placement and no relaunch.
  Before it can take `rac::platform` the fiber API joins the engine (an addition, or a third `RAC_KNOB_COROUTINE` value);
  its `vk_safety` / limiter: it has neither.
