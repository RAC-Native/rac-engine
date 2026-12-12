# rac-engine

This is the shared engine for the native Ratchet & Clank ports: rac1-native-game, rac2-native-game, rac3-native-game, and
later Deadlocked. Each game keeps its own repository and attaches the engine as a git submodule at `engine/`, pinned to a
commit. A game moves to a newer engine only after its own gate passes.

**Status: stage A3 (2026-12-08).** The modules with code: `rac::core` (`RAC_ENV`, header-only) and `rac::pad` (a gamepad's
rumble and a DualSense's output report) since A0; `rac::audio` (the output limiter), `rac::platform` (the operating system),
`rac::io` (mapped files, a byte reader) and `rac::vk` (the Vulkan safety net) since A1; `rac::profiler` (the frame profiler),
`rac::jobs` (the job pool) and `rac::vk`'s device context since A2; `rac::verify` (the behaviour trace's file, the bridge guard's
core) and its two tools since A3. rac3-native-game builds them from its submodule `engine/`. Besides them the
repository holds the design, the inventory of what the games share, the CMake skeleton and the inventory tool.
- [docs/README.md](docs/README.md): every document, for players and for developers, with the branch it is on.
- [docs/compat.md](docs/compat.md): for each game, the engine commit its gate last passed on.

- [docs/DESIGN.md](docs/DESIGN.md): the layout, how a game plugs in, the build integration, versioning and compatibility, the
  env-var rule, the staged migration (A to D), the first extraction, how rac1 adopts it, and the risks.
- [docs/inventory.md](docs/inventory.md): each host module both rac1 (`native/1.0` b5a4274f) and rac3 (`main` 66f6bf6)
  carry, classed as identical, renames only, parameterised or diverged, with what game knowledge it holds. It also notes
  where rac2 fits.

## Layout

```
CMakeLists.txt              added by a game (add_subdirectory(engine)); refuses to configure alone
cmake/RacEngine.cmake       the game description's checks, rac_game_config.h, rac_engine_add_module()
src/rac/<module>/           one module per directory, <rac/<module>/...>, target rac::<module> (core, pad, audio, platform,
                            io, profiler, jobs, vk and verify have code)
tools/checks/game_names.py  no game names in the engine's code (comments left out; a game's gate runs it)
tools/inventory/            inventory.sh: the shared / diverged table between two repos at pinned commits (read only)
tools/behav_trace/verify_trace.py  compares, digests and sums up the games' behaviour traces (R1BT, R1BD)
tools/bridge/guard_report.py       names and sums up a bridge guard's census (R1BGUARD), or names a trap's log
tests/                      engine tests that need no game data
tests/build/                the modules compiled with a game's description, outside the game
```

## Re-running the inventory

The inventory is read only. It takes each commit with `git archive` and builds nothing:

```sh
tools/inventory/inventory.sh ~/progetti/rac1-native-game <rac1 commit> ~/progetti/rac3-native-game <rac3 commit> [--files]
tools/inventory/inventory.sh ~/progetti/rac2-native-game <rac2 commit> ~/progetti/rac3-native-game <rac3 commit> tools/inventory/modules_rac2.txt
```

## Licence

MIT, as rac1-native-game and rac3-native-game ([LICENSE](LICENSE), copied from them), holder Daino Selvatico (decided
2026-11-29, docs/DESIGN.md section 11). rac2-native-game keeps its own licence for its own code; the parts that come from it
are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
