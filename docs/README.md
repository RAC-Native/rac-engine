# rac-engine: the documents

One list of every document. Since 2026-12-19 the engine has one development branch, `dev`, and every document below is on
it (`main` holds the engine of the released games and gets `dev` at a release: see [branches.md](branches.md)). The
releases are tags `vX.Y.Z` on `dev`; the change log is [CHANGELOG.md](../CHANGELOG.md). Last checked 2026-12-21, `dev`
the v0.1.10 release.

**Start here:** [overview.md](overview.md): how the engine and the four games fit together (what a game describes, the
modules and who uses them, what is shared and what is not, rendering, sound, memory, saves, input, online play, mods).

**For players and modders** (how to use something, not how it is built):

| Document | What it is for |
|----------|----------------|
| [editor.md](editor.md) | Editing RAC1's original levels with the editor (`tools/editor/rac_editor.py`): what you need, the steps, playing the result |
| [online-ui.md](online-ui.md) | The online screens every game shares: host, join, codes, LAN list, the public list of games, the on-screen keyboard, the messages a player sees |
| rac1 [`docs/multiplayer.md`](https://github.com/RAC-Native/rac1-native-game/blob/dev/docs/multiplayer.md) | How to play RAC1 together: split screen, LAN, over the internet with a relay and a code (`rac-net-server --relay`) |

**Design and architecture:**

| Document | What it is for |
|----------|----------------|
| [overview.md](overview.md) | The engine and the games: modules, pins, what is shared, the big systems |
| [branches.md](branches.md) | The branches (`dev`, `main`, short-lived work) and the releases: how a game pins a release |
| [native-level.md](native-level.md) | A game's levels (RAC2, RAC3, Deadlocked) on the native world renderer: what each game does |
| [DESIGN.md](DESIGN.md) | The engine's layout, how a game plugs in, the build, versioning, the env-var rule, the staged migration (A to D) |
| [native-engine.md](native-engine.md) | The native engine: what is still emulated or recompiled per game, the native systems that replace it, their order, lighter tests |
| [shared-code.md](shared-code.md) | What each game drops for the engine's copy: the files, where they are here, which games still have theirs |
| [shared-collision.md](shared-collision.md) | The four games' collision queries as one module: how a game takes it, what each game changed, how it is checked |
| [shared-anim.md](shared-anim.md) | The poses of the mobys' joints as one module: how a game takes it, how it is checked |
| [motion.md](motion.md) | Pictures between two steps of a game: how a game takes it, how it is checked |
| [shared-moby.md](shared-moby.md) | The mobys in the level's grid, groups and sets, and their matrix and place, as one module: how a game takes it, what each game changed, how it is checked |
| [shared-logic.md](shared-logic.md) | A crate shared by three games (`logic`), what the level still does and how to check the shared behaviour |
| [shared-math.md](shared-math.md) | The four games' vector maths, random numbers, springs and seeks as one module: what differs between them, where each routine is, how a game takes it |
| [compat.md](compat.md) | For each game, the engine commit its gate last passed on |
| [inventory.md](inventory.md) | The host modules rac1 and rac3 both carry, and what each holds |
| [a5.md](a5.md) | Stage A5: the PS2 runtime's interpreters and replicas moved into `rac::ps2` |
| [a5-gs-movie.md](a5-gs-movie.md) | A5's last groups, `gs` and `movie`: a plan |
| [camera.md](camera.md) | The shared camera: the first game code meant to live once in the engine |
| [control-styles.md](control-styles.md) | Movement and aiming styles (Original / Modern) in every game: rac1's modern aim, RAC3's and RAC2's own schemes, the `rac::control` plan |
| [kept-settings.md](kept-settings.md) | The settings kept with each saved game (`rac::kept`): what is kept, the file beside the save, how a game takes it |
| [options-menu.md](options-menu.md) | One options structure for every game: a Controls section (controller, style tabs, buttons, mouse, feedback); the display and graphics settings and their file (`rac::settings`) |
| [bug-fixes.md](bug-fixes.md) | The Bug Fixes page of every game: what belongs there, the rules, the shared switches (`rac/settings/bug_fixes.h`) |
| [progress.md](progress.md) | The launcher's `progress.json` (module `progress`): the planet played, the ones reached, the time; how a game takes it |
| [audio-output.md](audio-output.md) | The sound between the mirror and the device: Speakers (5.1, 7.1), the high precision mix, the device's queue; how a game takes them |
| [menu-pointer.md](menu-pointer.md) | The mouse in the games' own menus (`rac::ui`): items, pointer, capture, cursor; rac1 first |
| [profiler-lanes.md](profiler-lanes.md) | The profiler with lanes (DESIGN 12.8, 12.9) |
| [gpu-device.md](gpu-device.md) | The GPU device facade (DESIGN 12.2) and its devices: Vulkan, Metal, the Wii U's GX2 (Direct3D 12: [d3d12.md](d3d12.md)) |
| [d3d12.md](d3d12.md) | Direct3D 12 beside Vulkan on Windows, behind `rac::vk`: how it works, how a game takes it, what is missing |
| [input-delay.md](input-delay.md) | The delay from the pad to the screen with V-Sync on: the queue in front of the display, the wait before the input (`rac::platform::FrameWait`), how a game takes it and measures it |
| [gs.md](gs.md) | `rac::gs`: the GS replica's GPU core shared by rac2 and Deadlocked |
| [gs-g6.md](gs-g6.md) | G6: rac2 draws through the GS module (plan) |
| [world.md](world.md) | The shared world (module `world`): the facts kept across levels and players, phase 1 |
| [player-activities.md](player-activities.md) | What one player does while the world goes on, who controls and watches, how the players decide together |
| [graphics.md](graphics.md) | The plan for sharing the four games' enhanced graphics, what each game must give and in what order |
| [pixel-light.md](pixel-light.md) | Lights per pixel on the models (`rac/scene/shaders/model_light.glsl`): what it has, how a renderer takes it |
| [water.md](water.md) | Water that reacts (`rac::water`, `rac/look/water_glsl.h`): waves around the view from what moves in the water, how a game takes it |
| [gs-paused-frames.md](gs-paused-frames.md) | The GS core keeping a paused frame at render resolution, for the host menus |
| [pad-choose.md](pad-choose.md) | Choosing which gamepad plays (`rac::pad::Chooser`): the module and how each game hooks it up |
| [crash-reports.md](crash-reports.md) | What the player is told when a game crashes (`rac::crash`): the report, the message, how a game takes it; the next start's question, safe mode (`rac::safe_start`) |
| [deadlocked.md](deadlocked.md) | Deadlocked on the engine: the attachment plan |

**Online play (`rac::net`):**

| Document | What it is for |
|----------|----------------|
| [online.md](online.md) | The online design (sections 1-8) and the code as built (section 9: protocol, transport, sessions, relay, LAN list, NAT punching, `rac-net-server`, lockstep, co-op slots, the network directory and `rac.daino.dev` (9.26), the host's identity in codes (9.27), StartGate (9.28), the change log 9.x) |
| [online-n0.md](online-n0.md) | N0: players, views and the input record in the game contracts |
| [online-ui.md](online-ui.md) | The lobby and session UI flow, `LobbyModel` |
| [net-game.md](net-game.md) | Multiplayer in a game: what the engine has, what a game must give (for whoever brings online play to another game) |
| [mp-ui.md](mp-ui.md) | The multiplayer menus' view models (`rac::ui::mp`), part of the optional `rac::net` build |
| [game-chat.md](game-chat.md) | The players and their screens beside the game (`rac::ui::mp::GameChat`), what the player chooses and what the game draws |
| [screen-share.md](screen-share.md) | Sharing a player's screen with the others, the codec, the messages, the choice of quality and how a game takes it |

**Modding, content and tools:**

| Document | What it is for |
|----------|----------------|
| [ps2-card.md](ps2-card.md) | PS2 memory cards as files (module `ps2_card`): images, PCSX2's folder cards, a game's saves imported and exported |
| [modding.md](modding.md) | How the engine loads content that is not the disc's: mods, levels, the SDK, the editor's design |
| [mods-menu.md](mods-menu.md) | The mods folder, the player's choices and the Mods page (`rac::mods`): what a game does to have them |
| [pcsx2-packs.md](pcsx2-packs.md) | PCSX2 texture packs, renderer support, limits and measured filename coverage |
| [`sdk/README.md`](../sdk/README.md) | What a mod's code is written against: the per-game profiles |
| [other-games.md](other-games.md) | One game's content in another: finding the installed games and their discs, what differs, how something is asked for and kept |
| [setup.md](setup.md) | The setup and the updates the games share (`tools/rac_setup`): what they do, what a game has, moving a game over |
| [codegen.md](codegen.md) | The code generators the games share (`tools/codegen`): one body for the levels' functions and the rest |
| [skins.md](skins.md) | Skins for all four games' heroes, per player and online: design, plan, `rac::skin` (S1) |
| [fur.md](fur.md) | Short fur over a skinned model: how it is drawn, the groom, what a game does (`rac::fur`) |
| [glyphs.md](glyphs.md) | The games' lettering and pad buttons at the output's resolution, from our own outlines (`rac::glyphs`) |

## How these documents are kept

- Every change to the engine that a player, a modder or a game thread can notice updates the document that describes
  it in the same change, or right after it, with the commit that it follows named.
- A design document keeps its log (the numbered "Built" sections) as it is; a player's guide says only what is true
  today and carries the date and commits it was checked against.
- New documents are added to this list when they land on `dev`. A document still on a work branch is listed once it is merged.
