# rac-engine

This is the shared engine for the native Ratchet & Clank ports: rac1-native-game, rac2-native-game, rac3-native-game and
deadlocked-native-game. Each game keeps its own repository and attaches the engine as a git submodule at `engine/`, pinned
to an engine release (a tag `vX.Y.Z`). A game moves to a newer release only after its own checks pass on it.

**Status (2026-12-21, v0.1.10).** All four games build on the engine. Besides the host modules (pad, audio, platform, io,
vk, profiler, jobs, verify), the PS2 runtime (`rac::ps2`, with each game's own pieces as "forms") and the GS replica's GPU
core (`rac::gs`, `rac::gs_gpu`), it holds the game code the ports share (math, collision, animation, mobys, camera, control
styles, the pad chooser, the menus' pointer and options, skins), the shared world (`world`), the content, script and editor
modules, Direct3D 12 beside Vulkan on Windows, and online play (`rac::net`, opt-in). Pins today: all four games
v0.1.10. What each release changed is in [CHANGELOG.md](CHANGELOG.md).

**Branches.** All work lands on `dev` (short-lived `feat/*` and `fix/*` branches merge into it); `main` gets `dev` at a
release of every game. See [docs/branches.md](docs/branches.md).

- [docs/overview.md](docs/overview.md): **start here.** How the engine and the four games fit together: what a game
  describes, the modules and who uses them, what is shared and what is not, and how rendering, sound, memory, saves,
  input, online play and mods work.
- [docs/README.md](docs/README.md): every document, for players and for developers.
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
src/rac/<module>/           one module per directory, <rac/<module>/...>, target rac::<module>:
                              core, platform, io, pad, audio, jobs, profiler, verify     host services
                              vk, mtl, gx2, facade                                       GPU devices and the device facade
                              ps2                                                         PS2 runtime (EE, VU, IOP, GS, disc, movie; forms/)
                              gs, gs_gpu                                                  GS replica's GPU core (rac2, Deadlocked)
                              content, games, mods, script, edit                          mods and their menu, the other installed games, scripts, the level editor's core
                              math, collision, anim, moby, level, scene, sound, movie     shared game code and native systems
                              control, settings, input, ui, skin, world, formats          styles, settings, menus, skins, the shared world, file formats
                              net                                                         online and LAN play (opt-in)
                              engine                                                      shared game code (stage D; a placeholder)
tools/checks/game_names.py  no game names in the engine's code (comments left out; a game's gate runs it)
tools/checks/games_compile.py  do the games' dev branches compile with this engine? No disc needed (docs/branches.md)
tools/inventory/            inventory.sh: the shared / diverged table between two repos at pinned commits (read only)
tools/behav_trace/verify_trace.py  compares, digests and sums up the games' behaviour traces (R1BT, R1BD)
tools/bridge/guard_report.py       names and sums up a bridge guard's census (R1BGUARD), or names a trap's log
tools/codegen/              the code generators the games share (docs/codegen.md)
tools/gx2/                  the native world's shaders for the Wii U (docs/gpu-device.md, 6d)
tools/editor/               rac_editor.py: the level editor (docs/editor.md)
tools/cook/                 rac_cook.py: turns level sources, models and textures into a game's content
tools/rac_setup/            the setup and the updates the games share (docs/setup.md)
tools/net_server/           rac-net-server: relay and LAN helper for online play (docs/online.md 9)
tools/net_play/             rac-net-play: a toy game over the real network, the online path without a game (online.md 9.18)
tests/                      engine tests that need no game data; tests/run_all.py builds and runs them all
tests/build/                the modules compiled with a game's description, outside the game
```

## Running the tests

No game, no disc and no GPU needed; Linux, macOS and Windows, with CMake, a C++20 compiler and Python:

```sh
python3 tests/run_all.py                 # all of them, a few minutes; --help for one directory, the sanitizers, another compiler
```

## Re-running the inventory

The inventory is read only. It takes each commit with `git archive` and builds nothing:

```sh
tools/inventory/inventory.sh ~/progetti/rac1-native-game <rac1 commit> ~/progetti/rac3-native-game <rac3 commit> [--files]
tools/inventory/inventory.sh ~/progetti/rac2-native-game <rac2 commit> ~/progetti/rac3-native-game <rac3 commit> tools/inventory/modules_rac2.txt
```

## How we use AI

RAC Native is a fan project led by people and built with heavy use of AI coding tools, mainly Claude. AI writes much of the code. We decide what to build, set the direction and playtest the games. The code is public, so you can judge it for yourself.

## Licence

MIT, as every RAC-Native game ([LICENSE](LICENSE)). Holder: RAC-Native contributors ([CREDITS.md](CREDITS.md)), next to
the earlier line for Daino Selvatico (decided 2026-11-29, docs/DESIGN.md section 11; organization added 2026-12-21). rac2-native-game keeps its own licence for its own code; the parts that come from it
are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
