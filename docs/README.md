# rac-engine: the documents

One list of every document, with the branch it is on today. The engine's work runs on many branches that merge into
`engine-1.0` (and `engine-1.0` into `main` at the first engine version's final merge), so a document may not be on the
branch you are reading yet: the third column says where to find it. This list lives on `engine-1.0`; it is kept current
as branches merge (last checked 2026-12-14: `engine-1.0` 810eae5, `net` ea33133, `design/modding` 443a8df, `design/native` 9e7e8a9).

**Start here:** [overview.md](overview.md): how the engine and the four games fit together (what a game describes, the
modules and who uses them, what is shared and what is not, rendering, sound, memory, saves, input, online play, mods).
It is on `engine-1.0`.

**For players and modders** (how to use something, not how it is built):

| Document | What it is for | Branch |
|----------|----------------|--------|
| [editor.md](editor.md) | Editing RAC1's original levels with the editor (`tools/editor/rac_editor.py`): what you need, the steps, playing the result | `design/modding` |
| [online-ui.md](online-ui.md) | The online screens every game shares: host, join, codes, LAN list, the public list of games, the on-screen keyboard, the messages a player sees | `net` |
| rac1 [`docs/multiplayer.md`](https://github.com/RAC-Native/rac1-native-game/blob/claude/project-thread-hm1caj/docs/multiplayer.md) | How to play RAC1 together: split screen, LAN, over the internet with a relay and a code (`rac-net-server --relay`) | rac1 `claude/project-thread-hm1caj` |

**Design and architecture:**

| Document | What it is for | Branch |
|----------|----------------|--------|
| [overview.md](overview.md) | The engine and the games: modules, pins, what is shared, the big systems | `engine-1.0` |
| [native-engine.md](native-engine.md) | The native engine plan: what is still emulated or recompiled, and how each part becomes native code for today's hardware | `design/native` |
| [native-level.md](native-level.md) | A game's levels (RAC2, RAC3, Deadlocked) on the native world renderer: what each game does | `design/native` |
| [DESIGN.md](DESIGN.md) | The engine's layout, how a game plugs in, the build, versioning, the env-var rule, the staged migration (A to D) | all |
| [native-engine.md](native-engine.md) | The native engine: what is still emulated or recompiled per game, the native systems that replace it, their order, lighter tests | `design/native` |
| [shared-code.md](shared-code.md) | What each game drops for the engine's copy: the files, where they are here, which games still have theirs | `design/native` |
| [shared-collision.md](shared-collision.md) | The four games' collision queries as one module: how a game takes it, what each game changed, how it is checked | `design/native` |
| [shared-anim.md](shared-anim.md) | The poses of the mobys' joints as one module: how a game takes it, how it is checked | `design/native` |
| [shared-moby.md](shared-moby.md) | The mobys in the level's grid, groups and sets, and their matrix and place, as one module: how a game takes it, what each game changed, how it is checked | `design/native` |
| [shared-math.md](shared-math.md) | The four games' vector maths, random numbers, springs and seeks as one module: what differs between them, where each routine is, how a game takes it | `design/native` |
| [compat.md](compat.md) | For each game, the engine commit its gate last passed on | all |
| [inventory.md](inventory.md) | The host modules rac1 and rac3 both carry, and what each holds | all |
| [a5.md](a5.md) | Stage A5: the PS2 runtime's interpreters and replicas moved into `rac::ps2` | `engine-1.0` |
| [a5-gs-movie.md](a5-gs-movie.md) | A5's last groups, `gs` and `movie`: a plan | `a5-plan-gs-movie`, `integ/a5-engine-net` |
| [camera.md](camera.md) | The shared camera: the first game code meant to live once in the engine | all |
| [control-styles.md](control-styles.md) | Movement and aiming styles (Original / Modern) in every game: rac1's modern aim, RAC3's and RAC2's own schemes, the `rac::control` plan | all |
| [options-menu.md](options-menu.md) | One options structure for every game: a Controls section (controller, style tabs, buttons, mouse, feedback) | all |
| [menu-pointer.md](menu-pointer.md) | The mouse in the games' own menus (`rac::ui`): items, pointer, capture, cursor; rac1 first | all |
| [profiler-lanes.md](profiler-lanes.md) | The profiler with lanes (DESIGN 12.8, 12.9) | `engine-1.0` |
| [gpu-device.md](gpu-device.md) | The GPU device facade (DESIGN 12.2) and its Vulkan device | `engine-1.0` |
| [d3d12.md](d3d12.md) | Direct3D 12 beside Vulkan on Windows, behind `rac::vk`: how it works, how a game takes it, what is missing | `claude/project-thread-fnaway` |
| [metal-facade.md](metal-facade.md) | What the Metal device needs for the facade | `design/gs` |
| [gs.md](gs.md) | `rac::gs`: the GS replica's GPU core shared by rac2 and Deadlocked | `engine-1.0` |
| [gs-g6.md](gs-g6.md) | G6: rac2 draws through the GS module (plan) | `engine-1.0` |
| [deadlocked.md](deadlocked.md) | Deadlocked on the engine: the attachment plan | `design/deadlocked-plan`, `dl/coop` |

**Online play (`rac::net`):**

| Document | What it is for | Branch |
|----------|----------------|--------|
| [online.md](online.md) | The online design (sections 1-8) and the code as built (section 9: protocol, transport, sessions, relay, LAN list, NAT punching, `rac-net-server`, lockstep, co-op slots, the network directory and `rac.daino.dev` (9.26), the host's identity in codes (9.27), StartGate (9.28), the change log 9.x) | `net` (an earlier draft on `engine-1.0`) |
| [online-n0.md](online-n0.md) | N0: players, views and the input record in the game contracts | `net` |
| [online-ui.md](online-ui.md) | The lobby and session UI flow, `LobbyModel` | `net` |

**Modding, content and tools:**

| Document | What it is for | Branch |
|----------|----------------|--------|
| [modding.md](modding.md) | How the engine loads content that is not the disc's: mods, levels, the SDK, the editor's design | `design/modding` |
| [`sdk/README.md`](../sdk/README.md) | What a mod's code is written against: the per-game profiles | `design/modding` |
| [skins.md](skins.md) | Skins for all four games' heroes, per player and online: design, plan, `rac::skin` (S1) | `claude/project-thread-qqsctj` |

## How these documents are kept

- Every change to the engine that a player, a modder or a game thread can notice updates the document that describes
  it in the same change, or right after it, with the commit that it follows named.
- A design document keeps its log (the numbered "Built" sections) as it is; a player's guide says only what is true
  today and carries the date and commits it was checked against.
- New documents are added to this list, with their branch, when they are pushed.
