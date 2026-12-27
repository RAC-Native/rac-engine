# The engine and the games: an overview

What rac-engine is, how the four games use it, what is shared and what each game keeps, and where each big system
(rendering, sound, memory, saves, input, online, mods) lives today. It is the map; the details are in the documents it
links. State of **2026-12-14**, with the branches and the pins brought up to date on **2026-12-21** (`dev` 9bc828e,
release v0.1.10): the per-game columns of the module table (section 3) are still those of 12-14. For every document, see
[README.md](README.md).

## 1. What it is

rac-engine is the code the native ports share: **rac1-native-game**, **rac2-native-game**, **rac3-native-game** and
**deadlocked-native-game**. Each game keeps its own repository and attaches the engine as the git submodule `engine/`,
pinned to one engine **release** (a tag `vX.Y.Z` on `dev`, named again in the game's `RAC_GAME_ENGINE_VERSION`; the
configure stops when the two differ). It moves to a newer release only after its own checks pass on it, and never pins a
commit between two releases ([branches.md](branches.md)). [compat.md](compat.md) records, for each game, the engine commit its
gate last passed on.

- The engine never names a game in its code (`tools/checks/game_names.py`). What differs between the games is chosen by
  the game's **description**, its **knobs**, and, in the PS2 runtime, its **forms** (below).
- The engine refuses to configure on its own: a game adds it with `add_subdirectory(engine)` (or `-DRAC_ENGINE_DIR=<a
  checkout>` for engine work on a local copy).
- Branches (since 2026-12-19): one development branch, **`dev`**, where every change lands; short-lived `feat/*`,
  `fix/*`, `port/*` branches merge into it and are deleted; `main` gets `dev` at a release of every game. `engine-1.0`,
  `net`, `design/*` and `integ/*` are retired: their content is on `dev` ([branches.md](branches.md)).

## 2. How a game plugs in

Before `add_subdirectory(engine)` the game sets its description ([DESIGN.md](DESIGN.md), sections 3 to 5;
`cmake/RacEngine.cmake` checks it):

| Setting | What it is | rac1 | rac2 | rac3 | Deadlocked |
|---|---|---|---|---|---|
| `RAC_GAME_ID`, `RAC_GAME_NAME`, `RAC_GAME_NAMESPACE` | identity | 1, rac1 | 2, rac2 | 3, rac3 | 4, deadlocked, dl |
| `RAC_GAME_APP_NAME` | the settings and data folders | rac1-native | rac2-native | rac3-native | deadlocked-native |
| `RAC_GAME_ENV_PREFIX` | every environment variable the engine reads keeps the game's prefix | `RAC1_` | `RAC2_` | `RAC3_` | `DL_` |
| `RAC_GAME_REQUIRED_OPTIONS` | compiler flags the engine checks the game uses | `-frounding-math -ffp-contract=off -fno-strict-aliasing` (all four) | | | |
| `RAC_GAME_MODULES` | the modules the game takes (unset: every module that is not opt-in) | section 3 | | | |
| `RAC_KNOB_*` | where two games' behaviour differs, the game's choice (each module's `CMakeLists.txt` lists its knobs) | | | | |
| `RAC_GAME_PS2_GROUPS` | the PS2 runtime's groups, and the game's form of each ([a5.md](a5.md)) | | | | |
| `RAC_GAME_PROFILER_ZONES` | the game's profiler stages and zones | | | | |

The engine generates `rac_game_config.h` from it (`<rac/core/game.h>`). When a module replaces a file the game had, the
game keeps a **forwarding header** at the old path that includes the engine's, so the game's code does not change:
rac1's `runtime/kernel/ee_memory.h` includes `<rac/ps2/ee_memory.h>`.

**Forms.** In the PS2 runtime the games' code really differs (each a union of what the games need). A group with no form is
one shared definition; `group=rac1` takes rac1's own definition, kept in the engine at `src/rac/ps2/forms/<group>/rac1/`
beside rac3's. Converging the forms into one is later work, each step proved by the games' gates.

## 3. The modules, and who uses them

One directory per module, `src/rac/<module>/`, included as `<rac/<module>/...>`, target `rac::<module>`. Dependencies
point downwards only; `core` is every module's.

| Module | What it is | Opt-in | rac1 | rac2 | rac3 | Deadlocked |
|---|---|---|---|---|---|---|
| `core` | the environment lookup with the game's prefix, the game's description, the views and players count | | yes | yes | yes | yes |
| `platform` | the OS: the coroutine (hand-written switch or fibers), files, folders, processes, threads | | yes | yes | yes | yes |
| `io` | mapped files, the byte reader | | yes | yes | yes | |
| `audio` | the high precision mix's output limiter | | yes | | yes | |
| `pad` | rumble, the DualSense's output report and Bluetooth input (`net` adds the players' light bars) | | yes | | yes | |
| `profiler` | the frame profiler, the sampling profiler, the stall dump, with the game's zones | | yes | yes | yes | |
| `jobs` | the job pool | | yes | | yes | |
| `vk_safety`, `vk` | the Vulkan safety net (fall back to OpenGL after a failed run), superseded by `safe_start` ([crash-reports.md](crash-reports.md)) and removed once RAC1 and RAC3 have moved; the Vulkan device context (instance, device, swapchain, frames, GPU choice), optionally with Direct3D 12 beside it on Windows ([d3d12.md](d3d12.md)) | | yes | | yes | |
| `vk_gpu_device`, `mtl`, `d3d12_gpu_device` | `rac::gpu::Device` (the GPU device facade, [gpu-device.md](gpu-device.md)) on Vulkan, on Metal and on Direct3D 12 ([d3d12.md](d3d12.md), section 6) | yes | | optional | | |
| `gx2` | the same on the Wii U's GX2, for the native world renderer ([gpu-device.md](gpu-device.md), section 6d) | yes | its Wii U port | | | |
| `verify` | the behaviour trace's file, the bridge guard's core | | yes | | yes | |
| `gs`, `gs_gpu` | the PS2 GS replica, and the GS drawn on `rac::gpu::Device` ([gs.md](gs.md), [gs-g6.md](gs-g6.md)) | yes | | yes | | (planned) |
| `ps2` | the PS2 runtime: EE memory and journal, the R5900 and VU interpreters, VU0 and VU1, XGKICK, the EE thread and timer, the SIF, the IOP's RAM and 989snd's IOP side, the movie hardware, the GS replica's emulation, the disc ([a5.md](a5.md), [a5-gs-movie.md](a5-gs-movie.md)) | | yes, groups with rac1 forms | | yes (pin of A5 step 6) | |
| `net` | online and LAN play ([online.md](online.md) section 9) | yes | multiplayer branches | | online branch | |
| `content` | the content file system: mods' mounts and overrides, the cookers ([modding.md](modding.md)) | yes | yes | | | |
| `script` | mod code as WebAssembly, on the game's wasm3 ([modding.md](modding.md) section 5) | yes | | | | |
| `edit` | the editor's link: the game held in edit mode ([editor.md](editor.md)) | yes | yes | | | |
| `facade`, `engine` | stage B's contracts the games implement, stage D's shared game code ([DESIGN.md](DESIGN.md) section 8) | | | | yes (empty) | |

Pins on 2026-12-21 (each game's `dev`): all four v0.1.10. The `net` module is on `dev`
too, so a multiplayer build takes it from the same release as the rest.

## 4. Shared and not shared

**Shared now (one copy, in the engine):** the OS layer, the profiler and job pool, the Vulkan device and its safety net, the
pad's output, the PS2 runtime for rac1 and rac3 (with their forms), the GS replica on the GPU for rac2, the network layer,
the mods' file system and the editor's link, and the tools: `tools/editor/` (the level editor), `tools/cook/`,
`tools/net_server/` (`rac-net-server`), `tools/net_play/`, `tools/behav_trace/`, `tools/bridge/`, `tools/inventory/`,
`tools/rac_setup/` (the setup and updates, [setup.md](setup.md): Deadlocked's; the others have their own still).

**Each game's own (in its repository):** the game's code (ported by hand in rac1; recompiled from the player's disc in rac2,
rac3 and Deadlocked, with hand-written parts), its levels and objects, its menus and options, its **renderer** (the MRP,
section 5), its saves and settings, its setup, its file formats, its debug tools and its mod SDK. rac2 and Deadlocked still
carry their own copies of much of the PS2 runtime (sound, movies, VU, kernel) that rac1 and rac3 now take from `ps2`.

**Planned to be shared** ([native-engine.md](native-engine.md)): one native scene renderer (`rac::scene`), the
camera ([camera.md](camera.md)), native objects and classes in place of the PS2 memory layout, IEEE floats, and in the end
no emulated memory and no recompiled code in any game.

## 5. The big systems

### Rendering

- **The games draw their own frames today.** rac1's MRP (`src/game/render/`), rac2's and rac3's MRPs read the game's PS2
  draw lists and draw them with modern GPU code on OpenGL, Vulkan or Metal. The engine gives them the **Vulkan device**
  (`vk`), the **safety net** (`vk_safety`) and, for rac2, the **GPU device facade** (`rac::gpu::Device`, Vulkan or Metal).
- **The GS** (the PS2's graphics chip): rac1 and rac3 keep a replica as the faithful reference, in `ps2`'s `gs_emu` forms;
  rac2 draws through the engine's `gs` and `gs_gpu` (the replica's work on the GPU, [gs.md](gs.md) section 10).
- **Next**: `rac::scene`, the shared native scene renderer (world, objects, sky, shadows, effects, UI), fed by host data
  instead of PS2 draw lists ([native-engine.md](native-engine.md),
  section 4). rac1's native world and character renderer is on its branch `native/world-renderer`, off by default.

### Sound and movies

The games' sound runs on 989snd, the PS2 sound driver (OpenGOAL's reimplementation). Its IOP side and the audio streams
are `ps2`'s `iop` group (forms rac1 and rac3; `snd989_bank.h`), the movies' hardware is the `movie` group (MPEG-2 through
FFmpeg's libavcodec when found). The output mix and the speakers are the game's; the engine gives the limiter
(`audio`). rac2 and Deadlocked still have their own copies.

### Memory

The PS2's 32 MB of EE memory, the scratchpad, the memory journal (writes recorded so a run can be undone), the accessors
and the bridge guard's hooks are `ps2`'s `ee_memory` (`src/rac/ps2/ee_memory.*`, `ee_journal.h`, `ee_guard.h`;
`RAC_KNOB_EE_SESSION` picks rac1's session RAM). The games' state still lives there; each game moves it to native data in
stages (rac1: its `docs/emulated-memory.md`, stage 7 under way), and the native engine plan removes it.

### Saves and settings

Not in the engine: each game reads and writes its own memory card image, saves and settings, in the folders its
`RAC_GAME_APP_NAME` names (rac1: its `docs/saves.md`). A shared save format comes with the native objects; per-player
options in saves are being designed in rac1's multiplayer work.

### Input

The games map keys and pads themselves. The engine's `pad` writes to the pad (rumble, the DualSense's reports and, with
`net`, each player's light bar colour), and `net`'s `pad_record` is the shared format of a frame's input on the wire.

### Online and multiplayer

`rac::net` ([online.md](online.md) section 9; the screens: [online-ui.md](online-ui.md)) is opt-in (on `dev`; it was on the
branch `net` until 2026-12-19). It is UDP with its own reliability, encrypted connections, and on top:

- **`Session`** (host, guests, the player table) and **`LobbyModel`** (host, join by code or address, the LAN list, the
  recent games) for a game's menus; **session codes** like `K7QM-2XA`, the full code `K7QM-2XA@relay#key` carrying the
  host's key (9.27);
- **the relay** (`rac-net-server --relay`, UDP 47110) for players behind routers, with **hole punching** to a direct path;
- **the network directory**: a public list of open games per game over HTTPS. The server is its own project,
  rac-native-network; the engine's client (`directory.h`) uses **`rac.daino.dev`** by default, and the player can set
  another server (9.26);
- the play models: **Lockstep** (every machine runs the same frames from the same inputs), **rollback**, **drop-in** joins,
  **StartGate** (everyone starts together from a lobby, 9.28), and the co-op pieces the games share (`pad_record`, `state_sync`,
  `coop.h`);
- for the menus: **`TextPad`**, an on-screen keyboard's model (keys for a code or a name) that a game draws in its own
  style, shown only to a player on a controller (online-ui.md).

Games use it on branches: rac1's multiplayer (split screen, LAN, online, co-op / free / independent modes) on
`local/split-screen` and `claude/project-thread-hm1caj`, with its players' guide `docs/multiplayer.md`; rac3's online
adapter (step A). Every game stays apart: the handshake refuses another game id, protocol or simulation build.

### Mods and the editor

`content` mounts mods over the disc's files and runs the cookers; `script` runs mod code as WebAssembly; `edit` holds the
game in edit mode for the editor (`tools/editor/rac_editor.py`): [modding.md](modding.md), [editor.md](editor.md). rac1
takes `content` and `edit`; its plugin SDK (ABI 20 on rac1's `native/1.0` of 12-14) has the first typed services (modding.md, section 13).

## 6. Where to read next

- [DESIGN.md](DESIGN.md): the layout, the rules (dependencies, the env-var rule, versioning), the staged migration A to D.
- [a5.md](a5.md): the PS2 runtime's groups and forms; [compat.md](compat.md): each game's last passing engine.
- [online.md](online.md), [modding.md](modding.md), [gs.md](gs.md), [gpu-device.md](gpu-device.md), [camera.md](camera.md).
- Each game's own docs: rac1 `docs/engine.md` (rac1 on the engine, module by module), rac2 `docs/native.md`, rac3
  `docs/native.md`, Deadlocked `docs/plan.md`.
