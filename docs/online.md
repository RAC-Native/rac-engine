# rac-engine: online play (design, first draft, 2026-12-10)

Research and design only: no code changes come with this document. It answers the user's request of 2026-12-10: an engine
with online play built in, so that the original multiplayer of RAC3 (Up Your Arsenal) and Deadlocked can be played again
without the dead original servers, with new modes and online co-op of single-player missions, later also in rac1 and rac2.

Inputs, all read on 2026-12-10:

- this repository at `engine-1.0` `1f8ab7d`: [DESIGN.md](DESIGN.md) (sections 3, 7, 12), [camera.md](camera.md), [compat.md](compat.md);
- rac3-native-game main `e6d33bd`: `docs/reversing/multiplayer.md` (M11, M16), `docs/status.md`, `docs/native.md`,
  `docs/performance.md`, `docs/decisions.md`;
- deadlocked-native-game main `8fb60ae` (read only): `docs/decisions.md` (D3), `docs/plan.md` (phase 8), `docs/analysis.md`,
  `docs/reversing/disc_and_loader.md` (section 2.1), `docs/reversing/boot_and_main.md`;
- community work, from its public pages only (not its code): the Horizon Private Server
  ([horizon-server](https://github.com/Horizon-Private-Server/horizon-server)), a Medius server emulator, MIT, made to revive
  Deadlocked online, with Medius, DME, NAT and universe-information servers (C#/.NET, Docker, SQL Server); and
  `deadlocked-patch` (RatchetModding / Dnawrkshp), PS2-side patches for clients of that server (game rules, game modes, a map
  loader). What either does in detail is **not checked here**: claims about them below say "to read" where they matter.

Words used: **SCE-RT** is Sony's online middleware as the games link it: **Medius** (accounts, lobbies, game lists, stats;
`MediusClientLibrary`), **DME** (the in-game message layer, `dme_client`), `rt_comm` / `rt_udp` / `rt_p2p` (the transport),
`rt_ssl` / `rt_cert` / `rt_crypt`. **DNAS** is Sony's disc authentication. **MLS / MAS / MPS** are Medius' lobby,
authentication and proxy servers.

## 1. Where the ports stand today

Neither port reaches any network code. Both reached the same conclusion independently: the online stack is not ported.

### RAC3 (rac3-native-game)

- **Multiplayer is another program.** The main menu's MULTIPLAYER leaves the story's executable with LoadExecPS2 for
  `I5BOOTN.ELF` (multiplayer.md section 0). That ELF is the story's core relinked with the network libraries (3.5 times the
  core code) plus its own front end, where the 17 multiplayer levels (39..55) load. Nothing passes between the two programs
  but the boot-options string.
- **The port stops at the menu.** The host does not implement LoadExecPS2, and `scePadEnd` is not a host stand-in, so the game
  spins at 100% CPU in libpad's RPC retry loop (multiplayer.md section 0). `rac3-unpack` already unpacks `I5BOOTN.ELF` (the
  setup writes `assets/dumps/rac3_mp_main.bin`).
- **Before any network work, RAC3 needs** (multiplayer.md section 0, steps 1 to 4, then section 2): LoadExecPS2 in the host;
  the multiplayer core and front end as generated units; the dispatcher's tables per program (both cores put different code
  at 0x100000..0x241b80); the IOP answering the network modules (DEV9, the stack, DNAS) as a PS2 with no network adapter; the
  17 levels' units (level 40 the reference); split screen (the draw frame is edited for one pass per view); two to four pads
  (multitap).
- Online play (DNAS / NetGUI) is declared out of scope (`docs/status.md`, the plan's last lines).

### Deadlocked (deadlocked-native-game, Matteo's; paused at `8fb60ae`)

- **The online stack is linked into the core and the boot module** (analysis.md): Medius, DME, `rt_*`, SSL / x509 / SHA1,
  UPnP, `libnet`. The record at 0x1e9a000 is **the online lobby**: an HTML-like browser (`CPage`, `CHttp`, `CCookie`, tag
  modules, `LoginTagModule`, `CreateGameTagModule`), about 2,346 functions, resident in multiplayer (the game's memory top is
  set just below it for level ids 41..80).
- **Decision D3**: SCE-RT, SSL, DNAS, `libnet` and the HTML lobby are not ported; their entry points from game code become
  host stand-ins that report "offline"; game logic is never edited to remove online paths. The stand-ins themselves are not
  written yet (the port is in phase 1, single player).
- **Phase 8 (last)**: story co-op (levels 21..35, the same code as 1..15 with their own map data) and local multiplayer
  (one shared image for 41..54 and 61..74) in split screen with bots. The renderer already takes the game's viewport list.
- The plan names the path this document builds on: "a future, separate project could talk to a community server through a
  host implementation of the SCE-RT boundary".

### rac1 and rac2

No multiplayer in the originals: one hero, one view, one pad. Online there is new game code (a second hero), not a port.

### The engine

- `engine-1.0` has no network module (DESIGN.md 12.5: "online play stays out").
- DESIGN.md 12.3 already asks every contract naming the camera, the hero or the pad to take a view or player index, with
  `kMaxViews` from the description, and says 1 for rac1 to rac3. **That is wrong for RAC3**: its multiplayer program is split
  screen for two to four players (multiplayer.md section 2, items 4 to 7). RAC3's description must allow 4 (one view stays the
  only case run until the multiplayer program runs). Section 4 below states the fix; DESIGN.md 12.3 now points here.

## 2. What the ports already give an online design

Three properties of the ports are rare and decide the architecture:

1. **The simulation is deterministic and proven so.** rac3 runs tours with a fixed clock (`RAC3_CLOCK`), one game frame per
   host frame, and its gate compares the EE RAM hash of every frame (`RAC3_RAMHASH`) and the behaviour trace against goldens:
   byte-identical across builds and runs. The only non-determinism found was in pictures, never in RAM (status.md A2). rac1 has
   the same (R1BT goldens, `RAC1_SECTION_SYNC` for deterministic streaming). Two machines given the same inputs compute the
   same game.
2. **The whole game state is a known, bounded memory.** The EE's 32 MB, the scratchpad, VU0 / VU1 memory, the IOP-side
   state the host models, and the host's own native state. Nothing is hidden in a closed library.
3. **The games already have local multiplayer and co-op** (RAC3: 2 to 4 players split screen; Deadlocked: 2-player story co-op
   and local multiplayer with bots). A remote player can be **a local player slot whose pad comes from the network**.

Together they make input synchronisation (lockstep, then rollback) possible on the original code, unchanged, for any mode the
game can already play locally. That is the opposite of the usual situation for a port, where the original sim is a black box.

## 3. The options

### A. Keep the original protocol: a host implementation of SCE-RT

The game's own network code runs (or its API is answered by the host) and speaks Medius / DME to a server.

- **A1, at the hardware**: model the DEV9 / SMAP adapter and the IOP's stack (as PCSX2 does) and let all of SCE-RT, DNAS and
  the lobby run generated or interpreted. Most faithful, least native: the 2,346-function lobby browser, SSL in MIPS, DNAS
  (needs bypassing as the PS2 community does). Against every rule of the ports (D3; "native, not emulated").
- **A2, at the SCE-RT boundary** (D3's stand-ins, given a real implementation): the host implements the `rt_*` / Medius / DME
  client API natively in C++, on real sockets, speaking the wire protocol to a Medius server (Horizon, or the engine's own).
  The game's in-game messages (its own replication, written by the original developers for 8 to 10 players over 2004
  internet) travel unchanged. The HTML lobby is replaced by a native menu that calls the same Medius requests.

For: the original modes work as designed, with the original's own replication, for the original player counts; the game logic
is not touched. Possibly **cross-play with players on PS2 / PCSX2** through Horizon.

Against: the original netcode's quality (host migration, latency hiding, cheating) is what it was; each game's SCE-RT boundary is
a separate reverse-engineering job (the entry points, the message formats); cross-play needs byte-compatible messages and the
same patches as the community's clients. **Horizon's clients run `deadlocked-patch`, code the server has the PS2 load into EE
RAM** (to read: how it is delivered). A recompiled port does not run MIPS it was not built with; it would have to run such code
on the EE interpreter the ports keep for the oracle, or re-implement each patch natively. Talking to Horizon's servers is also a
question for its maintainers, not only a technical one.

### B. New engine netcode (`rac::net`)

The engine owns the transport, sessions and synchronisation; the game's own network code stays a stand-in that says "offline".

- **B1, input synchronisation on the deterministic sim** (delay-based lockstep first, then rollback as GGPO and its successors
  do). Each machine runs the full game; only pads travel (a few bytes per player per frame). A remote player is a local player
  slot. Needs: every input to the sim through one per-frame, per-player record; no wall clock, host randomness or load timing
  in the sim; for rollback, a state snapshot and restore plus a re-simulation without presentation. Scales to 2 to 4 players
  well, 8 to 10 poorly (everyone waits for the slowest peer; the snapshot grows with nothing). Desync detection is free: the RAM
  hash the gate already computes, exchanged every N frames.
- **B2, authoritative server with snapshot replication and client prediction** (the Quake / Source model). A headless server
  runs the sim; clients send inputs and receive entity state. Needs a native entity model with stable network ids, a per-field
  replication description, prediction and reconciliation of the local hero: that is stage D's `MobyPool` / `ClassRegistry`
  (DESIGN.md section 7), which does not exist yet. The right model for new modes, large lobbies, drop-in / drop-out, anti-cheat.
  Not possible on the original code as it is.
- **B3, the game's own messages on the engine's transport.** A2's DME boundary, but the backend is `rac::net` instead of a
  Medius server: the original modes keep their original replication, carried by the engine's sessions, NAT traversal and relay.
  A2 and B3 share the work at the boundary; only the backend differs.

## 4. What the engine contracts must account for now

Cheap now, an API break later. None changes what a game runs today; each is a rule or an index added before the contract
ships.

1. **Players, views and pads are separate indices.** `PlayerId` (who is in the game, local or remote), `ViewId` (what is drawn,
   0 .. `kMaxViews` - 1), the pad slot (a device). A local player has a view and a pad; a remote one has neither on this
   machine. DESIGN.md 12.3 takes one index for all three; it should take the two types from the first contract (camera C2, the
   hero's view, the pad's input). The description gives `kMaxPlayers` (RAC3 4 locally, more online; Deadlocked 2 co-op,
   4 locally) beside `kMaxViews` (**RAC3 4, not 1**: section 1).
2. **Input is a record, per player, per sim frame.** The host turns devices into a fixed, serialisable pad record (buttons,
   sticks, pressures) per player slot before the frame, and the game reads only that. This is how rac3's pad script and
   `RAC3_HOST_INPUT` already work for tours; it becomes the contract (`rac::pad` gains the record and the slot, not the
   devices). Mouse look, free camera and other host-only inputs either become part of the record or stay out of the sim.
3. **The sim is deterministic by contract, not only by test.** No wall clock (`RAC3_CLOCK`'s rule for all), no host
   randomness, no thread-timing in sim-visible state, streaming and disc reads completed at sim-defined frames
   (`RAC1_SECTION_SYNC`'s rule) whatever the machine's disc speed. Floating point already has its flags
   (`-frounding-math -ffp-contract=off`, section 4 of DESIGN.md); every engine module the sim reaches keeps to them, across
   compilers and OSes (Windows / macOS / Linux, x86-64 and AArch64: to prove with the same tour on each, RAM hash compared).
   Native ports of game functions (stage C, D) are checked against this as against the goldens.
4. **Sim and presentation are separate steps.** One call advances the sim one frame from the input records; another presents
   (GS / VU1 output, sound, rumble). Rollback re-runs the first without the second; a server runs it with no GPU. The ports
   are close (headless runs exist; `RAC3_AUDIO_DEVICE=null`) but the game's own frame still drives the GS. To state in stage B.
5. **State save and restore.** One engine call takes the whole sim state into a buffer and puts it back: EE RAM, scratchpad,
   VU memory, the modelled IOP / SIF / timers, the host modules' sim state. Rollback needs it at frame rate, so it must be
   incremental (dirty pages since the last snapshot, as `memory_reserve` / commit in `rac::platform` make possible) or cheap
   enough (32 MB per frame is too much). Also gives save states, instant retry, replays and the editor's play-in-editor.
6. **Entities have stable identities** (stage D): `MobyPool` gives each moby a network-stable id and its class a field list
   that says what is replicated. Written in from the start of stage D, not after.
7. **Nothing of the game names a network.** The engine's `rac::net` and the game's description meet at the stand-ins (D3's
   boundary: the game says "offline" or calls the session) and at the player table. No `#if` on online builds in game code.

## 5. Recommendation

**One engine module, `rac::net`, with a shared session layer and two synchronisation models; the original protocol only as an
optional adapter.**

- **Session layer** (all modes): UDP transport with reliability, ordering and encryption (an existing library, chosen in
  phase N1: GameNetworkingSockets, ENet or yojimbo are the candidates to compare), NAT traversal with a relay fallback,
  lobbies and invites, a small engine server (lobby + relay) that anyone can host. No accounts at first.
- **Model 1, input sync (B1)**: the first online feature, for 2 to 4 players: **online co-op of Deadlocked's story, online play
  of RAC3's and Deadlocked's local multiplayer modes, later any co-op the engine adds to rac1 / rac2**. Built on section 2's
  determinism, it needs no game-specific netcode at all: every mode the game plays in split screen plays online.
  Delay-based first (LAN, low ping), rollback once state save is fast and the sim runs well above real time (the
  performance work Daino already asked for, after the ports).
- **Model 2, the game's own messages (B3, A2's boundary)** for the original online modes at their original player counts
  (8 to 10). Per game, the DME / Medius boundary implemented on `rac::net`'s sessions. Comes after model 1 because it needs
  the boundary reversed per game.
- **Model 3, authoritative replication (B2)** for new engine-native modes, after stage D gives native entities. Planned in the
  contracts now (section 4, item 6), built later.
- **A Horizon-compatible adapter** (A2 against Horizon) only if the user wants cross-play with PS2 / PCSX2 players and the
  Horizon maintainers agree. Model 2's boundary is the same work, so the option stays open at no extra cost.

Why this order: model 1 reuses what the ports already proved and serves every game, co-op included; model 2 is per-game
reverse engineering on top of it; model 3 waits for stage D, which the engine needs anyway.

## 6. Phased plan

Each phase is a branch of its own, documented and gated as stage A's were; nothing reaches `main` before the first engine
version's merge.

| phase | what | depends on | proof |
|---|---|---|---|
| N0 (now) | the contracts of section 4: `PlayerId` / `ViewId` / pad slot in camera C2 and the first stage-B facades; RAC3's `kMaxViews` 4; the pad record; the determinism rules written into DESIGN.md | nothing | the descriptions compile against the contracts; every object byte-identical (as camera C2) |
| N1 | local multiplayer in the ports: RAC3's second program (multiplayer.md section 0, steps 1 to 4) and its split screen; Deadlocked's phase 8 (Matteo's repo, his timing). The pads per slot through the record | rac3 stage 2 onward; Deadlocked phase 8 | each game's gate; a split-screen tour as a golden |
| N2 | `rac::net` session layer: transport library chosen and wrapped, the engine's lobby / relay server (a headless program in this repo), connection tests between Linux, Windows and macOS | N0 | loopback and LAN tests; NAT behind two routers |
| N3 | determinism across machines: the same tour on Linux / Windows / macOS, x86-64 / AArch64, RAM hash compared every frame; streaming sync where it is not yet | N0 | identical RAM hashes on every platform |
| N4 | model 1, delay-based lockstep: remote players as local slots, desync detection by RAM hash, a resync by state transfer | N1, N2, N3, state save (section 4 item 5, first form) | a two-machine tour whose traces equal a local two-pad tour's golden |
| N5 | state save incremental, sim / presentation split, rollback | N4, the performance work | rollback of 8 frames within the frame budget on the target machines |
| N6 | model 2 per game: the DME / Medius boundary reversed (RAC3's `I5BOOTN` core, Deadlocked's core), D3's stand-ins given the session layer, the native lobby menus | N1, N2 | an original online mode with 8 players across machines |
| N7 | model 3 after stage D: replicated entities, a headless authoritative server, new modes; rac1 / rac2 co-op as new game code | stage D | to define then |

New modes (Daino's examples: single-player missions in multiplayer, new rules) come in two kinds: those the original code can
express (rules changed through the description, as the community's patches change Deadlocked's) ride on models 1 and 2;
those it cannot (new entities, many players in a story level) wait for model 3.

## 7. Open questions for the user

1. **Cross-play with PS2 / PCSX2 players** through the community's Horizon servers: wanted? It decides whether model 2 speaks
   Medius exactly (and talks to the Horizon maintainers) or only the engine's own protocol.
2. **Who hosts servers**: a project server, player-hosted only, or both. Model 1 and 2 work peer-hosted with a relay; model 3
   wants dedicated servers.
3. **Deadlocked's boundary** is in Matteo's repository: its stand-ins (D3) and phase 8 are his. This design asks nothing of it
   now; N1 and N6 for Deadlocked need his agreement on timing.

## 8. Not checked

- Horizon's protocol details, how `deadlocked-patch` reaches the PS2, the original player counts (8 for UYA, 10 for Deadlocked
  as commonly stated): from public descriptions, not read in code.
- Determinism across OSes and CPU architectures: proven only on one Linux x86-64 machine per port.
- The cost of a full state snapshot and of re-simulating frames: not measured.
