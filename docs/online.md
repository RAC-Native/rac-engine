# rac-engine: online play (design, 2026-12-10)

Sections 1 to 8 are the design; section 9 is its first piece of code, `rac::net`'s protocol and transport (branch `net`),
with the user's decisions of 2026-12-10 in section 7. It answers the user's request of 2026-12-10: an engine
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

Items 1 and 2 are worked out as a proposal for the contract threads in [online-n0.md](online-n0.md) (2026-12-10).
The players' side, the lobby and session screens and the engine model a game's menus draw, is drafted in
[online-ui.md](online-ui.md); rac1's rollback state (its incremental save on the EE memory journal) is designed in rac1's
`docs/rollback-state.md` (branch `claude/project-thread-hm1caj`).

Cheap now, an API break later. None changes what a game runs today; each is a rule or an index added before the contract
ships.

1. **Players, views and pads are separate indices.** `PlayerId` (who is in the game, local or remote), `ViewId` (what is drawn,
   0 .. `kMaxViews` - 1), the pad slot (a device). A local player has a view and a pad; a remote one has neither on this
   machine. DESIGN.md 12.3 takes one index for all three; it should take the two types from the first contract (camera C2, the
   hero's view, the pad's input). The description gives `kMaxPlayers` (RAC3 4 locally, more online; Deadlocked 2 co-op,
   4 locally) beside `kMaxViews` (**RAC3 4, not 1**: section 1).
   **Every player sees their own full screen online** (the user, 2026-12-10): views are per machine. A machine draws its
   local players' views only (one full screen, or local split screen among the players on the same couch), while the sim
   keeps every player's state, cameras included, on every machine (model 1 needs the same RAM everywhere: a camera that
   exists only where it is drawn would make the machines differ). So the game's per-player camera and view state stay in the
   sim; choosing which views to draw and at what size is presentation (section 4, item 4).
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

**One engine module, `rac::net`, with a shared protocol and session layer and two synchronisation models on top; the
original protocol only as a later compatibility layer.**

- **Protocol and session layer** (all modes; section 9, **built**): UDP with its own reliability, ordering and versioning,
  for LAN and internet alike; any endpoint can be a server, so anyone can host (a dedicated headless server, a player's game
  as a listen server, or peers that each listen); LAN discovery by broadcast; capability negotiation so peers of different
  builds agree on what both speak or refuse with a reason. Later on the same layer: encryption, NAT traversal with a relay
  fallback, and a small optional matchmaking server of the project's (an extra, the user's words).
- **Model 1, input sync (B1)**: the first online feature, for 2 to 4 players: **online co-op of Deadlocked's story, online play
  of RAC3's and Deadlocked's local multiplayer modes, later the co-op and split screen the engine adds to rac1 to rac3's
  campaigns**. Built on section 2's determinism, it needs no game-specific netcode: every mode the game plays in split screen
  plays online, each player on their own full screen (section 4, item 1). Delay-based first (LAN, low ping), rollback once
  state save is fast and the sim runs well above real time (the performance work after the ports).
- **Model 2, the game's own messages (B3)** for the original online modes at their original player counts (8 to 10). Per
  game, the DME / Medius boundary implemented on `rac::net`'s sessions. Comes after model 1 because it needs the boundary
  reversed per game.
- **Model 3, authoritative replication (B2)** for new engine-native modes and player counts beyond the originals, after stage
  D gives native entities. Planned in the contracts now (section 4, item 6), built later.
- **A Medius / Horizon compatibility layer**: not now (section 7); model 2's boundary is the same work, so the option stays
  open for the classic modes at no extra cost.

## 6. Phased plan

Each phase is a branch of its own, documented and gated as stage A's were; nothing reaches `main` before the first engine
version's merge. The online work runs in parallel with the ports and joins them later (the user, 2026-12-10); a phase that
touches a game waits for that game's quiet point.

| phase | what | depends on | proof |
|---|---|---|---|
| N0 | the contracts of section 4: `PlayerId` / `ViewId` / pad slot in camera C2 and the first stage-B facades; RAC3's `kMaxViews` 4; the pad record; the determinism rules written into DESIGN.md | nothing | the descriptions compile against the contracts; every object byte-identical (as camera C2) |
| **N1 (done, branch `net`)** | `rac::net`'s protocol and transport: packets, versions, capabilities, the three channels, the handshake, LAN discovery, UDP on POSIX / Winsock, a simulated network (section 9) | nothing | `tests/net`: 4 programs, under ASan / UBSan; rac1's and rac3's objects byte-identical (section 9.8) |
| N2 (in progress, branch `net`) | the session layer on N1. **Done**: blocks (9.6b), the session with its lobby and player table (9.9), encryption (9.10), the relay (9.12), the LAN list (9.13), the dedicated host and `rac-net-server` (9.14), NAT hole punching over the relay (9.15). **Left**: LAN candidates behind one router, tests on real routers | N1 | `tests/net` (NAT models included); later two real routers |
| N3 | determinism across machines: the same tour on Linux / Windows / macOS, x86-64 / AArch64, RAM hash compared every frame; streaming sync where it is not yet | N0 | identical RAM hashes on every platform |
| N4 | local multiplayer in the ports: RAC3's second program (multiplayer.md section 0, steps 1 to 4) and its split screen; Deadlocked's phase 8 (Matteo's repository, his timing). The pads per slot through the record; one view drawn full screen | the ports' own stages | each game's gate; a split-screen tour as a golden |
| N5 | model 1, delay-based lockstep: remote players as local slots, desync detection by RAM hash, a resync by state transfer. **The engine's part is done** (9.11: `Lockstep`, proven on a toy simulation); left: a game driving it (its pad record, its RAM hash), the resync | N2, N3, N4, state save (section 4 item 5, first form) | a two-machine tour whose traces equal a local two-pad tour's golden |
| N6 | state save incremental, sim / presentation split, rollback. **The engine's part is done** (9.16: `Rollback` with early records and time sync, proven on a toy simulation); rac1's probe measures its state's cost; left: a port's save / load fast enough (incremental, page-marked), its sim / presentation split | N5, the performance work | rollback of 8 frames within the frame budget on the target machines |
| N7 | model 2 per game: the DME / Medius boundary reversed (RAC3's `I5BOOTN` core, Deadlocked's core), D3's stand-ins given the session layer, native lobby menus | N2, N4 | an original online mode with 8 players across machines |
| N8 | model 3 after stage D: replicated entities, a headless authoritative server, new modes, more players; rac1 / rac2 co-op as new game code | stage D | to define then |

New modes (the user's examples: single-player missions in multiplayer, new rules, more players) come in two kinds: those the
original code can express (rules changed through the description) ride on models 1 and 2; those it cannot (new entities, many
players in a story level) wait for model 3.

## 7. Decisions (the user, 2026-12-10)

1. **No compatibility with the original servers or with Horizon now.** Horizon works on the original game; this engine goes
   beyond it. A compatibility layer for the classic multiplayer modes alone may come later (model 2's boundary makes it
   possible), as an extra.
2. **Beyond the originals.** Online and LAN for every game, rac1 and rac2 included; online co-op of the campaigns (RAC3's and
   Deadlocked's single-player content too); more players than the originals later (it may need game logic changed: model 3).
3. **Each online player has their own full screen.** Local split screen stays (and comes to rac1 to rac3's campaigns later,
   an extra); online never shows a split screen to a lone player.
4. **Open hosting.** Anyone can host a server (dedicated or from the game); a small matchmaking server of the project's is a
   later extra. LAN play as well as internet play.
5. **The first step is the protocol**: modern, stable, fast, and easy to extend without breaking anyone (section 9).
6. **Parallel work.** This runs beside the ports and is merged later; the fundamentals (the games as they are) come first.

Open: Deadlocked's boundary and phase 8 are in Matteo's repository; this design asks nothing of it now, and N4 / N7 for
Deadlocked need his agreement on timing. Deadlocked's co-op uses reduced-detail maps (levels 21..35) made for split screen;
whether online co-op keeps them (the same sim, simplest) or loads the full maps with two players (a game change) is to decide
when N5 reaches it.

## 8. Not checked

- `rac::net` on Windows and macOS at run time (section 9.8).
- Horizon's protocol details, how `deadlocked-patch` reaches the PS2, the original player counts (8 for UYA, 10 for Deadlocked
  as commonly stated): from public descriptions, not read in code.
- Determinism across OSes and CPU architectures: proven only on one Linux x86-64 machine per port.
- The cost of a full state snapshot and of re-simulating frames: not measured.

## 9. The protocol: `rac::net` (phase N1, branch `net`)

New code, no game's: `src/rac/net/`, tests in `tests/net/`. The aims, from the user's words: modern, stable, fast, easy to
extend, and no change may break a peer that does not have it.

### 9.1 What it is

- **UDP, with its own reliability** (the model of modern game transports: sequence numbers, acknowledgement bit fields,
  resends driven by the measured round trip). Nothing blocks, nothing is threaded, nothing reads a clock: the caller passes the
  time to `update`, so a session runs the same in a test, a replay or a headless server.
- **One class, `Endpoint`, for every role**: a dedicated server (listens), a player hosting from the game (listens and plays),
  a client (connects), peers of a peer-to-peer session (each listens and connects; two peers that connect to each other at the
  same moment end with one connection, the lower nonce's).
- **Three channels per connection**: unreliable (may be lost, never duplicated), sequenced (per message type, an older one
  than the last delivered is dropped: positions, input frames), reliable (every message once, in order).
- **LAN discovery**: a query to the broadcast address; every listening, discoverable endpoint of the same game answers with
  its protocol version, build, player count and a blob the game fills (name, mode, map).
- **Transports**: `UdpTransport` (POSIX sockets and Winsock; IPv4, or a dual-stack IPv6 socket) and `LoopbackNetwork`, a
  simulated network in the process with latency, jitter (reordering), loss and duplicates drawn from a seed, on which the
  tests run the same every time.
- **Opt-in**: a game that leaves `RAC_GAME_MODULES` unset does not get `net` (`RAC_ENGINE_OPT_IN_MODULES` in `CMakeLists.txt`; a game on all modules takes it with `RAC_GAME_OPT_IN net`); it
  names `net` to have it. No knob, no environment variable, no dependency but the OS (`ws2_32` on Windows).

### 9.2 The packets

Little-endian numbers, LEB128 varints, strings and blobs as a varint length and the bytes. Every packet starts with the magic
`RACN` (u32) and a kind (u8). At most 1,200 bytes (below IPv6's minimum MTU less the headers).

| kind | from | fields |
|---|---|---|
| CONNECT (1) | client | **major u16, minor u16, nonce u64** (the frozen prefix), Hello; padded to 1,000 bytes |
| CHALLENGE (2) | server | nonce, cookie bucket u64, cookie u64 |
| CONFIRM (3) | client | the frozen prefix, bucket, cookie, the client's X25519 public key (32 bytes), Hello; padded to 1,000 bytes |
| ACCEPT (4) | server | nonce, connection id u32, the server's X25519 public key, the server's Hello; from 1.1 also the server's own key and its proof (32 bytes each, 9.27) |
| REFUSE (5) | server | nonce, major, minor, reason u8, detail string |
| DATA (6) | either | connection id u32, counter u64, then sealed (9.10): sequence u16, flags u8 (bit 0: the acks are valid), ack u16, ack bits u32, the messages; the 16-byte MAC |
| DISCONNECT (7) | either | connection id, counter, then sealed: the reason u8; the MAC (sent three times) |
| DISCOVER (8) | anyone | major, minor, game id u32, nonce; padded to 600 bytes |
| ANNOUNCE (9) | server | nonce, major, minor, game id, build, players u16, maximum u16, info blob (256 bytes at most) |

A message inside DATA: varint `type << 2 | channel`, varint length, then the body (for sequenced and reliable, a u16 id first,
then the payload). The length covers the body, so a message of an unknown channel or type is skipped whole. A payload is
1,024 bytes at most (larger: blocks, 9.6b). The overhead of a DATA packet is 42 bytes (17 of header, 9 sealed, the MAC), of a message 2 to 7.

Hello: game id u32, build string (64 bytes at most), a count, then each capability: id string (32 at most), version u16,
flags u8 (bit 0: required). 700 bytes at most in all, so it fits the handshake's packets.

### 9.3 Versions and capabilities: how nothing breaks

- **The protocol's version** (`kProtocolMajor.kProtocolMinor`, 1.1) is the packet layer's. The first four fields of CONNECT
  never move, so a server of any major can read a client's version and refuse it with REFUSE(version), naming its own: the
  player is told who must update. A higher **minor** only adds what an older peer skips: new packet kinds (dropped and counted
  by an older build), new flag bits (ignored), new channels or engine message types (skipped by length).
- **Capabilities** are the features' versions: each side sends what it speaks (`engine.lockstep` 2, `game.modes` 5, ...) and
  both compute the same agreed set (`negotiate`, symmetric by construction): the ids both have, at the lower version. A side
  that cannot play without one marks it required, and the other side's lack of it refuses the connection with its id in the
  detail. "Same simulation build" (model 1's lockstep needs it) is a required capability that names the build
  (`sim:<hash>`): two builds that differ simply refuse each other, with a message.
- **Message types**: 0 .. 255 are the engine's (none used in 1.0: an unknown one is counted and skipped), 256 and up the
  game's. A type keeps its layout for good; a changed meaning is a new type, or a new capability version that says which
  layout is spoken. A game adds messages without touching the protocol.

### 9.4 The handshake, and why the server keeps nothing until it is proven

CONNECT, CHALLENGE, CONFIRM, ACCEPT. The server answers CONNECT without remembering it: the cookie is SipHash-2-4 of the
client's address, its nonce and a 10-second time bucket under the server's random secret, and only a CONFIRM that carries it
back (from the same address, this bucket or the one before) creates a connection. A spoofed sender cannot fill the server's
table. The client's packets are padded and every answer to a packet without a connection is smaller than it, so the server
cannot be used to amplify traffic towards a spoofed address. Then the negotiation (section 9.3), the room left, and an
optional `accept` hook of the game's (bans, passwords as capabilities, team sizes). Handshake packets are resent every 250 ms;
a connection with nothing heard for 5 s is gone (keepalives every 100 ms hold an idle one open).

### 9.5 Reliability

Each DATA packet has a sequence number and acknowledges the last 33 packets received (ack and 32 bits). A packet received
twice, or more than 32 behind, is dropped whole; copies are told by the 64-bit counter (9.10), since the sequence comes round
again after 65,536 packets. Reliable messages stay queued until a packet that carried them is
acknowledged, and are resent after the smoothed round trip plus a quarter and 15 ms (200 ms before the first measurement);
at most 256 are in flight per connection, and the receiver holds up to 1,024 ahead of the next it expects. Statistics per
connection: round trip, packets sent, received, acknowledged, lost, duplicated, messages resent, unknown messages, reliable
messages pending.

### 9.6 Not in N1 (planned, each additive under 9.3's rules)

- **The server's identity**: done, 9.27.
- **NAT traversal and a relay** (N2), the **matchmaking server** (9.26), **congestion control** beyond the
  window (a send budget from the measured loss and round trip).

### 9.6b Blocks (N2's first step: done)

`send_block(peer, type, data, size)` sends a message of up to 16 MiB (a state transfer for a resync, a custom map, a
replay): pieces of 1,012 bytes on the reliable channel, engine message type 1, each with the block's type, its whole size
and the piece's offset (u32 each). They travel in order with the connection's other reliable messages, and the receiver
delivers the block whole, as one reliable message of the block's (game) type, in its place in that order. A piece that does
not continue the open block closes it and nothing is delivered. It is the capability `engine.block` 1, which every Endpoint
adds to its Hello: a peer that does not speak it is never sent a block (`send_block` returns false). Proof: `net_endpoint`'s
blocks test, two seeds of a network losing 10% and doubling 5%: blocks of 0, 100, 1,012, 1,013, 50,000 bytes and 2 MiB,
each followed by an ordinary reliable message, all delivered intact and in order.

### 9.7 How a game uses it (N2 onwards)

```cpp
rac::net::EndpointConfig cfg;
cfg.hello = {kGameId, build_name, {{"engine.lockstep", 1, true}, {"sim:" + sim_hash, 1, true}}};
cfg.listen = hosting;                      // a server, or a player hosting
auto t = rac::net::UdpTransport::open(port, /*ipv6*/ true);
rac::net::Endpoint ep(std::move(t), cfg);
ep.discover(rac::net::UdpTransport::broadcast(port), now);   // LAN: kServerFound events
ep.connect(address, now);                                    // kConnected, or kDisconnected with a reason
// each frame: ep.send(peer, Channel::kSequenced, kInputFrame, &input, sizeof input); ep.update(now);
//             while (ep.poll(event)) ...
```

### 9.8 The proof (2026-12-10)

- `tests/net` (`cmake -S tests/net -B <dir>`, then `ctest`): 4 programs, all passing with GCC 13 under AddressSanitizer and
  UndefinedBehaviorSanitizer, and with Clang at -O2.
  - `net_wire`: numbers and varints round-trip; truncated input, endless and overflowing varints, oversized strings fail
    without reading past the end; sequence numbers wrap.
  - `net_protocol`: negotiation (common ids, lower versions, symmetric, required capabilities named the same on both sides,
    another game); the Hello's every truncation refused; SipHash-2-4's reference vectors; addresses parsed and printed.
  - `net_endpoint`, on the simulated network: connection and a message each way; refusals (another game, a missing required
    capability with its id, not listening, full, the accept hook, a client of protocol 2 refused by version, an unpadded
    request unanswered); three seeds of a bad network (30 ms + up to 40 ms jitter, 20% lost, 10% doubled) with 3,000
    reliable messages each way all delivered once and in order, sequenced ones never going back, unreliable ones never
    doubled; an unknown engine message skipped and counted; closing and timeouts; LAN discovery (another game's server and
    a hidden one silent); two peers connecting to each other at once; 20,000 garbage and damaged datagrams per seed (two
    seeds) without a crash or a false delivery, the real connection going on; replayed packets from the peer's own address
    delivered nothing twice.
  - `net_udp`: the same through the OS on 127.0.0.1, a dual-stack server reached over IPv4; IPv6 (`::1`) where the machine has
    it (not in this container: skipped, said so).
- **The games are untouched**: with rac3's description (modules unset) and rac1's (`tests/build/rac1.cmake`), every engine
  object compiled by `tests/build` is byte-identical before and after this branch (9 and 11 objects), and the chosen modules
  are the same (`net` is not among them). rac2's description names its modules, so it cannot get `net` either.
  `tools/checks/game_names.py`: none.
- **Windows**: compiled with MinGW-w64 (GCC 13, posix threads) at -O2 with no warning; not run (Wine does not start in this
  container). macOS: not compiled (no SDK here); the code uses POSIX sockets only.
- The bug the tests found on the way: before a peer has received anything, the ack fields of its packets meant nothing, but
  were read as acknowledging packet 0, and a reliable message lost in it was never resent (the reliable stream then stopped).
  Fixed by DATA's flag bit 0 (the acks are valid), part of 1.0's layout.

### 9.9 The session: host, guests, the player table, the lobby (N2)

`Session` (`rac/net/session.h`) runs a game session on an Endpoint: one host and the guests that join it.

- **Star-shaped**: every guest connects to the host only, and the host relays a guest's messages to the others. A guest needs
  one reachable address, the host's; a relay server later changes nothing above it.
- **Members and players are apart** (section 4, item 1): a member is a machine (the host is member 0); each brings one or more
  local players (a couch), and each player gets a slot, 0 .. `max_players` - 1, the game's `PlayerId`. A slot stays its
  player's while others join, leave or change their readiness; newcomers take the lowest free slots.
- **The host's table is the truth**: each change goes to every guest as a whole new table with a higher revision (as a block
  when it exceeds one message), never as edits, so guests cannot drift from it.
- **The lobby**: readiness per member, the game's settings (a blob of up to 512 bytes: mode, map, rules), `start(seed)` once
  every member is ready; the start names the table's revision, so the seed, the settings and the table are final together.
  Nobody joins a running session (drop-in is later); a full one refuses.
- **Messages between members**: `send(member or kAllMembers, channel, type, ...)`, game types only; events carry the sender's
  member. A guest's message to another guest goes through the host (sequenced ones then arrive as unreliable).
  `send_block(member, type, ...)` (2026-12-10) carries a game's message past one message's size (a state transfer, up to
  16 MiB) between the host and a guest, in order with the reliable messages; blocks are never relayed guest to guest.
- **Wire**: engine message types 2 .. 8 on the reliable channel (join, welcome, table, ready, start, relay, relayed), delivered
  by the Endpoint only on connections that agreed the capability `engine.session`, which Session adds as required. Version 2
  (2026-12-10) adds type 9, a guest's new list of local players in the lobby (9.17); a guest sends it only when the host
  agreed version 2, so a version 1 host is never sent it.

Proof: `net_session`: a host and two guests (one with two local players) with the same table everywhere, slots 0 .. 3; a
fifth player refused (full); settings, readiness, a start refused until all are ready, then the seed everywhere and the slots
unchanged; a join to a running session refused; messages host to guest, guest to host, guest to guest (relayed), guest to
all; a guest leaving (its players gone everywhere); the host leaving (the session over for the guest); and a table of 64
players with 32-byte names and 512 bytes of settings (a block) the same on nine guests.

### 9.10 Encryption (N2)

Every connection is encrypted and authenticated from protocol 1.0: there is no plain mode to forget to turn on.

- **Key exchange in the handshake**: the client sends a fresh X25519 public key in CONFIRM, the server a fresh one (per
  connection) in ACCEPT. Each side computes the shared secret and from it two keys, client to server and server to client:
  BLAKE2b-512 keyed by the shared secret, of a label, both public keys and the client's nonce. A peer whose public key gives an
  all-zero secret (a low-order point) is refused. The secret halves are wiped once the keys exist; the keys when the
  connection goes.
- **Each DATA and DISCONNECT packet** is XChaCha20-Poly1305: the header (magic, kind, connection id, a 64-bit counter that
  never repeats for a key) is authenticated, the rest encrypted. A packet that does not open is dropped and counted; so a
  closing can no longer be forged by a third party. A copy opens, so the receiver keeps the highest counter and which of the
  64 up to it have come: a packet seen before, or older than those, is dropped and does not count as a sign of life.
- **Random**: the OS's (`getrandom`, `arc4random_buf`, `BCryptGenRandom`) for the keys and the cookie's secret. An endpoint
  given a seed (`EndpointConfig::seed`) takes them from the seed instead: tests only, its keys are predictable.
- **Library**: Monocypher 4.0.2, vendored unchanged in `third_party/monocypher/` (BSD-2-Clause or CC0, THIRD_PARTY_NOTICES.md),
  compiled with the game's flags; only `src/rac/net/crypto.cpp` includes it.
- Not covered here: who the server is. Without its key (9.27) the connection is private, but with whoever answered. The
  handshake packets are readable (versions, nonces, public keys, Hellos: nothing secret); with the key, they cannot be changed.

Proof: `net_crypto` (the OS's random bytes; both sides derive the same keys, another nonce other keys, a low-order point
refused; a sealed text opens with its key and counter only, never after any bit of it, its header or its counter changed);
`net_endpoint`'s encrypted test (endpoints keyed by the OS connect; a 200-byte message and a 5,000-byte block cannot be
found in any datagram on the wire), and every other test of `tests/net` now runs encrypted.

### 9.11 Lockstep: input synchronisation (model 1, the engine's part of N5)

`Lockstep` (`rac/net/lockstep.h`) runs on a started Session: every machine simulates every tick with every player's input,
and only inputs travel.

- **The input record**: a fixed size per player per tick, the game's (its pad record: section 4, item 2), up to 255 bytes.
  The game gets all players' records for a tick by slot, and steps its sim with them; it never reads a device inside the sim.
- **Delay**: what a machine submits now is for `tick() + delay`; the ticks below the delay have all-zero inputs, known to all.
  The delay hides the round trip (rollback, N6, will hide it without delay).
- **The host is the authority on the input stream**: guests send their players' records to the host; the host completes a
  tick when it has every member's records and sends complete ticks to every guest. A guest simulates only what the host
  sent. So a member who leaves cannot stall the others: the host gives its players zero inputs from the first tick of theirs
  it lacked, and every machine follows the host's stream, so they agree on that tick too.
- **On the wire**: service message types 16 .. 19 on the Session (20 and 21, early records and the clock: 9.16) (the capability `engine.lockstep`, which the game requires in
  its Hello, with its own `sim:<build>` capability so that only identical simulations meet). Inputs are unreliable and
  redundant: each message carries every tick the other side has not acknowledged (as many as fit), and acknowledges by tick,
  so a lost packet costs nothing but the next one.
- **Desync detection**: the game reports a hash of its state every `checksum_interval` ticks (a port: the RAM hash, section 2);
  guests send theirs to the host, which compares and tells every machine the tick and the member that differed. The host takes
  one report per guest and tick, only for ticks it has completed, and only near the current one.

Proof: `net_lockstep`, a toy simulation (positions, health and a random state that every input stirs) on three machines and
four players (one machine with two), over a network of 30 ms + up to 20 ms jitter, 10% loss and 5% doubled, three seeds:
every machine's state hash equals, at every one of 600 ticks, a single-machine run fed the inputs each player gave. A machine
whose state goes wrong after tick 290 is reported at the checksum of tick 300, on all three machines, naming it. A member
who leaves at tick 200: the other two go on to tick 500 in agreement, and up to tick 200 they match the reference.

**A dedicated host** (no player of its own: 9.14) runs the same host side: it completes each tick from the guests' records
only and relays it, and never submits. It has no hash of its own, so it compares the guests' hashes among themselves once
every live guest has reported a tick: the members outside the majority are named; on a tie (two guests that differ) all of
them are, since nothing says which one is right. `LockstepConfig::lead` sets how far ahead of `tick()` input may be
submitted (default: the delay); rollback (N6) raises it by its prediction window.

### 9.12 The relay: through any NAT (N2)

Most players are behind a home router (a NAT) and cannot accept a connection; a relay is the way that always works.
`RelayServer` (`rac/net/relay.h`) is a small program anyone can run (`rac-net-server --relay`, 9.14) on a machine with an
open UDP port; `RelayTransport` is a Transport over the player's own UDP socket, so a Session or an Endpoint runs over it
unchanged:

- **The host registers** and gets a **session code** (32 bits, random) to give its friends; **a guest joins with the code**
  and learns the host's relay address (`Address::relay(id)`, shown as `relay:<id>`). The guest's Session then joins that
  address as it would an IP.
- **Forwarding**: a client's datagram to `relay:<id>` goes to the relay, which delivers it to that client, only within the
  same session; anything else is dropped and counted.
- **End to end**: the Endpoints' handshake and encryption (9.10) run through the relay. The relay sees sealed packets, their
  sizes and who talks to whom, never a plaintext (the test checks every byte the relay received). A relay that answers in the
  host's place is another matter: the host's key (9.27) is what stops it.
- **No amplification, no state for free**: a new address gets CHALLENGE, with a cookie as in 9.4, and is remembered only
  when it sends that back (2026-12-14: a client from before it cannot use a relay from after it, nothing was deployed).
  Requests are padded to 256 bytes and every answer is smaller; one datagram in is at most one out. A client is forgotten
  after 30 s of silence (a host's session with it); clients send a keepalive every 5 s. A game closed and opened again on its
  port asks with a new nonce from a known address: once the old client has been silent for 1 s and the new one has sent its own
  cookie back, the old one (a host's session with it) is forgotten and the new one registered. A client in use is not replaced,
  so neither a late datagram nor an onlooker's ends its session. `RelayConfig::max_per_source` limits the clients at once from one IPv4 address or IPv6 /64 (64 in `rac-net-server`), so one machine cannot fill the table; and
  after `max_wrong_codes` in a minute its JOINs are not answered until the next, so codes cannot be searched. A client whose
  relay stops answering for 30 s fails (`failed()`): the game says so.
- **Its own wire** (magic `RACR`), outside the protocol's version prefix: a relay knows nothing of games, so any build of any
  game can use any relay. Changes to it follow 9.3's rules (new kinds are added; an unknown kind is dropped).

Left for later, each additive: codes shown as short words (now a number), a relay list in the launcher, a relay that forwards over IPv6 to IPv4 clients.

Proof: `net_relay`: a host and two guests run a whole Session (lobby, ready, start, a guest-to-guest message) through a
relay on the simulated network; nothing the relay received contains the message or a player's name; 40 s of play keep
everyone registered; a wrong code is refused, an unpadded request gets no answer, a forward to another session's host or from
a stranger is dropped; a silent host and its guest expire and another session stays; a host whose relay is gone fails.

### 9.13 The LAN list (N2)

`LanBrowser` (`rac/net/lan.h`) is what a "join a game" menu reads: every second it asks the LAN (the broadcast address, or
one address) which servers of this game are there (9.2's DISCOVER and ANNOUNCE) and keeps each answer: its address, round
trip, players and limit, its info (the game's blob: a name, a mode, a map), its protocol version and build, and two flags,
`compatible` (the same protocol major: it can be joined) and `same_build`. A server silent for 3.5 s leaves the list;
`revision()` changes whenever the list does, so a menu redraws only then. Servers of other games do not answer at all (the
game id is in the query).

Proof: `net_lan`: two servers of the game and one of another, 10 ms each way: both found (not the other), their info, a
round trip of two legs, the build difference shown; a client joining one is followed at the next query; a server gone is
dropped after the expiry.

### 9.14 The dedicated host and `rac-net-server` (N2)

`DedicatedHost` (`rac/net/dedicated.h`) hosts a game without playing in it: it opens a lobby (a Session host with no local
player, discoverable on the LAN with its name as the info), starts the game when at least `min_players` are in and all of
them have stayed ready for `start_delay`, runs Lockstep's host side (9.11's dedicated form) and logs desyncs, and opens a
fresh lobby when every guest has left. A game can embed it ("host without playing"); `rac-net-server` is the program:

```
rac-net-server --relay [--port 47110]
rac-net-server --dedicated --game-id 3 --sim <the build's sim id> --name "Dinos Arena" [--port 47100]
               [--min-players 2] [--max-players 4] [--input-size 16] [--delay 3] [--checksum 60] [--start-delay 2000]
               [--via-relay relay.example.org:47110]      (behind a NAT: register with a relay, print the code)
```

It is built on its own (`cmake -S tools/net_server -B <dir>`), with a neutral description and only `net`, so it carries no
game code and no game data: one binary serves any game, which it tells apart by `--game-id` and `--sim` (only builds that
require the same `sim:<id>` capability can join, 9.3). Linux, Windows and macOS like the engine. What it does not do yet:
run a game's simulation (it cannot: it has none; model 3, N8, will need a game's server build), a config file, a status
page.

Proof: `net_dedicated`: one ready guest does not start a game (the minimum); two do, after the delay and not before; both
run 200 ticks of lockstep through the host with equal inputs, each slot's records the player's own; when both leave, a fresh
lobby opens and a new guest joins it. The program itself was run on 127.0.0.1: a relay, a dedicated host on an open port, and
one through the relay (it printed its code).

### 9.15 NAT traversal: hole punching over the relay (N2)

The relay (9.12) always works but costs a server's bandwidth and a detour. Most home NATs let two players talk directly if
both send first ("hole punching"); the plan adds that on top of the relay without changing it:

1. **Rendezvous on the relay.** The relay already sees each client's public address (the source of its requests). A new
   request kind, *PUNCH-INFO*, asks the relay for the other client's public address and the local addresses it reported
   (LAN IPs, for two players behind the same router). Old relays ignore it (an unknown kind), and the clients stay relayed.
2. **Punching.** Both clients send small padded *PROBE* datagrams to every candidate address of the other, a few times over
   a second, from the same socket the relay knows them by (so the NAT's mapping is the one the relay saw). The first probe
   answered gives a direct path.
3. **Switching paths under the session.** `RelayTransport` keeps the peer's virtual address (`relay:<id>`) and only changes
   how it reaches it: direct when a path is proven, the relay otherwise. The Endpoint above sees no change; its encryption
   already authenticates every packet, so a probe cannot inject traffic. Keepalives keep the direct mapping open; when the
   direct path goes quiet the transport falls back to the relay at once.
4. **When it fails** (symmetric NATs, some mobile networks): the game stays relayed, which is correct, only slower. The
   launcher can show "direct" or "relayed" per player.
5. **STUN** in its standard form (RFC 8489) is not needed: the relay's view of the address is the same information. A game
   that wants to host on an open port can ask a relay "what is my public address and does my port answer" (a *REFLECT*
   kind) to tell its players the address to type; UPnP / NAT-PMP port mapping on the router: 9.33.
6. **IPv6**: two players with global IPv6 addresses connect directly with no NAT; the relay offers its IPv6 address as a
   candidate too.

**Built (2026-12-10)**: points 1 to 4, with the public address only (local candidates, point 1's LAN addresses for two
players behind the same router, and points 5 and 6 are left). The wire is in `relay.h`: PEERINFO / PEER (the relay
introduces two clients of a session to each other, both at once, with a token: SipHash of the relay's secret, the session
and the pair), PROBE / PROBEACK and DIRECT between the clients. A client asks on its first datagram to or from a peer,
probes every 100 ms for 2 s (and again every 30 s while relayed), takes the source of the peer's probes as its address (so a
symmetric NAT facing a cone still works), tries the direct path once its probe is acknowledged, probes once a second to keep
the path and its NAT mapping, and falls back to the relay after 3 s in which the peer acknowledged nothing sent on it. Old relays drop PEERINFO, and
clients that do not punch never answer probes: everyone stays relayed, as before.

Proof: `net_punch`, on the simulated network's NAT models (`LoopbackNetwork::create_behind_nat`): a host and a guest, each
open or behind a full-cone, restricted, port-restricted or symmetric NAT, 25 pairs, 15 ms each way and 2% loss: 22 pairs go
direct (the relay forwards nothing afterwards), the 3 that no punching can open (symmetric with port-restricted, either way
round, and with symmetric) stay relayed, and in every pair ten reliable messages arrive. A direct path cut in the middle of a
session falls back to the relay within 3 s with no session event, and is direct again at the next try once restored. Left:
two real routers.

**A probe proves nothing (2026-12-14).** Its token travels in clear: whoever sees one can send it again from elsewhere and be
taken for the peer. It could not read or change anything, but the datagrams went to it and the game stopped. Now an answered
probe moves one datagram in four to the direct path; the others stay on the relay until the peer's Endpoint has acknowledged one
that went directly (`Transport::last_path`, `arrived`: every data packet is numbered and acknowledged already, so nothing changed
on the wire). An authentic datagram that came that way would not do: the onlooker can send those on too. A path on which nothing
is acknowledged for 3 s is left, and no probe is listened to for 30 s; a path in use is not moved by probes.

`net_punch`: an onlooker that sends on every probe, and in a second run every datagram, before its owner's arrives, for 70 s: all
messages still arrive. What it can still do: keep the two on the relay; or carry the datagrams to the peer itself, sealed as they
are, and stop, which costs the 3 s until the relay takes over, every half minute at worst. Whoever can do that on a player's own
line could also cut it.

### 9.16 Rollback (the engine's part of N6)

`Rollback` (`rac/net/rollback.h`) sits on Lockstep: the confirmed input stream is the same (the host completes every tick),
but a machine no longer waits for it. It steps the next tick at once with its own players' real input and a **prediction**
for everyone else (each remote player's last confirmed record: players hold buttons), up to `max_prediction` ticks past the
last confirmed one. When confirmations arrive, each is compared with what that tick was stepped with; at the first that
differs the game **loads** the state saved before that tick and **steps again** to the present with the real inputs (and
fresh predictions after them), within the same frame. So local input has no delay beyond `delay` (0 .. 2), a remote
player's input shows up after their one-way trip, corrected in place.

- **The game's side** is `RollbackGame`: `save` (the simulation's whole state), `load` (back to it exactly), `step` (one tick
  with every slot's record), `hash`. Rollback saves before every tick it steps and keeps the states back to the oldest
  unconfirmed tick (at most `max_prediction + 1`).
- **Input is sampled once per tick**, for `tick() + delay` (`needs_input()`), not as early as Lockstep would take it:
  submitting the whole window early would simply be lockstep with a long delay.
- **Checksums** are taken only on ticks that were stepped with confirmed inputs (a tick both confirmed and stepped, after any
  rollback), so they are comparable with every other machine's, rollback or not; 9.11's desync detection works unchanged.
- **Who uses it**: machines with players. A dedicated host (9.14) has no simulation and keeps running plain Lockstep; it
  accepts guests' input up to the prediction window ahead.
- **What a port must still provide** (section 4, item 5): a save / load that fits the frame budget eight times over. A
  PS2-era port's whole RAM is 32 MiB: a full copy per tick is too much; the plan is an incremental save (dirty pages since
  the last save, or the sim's own object pools), and a sim / presentation split so a rollback re-runs the sim only (no
  sound, no particles, no rendering). The interface does not change for that: `save` / `load` decide what they keep.
- **Early records** (Lockstep message 20, `forward_early`, on by default): the host also sends every record it knows for
  ticks not yet complete, so a guest predicts from another player's real record as soon as the host has it, instead of
  waiting for the slowest member's; and an early record that differs from what a tick was stepped with rolls back at once.
  They are never confirmations: checksums and the comparison that decides a tick are still the complete ticks.
- **Time sync** (Lockstep message 21): the host sends its clock in ticks ten times a second; a guest's clock is the host's
  plus half the round trip, smoothed. `Rollback::steps(now)` says how many ticks to step this frame: 1, 0 when more than a
  tick ahead of the clock, 2 when more than a tick behind. A machine whose clock runs fast waits a frame now and then
  instead of running into the prediction window; a slow one catches up, so it does not hold back everyone's confirmations.
- Both messages are additive (9.3): a peer without them ignores service types it does not know, and plays as before.

Proof: `net_rollback`, the toy simulation of 9.11 with inputs held for six ticks at a time (so predictions are often right
and often wrong), three machines and four players over 30 ms + up to 20 ms jitter, 10% loss and 5% doubled, delays 0, 1
and 2: every machine's state after every one of 600 confirmed ticks equals a single-machine run fed every player's real
inputs; there were about 300 rollbacks per run (resimulating about 1,400 ticks, up to 8 deep), and the machines ran up
to 8 ticks ahead of their confirmations. A machine whose sim goes wrong at tick 200 is named by every machine at the
checksum of tick 210; a member who leaves at tick 200 does not stop the other two, who agree on every tick to 500.
With early records the same three seeds resimulate 7,523 ticks instead of 7,635 (a modest gain on this symmetric network:
the gain is the wait for the slowest member, larger when one player is far). With a guest's clock 4% fast and another's 4%
slow, the fast guest stalls at the window 42 times in 40 s instead of 189, and the machines stay within 4 ticks of each
other instead of 7; every confirmed tick is right either way.

**rac1's state, measured (the probe)**: `RAC1_ROLLBACK_PROBE=<depth>` (rac1, branch `claude/project-thread-hm1caj`,
`src/_devtools/dev_rollback_probe.h`) saves rac1's state incrementally after every game frame of real play (the 4 KB pages
of EE RAM and the scratchpad that changed, as undo records) and every 60 frames loads <depth> frames back and forward
again, checked by hash. It reports pages changed per frame and the costs. Its first run on the user's PC (2,400 frames,
a busy machine; rac1 `docs/rollback-state.md` 4.1): about 140 of 8,196 pages change a frame (at most 310); finding them by
comparison costs about 5.5 ms, saving them about 0.35 ms, loading 8 frames back about 0.8 ms; no load diverged. Known
before it: finding the changed pages by comparison costs about as much as copying the whole 32 MB (3 to 5 ms each in
this container), while copying a few hundred changed pages costs a fraction of a millisecond; so a fast save needs pages
marked as they are written, which rac1 already has in its EE memory journal (`runtime/kernel/ee_memory.h`, used today to
re-run ported code for the renderer and put memory back), except for writes through host pointers taken before it starts.

### 9.17 The lobby, session codes and close reasons (N2)

The engine's part of the lobby flow in [online-ui.md](online-ui.md) (its section 7 lists what is built):
- **Close reasons**: the DISCONNECT packet's reason byte also says kicked (10), the session is full (11), already running
  (12) or closed by the host (13). They are additive: a peer that does not know a reason reads it as `kRemoteClose`
  (`is_close_reason()`), as before. The session sends them on a kick, a refused join and the host's leave.
- **Session codes** (`code.h`): 7 Crockford base32 characters, `K7QM-2XA`, hold the 32-bit relay session and a 3-bit
  format version; an optional `@host[:port]` names the relay, so community and self-hosted relays work, and a code with no
  relay uses the project's default. A code of a newer version is refused as such, not misread.
- **One socket**: the relay client passes every datagram that is not the relay's (`RACR`) through with its real address,
  so LAN peers, punched paths and the relay share the socket.
- **`LobbyModel`** (`lobby.h`): the state machine a game's Multiplayer menus draw; it owns the socket, the transport and the
  session until the game starts, then hands the session over. The lobby settings are versioned:
  `[u8 version 1][u8 flags, bit 0 host can pause][the game's bytes]`. The host's pause is a lobby option, on by default
  (the user's choice, 2026-12-10, reversible).
- **Local players after joining**: `Session::set_local_players(names)` (and LobbyModel's) changes this machine's players in
  the lobby, the whole list at once: a second pad pressing Start, or a player leaving the couch. Players keep their slot by
  local index; the machine's readiness goes back to not ready. A guest sends the list as session message 9 (engine.session
  version 2); the host refuses one that would not fit and the guest then sees no change. With a version 1 host,
  `can_change_local_players()` is false and the menu hides the action.

Proof: `net_lobby` and `net_session` (online-ui.md section 7); `net_lobby` also adds and removes local players on a guest
and on the host (four of four, a fifth refused, slots kept) and joins a version 1 host.

### 9.18 Two real processes: `rac-net-play` (testing)

`tools/net_play` (rac-net-play) plays the toy simulation of 9.11 between real processes over real UDP, with no game: a host
and its guests meet through `LobbyModel` (the LAN port or a direct address), start, and play with Lockstep or Rollback, each
process with its own scripted inputs; each writes the simulation's hash after every confirmed tick. `tests/net` runs a
host and a guest at once on 127.0.0.1 (`net_two_process_lockstep`, `net_two_process_rollback`, `two_process.cmake`) and
requires their 300 ticks' hashes to be the same and no desync. On loopback the rollback test predicts right every time
(no rollback): the rollback's corrections are proven by `net_rollback`'s simulated network; this test proves the real
sockets, the lobby and the processes.

It found that `LobbyModel`'s default socket failed on a system without IPv6 (the container): it now falls back to IPv4
alone when the dual-stack socket cannot be opened.

### 9.19 Bursts past the socket buffer: the cumulative acknowledgement

rac1's windowed join (rac1 `docs/multi-hero.md` 30-31) stalled on a 131 KB block: the guest sent all 131 pieces again
some 20 times a second (2,700 packets a second) for 18 s, while the host received about 1,900 of them a second and
acknowledged almost none; the block was never completed and the guest timed out. A large burst meets a small socket
buffer (Linux's default 208 KB holds some tens to a hundred 1.2 KB datagrams; Windows' less): the rest of the burst is
dropped before the game reads it, and a DATA packet's acknowledgement names only the last 33 packets the peer had seen
when it answered, so messages received early in a batch were never acknowledged and went out again every round trip,
in front of the ones still missing. Four changes, the first behind a capability:

- **`engine.cumulative_ack` (v1)**, added to every Endpoint's Hello like `engine.block`. With it agreed, a DATA packet
  sets flag bit 1 and carries, after the ack fields, a u16: the next reliable id its sender expects. Every reliable
  message before it is acknowledged, whichever packets carried it. The field is self-describing (read whenever the bit
  is set), and it is never sent to a peer that did not agree the capability (an older one would misread it). A Hello
  that lists the capability itself, at version 0 too, keeps its own entry (the tests' older peer).
- **An answer during a batch:** a peer that sent 16 packets since the last packet back is answered at once, inside the
  update's receive loop, so every packet of a burst falls within some acknowledgement.
- **A gentler resend:** a reliable message already sent again waits twice the resend delay (at most 0.5 s unless the
  round trip is longer) before the next copy.
- **Larger socket buffers**, best effort: 4 MiB asked for receive and send (the OS caps them: Linux at
  `net.core.rmem_max` / `wmem_max`).

Also: the packets remembered for their acknowledgement went from 1,024 to 4,096, and a timeout's detail says how long the
peer was silent and how many of its packets arrived (the Session passes it on in a member's leaving).

Tests (`tests/net/test_endpoint.cpp`, `test_block_to_slow_receiver`): `LinkConditions::queue_limit` makes the
LoopbackNetwork drop arrivals past an endpoint's queue, as an OS socket buffer does. A 131,916-byte block and 4 MiB
blocks go to a receiver that updates every 16-250 ms with a queue of 16-100 datagrams, with and without loss, with a
sender that updates every 1-20 ms, and with an older peer; each must arrive whole within its deadline, followed by a
marker message. The stall itself did not reproduce here, in the LoopbackNetwork or between two real UDP sockets with
small buffers; the changes remove the ways a received message could stay unacknowledged, and the PC runs are the check.

### 9.20 Drop-in: joining a running game (design, 2026-12-11)

Status: steps 1-5 built in the first form (hold at T), 2026-12-11, branch `claude/project-thread-hm1caj`: see "Built"
at the end of this section. rac1's heroes (rac1 `docs/multi-hero-n.md` 10-11) play with up to four machines, and a guest can
leave mid-game (its slot gets the host's zeros from one tick, 9.11, and rac1 retires its hero then). A guest cannot
join once the game runs: `Session` turns a JOIN away while the roster is running (close reason "running",
session.cpp), and Lockstep's slot count is fixed at its start. Drop-in needs both, behind a capability, so an older
peer never sees a change it cannot read.

**What the game needs from the engine.** The game must hear of a new player at a tick that every machine agrees on.
The new machine needs the game's state as it is at that tick. After that, the new slot's records are in the stream
like any other's.

**The plan, in the order it can be built:**

1. **`engine.drop_in` (v1)**, a capability. The host allows a join while running only when every member has it and
   the game's settings allow drop-in (a lobby option, off by default). Otherwise the close reason is "running", as now.
2. **Session: a running join.** The host admits the guest as now (handshake, encryption) and gives it a free slot: one
   above the current players, or a slot whose member left (the game decides whether a slot's new member continues the
   old player or starts a new one). The roster's revision goes up and every member receives it (Session message 9's
   form). The new member is "joining" and has no records in the stream yet.
3. **Lockstep: a slot added at a tick.** The host picks tick T a few ticks ahead (more than the delay) and sends
   `kSlotAdded` (reliable, message 22): u32 T, u8 slot, then the new slot count. Every machine reads records with the
   new count from T on. Before T, the new slot is zeros, as a left slot's are. The record size stays the game's. Only
   the record count per tick changes, so the packing of 9.11 (by slot, with a known-slots mask) carries it unchanged.
   The game gets `Lockstep::slot_events()`: (T, slot, added). rac1 then places the new player at T, as `enter_playing`
   places player 2 at tick 0 today.
4. **The state at T.** First form, simple and the one rac1's join already uses: every machine **holds at T** (Lockstep
   completes no tick past T-1 until the host says go). The host serves the game's state at T (the game's own transfer:
   rac1's page hashes, pages, card, clock, parts), the new guest applies it, and the host sends `kResume` (message 23).
   It costs a pause of about the transfer's length (rac1: one to two seconds on a LAN) for everyone, once per join.
   Second form, later: no pause. The others play on. The host keeps the records since T (Lockstep already keeps the
   unacknowledged ones), and the new guest steps its simulation from T to the present without drawing, then joins the
   live stream. It needs the game to run frames faster than real time headless, which rac1 can do but RAC3 has not been
   checked for.
5. **Desync checks** include the new member from the first checksum tick after T.

**Proof, as for 9.11:** `net_lockstep`'s toy simulation with a fourth machine joining at tick 300 of 600, under the
same network faults. Every machine's hashes equal a single-machine run fed the same inputs, with the new slot zeros
before T. Then rac1: three machines with a fourth joining during play, and a guest that leaves then joins again.

**Open:** whether a pause of the first form is acceptable in a co-op campaign. rac1's join already pauses the host at a
quiet frame. The second form is the better experience and the same work rollback (9.16) needs for its resimulation.

**Built (2026-12-11).** `engine.drop_in` v1 (protocol.h), offered when `SessionConfig::drop_in`. A running host admits a
connection and its JOIN only when it, the joiner and every member agreed it (`Session::drop_in_ok`; otherwise "running",
as before); the newcomer is welcomed, the table goes out (phase running), and the newcomer alone gets `kStart` with a
trailing u8 1 (`Session::joined_running()`); the host's game gets `SessionEvent::kMemberJoined`. Lockstep: with
`LockstepConfig::capacity` (the session's max_players) the slot count is fixed from the start on every machine, so a
join changes no record size and no message format; the host makes the newcomer a remote whose records start at T, the
first tick not complete (`Remote::from`: zeros before), and sends `kSlotAdded` (message 22: u32 T, u8 member, u8 count,
slots) to every guest, repeated to the newcomer every 100 ms until its first inputs come (its game may have read the
session's events past the start before making its Lockstep). Every machine gets a `SlotEvent` (`poll_slot_event`). With
`hold_on_join` (default) the host completes no tick from T until `release()`; `holding()` says its own sim reached T. A
newcomer's Lockstep is `waiting()` until its own slot event, then starts at T. A gone member's slot can be taken again
(its zeros from T at the latest). No `kResume` message was needed: the hold is the host's alone, since guests only
advance on ticks the host completes. Test: `net_lockstep`'s `test_drop_in`, a fourth machine joining at about tick 300 of
600 under loss and jitter, once into a free slot (hashes equal to the single-machine reference) and once into the slot
of a member that left at 150 (every machine equal); a machine without drop-in is refused with "running".

### 9.21 Two multiplayer modes: synced and free (design, 2026-12-11)

Daino's direction (2026-12-11): every game offers two modes. The game-side design for RAC1 is rac1
`docs/multiplayer-modes.md`; this section is what the engine provides.

**Synced.** One world, all players on one level, everything shared (progress, and in RAC1 also weapons, ammo and bolts).
A pause or a shop opened by anyone is seen by everyone. Mainly local split screen; over the network it is today's model:
`Lockstep` (9.11) with drop-in (9.20). Nothing new is needed from the engine.

**Free.** Progress is shared, but nobody waits for anyone: players can be on different levels at once, and what one
unlocks is unlocked for all. No menu pauses the world, and a cutscene plays in the world for the others instead of
stopping them. The engine's part:

1. **The state in three parts**, named by the game (the state registry the games already have, rac1
   `src/host/sim_state.h`, grows a part tag): *progress* (the campaign: only grows), *player* (the player's own:
   position, health, in free mode weapons and money), *world* (the level being played). The modes are rules over the
   parts: synced keeps all three in one lockstep world; free keeps one world per level and merges progress.
2. **Rooms.** A room is the members on one level. Each room is its own `Lockstep` over a subset of the session's
   members, with drop-in for arrivals and the normal leave. A member alone on a level is a room of one and runs without
   waiting. Engine work: a lockstep over a member subset, several per session (the room id in each Lockstep message;
   the host relays between members as now), and moving a member between rooms (leave one, drop into the other).
   A room's host is its first member; when it leaves, the room is formed again from its state at one tick.
3. **Progress events.** `rac::net::Progress`: an event is (kind, id, value) with a merge rule per kind given by the game
   (flag OR, counter max, set union), so events never conflict and never need ordering for correctness. Members send
   events to the session host; it numbers them, keeps the log (the game stores it in its save), and sends each to every
   member. A joining member gets the merged state first. Inside a room an event is applied at a tick every member of
   the room agrees on: it is carried in the room's stream as a world record, so the room stays deterministic. The game
   detects events (watching its progress ranges after each frame) and applies them (to the save, and to the live level
   where it has an applier).
4. **Presence.** Who is in which room on which level, for the menus (a small reliable message on each move).
5. **Per-player modes inside a room.** Menus and cutscenes are the game's, but the engine's record carries a per-player
   state byte (in a menu, in a scene, playing) so every machine of a room knows which player's records to ignore while
   that player is busy, at the same tick.

**What carries over:** Session, encryption, relay, NAT punching, LAN list (9.9-9.15) unchanged; Lockstep and drop-in
become the room's machinery; the state transfer at a join (the game's) is the room's join. Rollback (9.16) stays
possible per room later.

**Steps (engine):** F1 progress events with a toy game test (four machines, random events, equal merged state);
F2 rooms (two rooms, a member moving between them, hashes per room equal to single-machine references). The game's
steps (F0 progress map, F3-F7) are in rac1 `docs/multiplayer-modes.md` 9.

**Built (F1, 2026-12-11): `rac::net::Progress`** (`src/rac/net/progress.h`, test `tests/net/test_progress.cpp`).
- An event is (kind u16, id u32, value u64). The game gives each kind its rule (`Merge::kOr`, `Merge::kMax`); 0 is every
  rule's nothing and is never stored. Merging is commutative, associative and idempotent, so no order is needed.
- `record()` merges at once on the machine that did it (true when it changed something) and reports it to the host. The
  host merges each report; every event that changed its state is appended to its log (`log()`, for the game's save) and
  sent to every member with the merged value. `poll()` gives a machine the events from others that changed its state.
- A member asks the host for its state when its Progress starts (at the start, or after a drop-in): the merged state as
  events, then "synced" with the log's length (`synced()`, `log_seen()`).
- On the wire: service message types 24 .. 27 (report, events, ask, synced), all reliable, behind the capability
  `engine.progress` (required in the Hello; the Endpoint carries 24 .. 27 only where it was agreed). Lockstep now takes
  only 16 .. 23 from the session and passes 24 .. 31 on, so the game feeds both: `while (ls.poll(e)) if
  (!progress.on_event(e)) ...`. The game says its kinds and rules match with a capability of its own.
- Guards: an unknown kind, a malformed message and more than `max_entries` (kind, id) pairs (65,536 unless the game says
  otherwise) are refused and counted. A member's asks for the state are answered once a second at most. The host's log, past
  `max_log` events (131,072) and twice the pairs held, is replaced with the state, an event per pair, which replays to the same;
  `log_rewritten()` counts these, for a game that saves only what was added.
- Tests: four machines record random events of both rules (some the same event on two machines in one frame) over a
  lossy network: every machine's state, and the game's own merge of its records plus its polls, equal the merge of all
  events on one machine, and the host's log replays to it; a member that drops in after 300 frames of events is synced
  with the state at its join and then follows; Progress beside a Lockstep on one session. ctest 16/16.

Not yet (later steps): the log handed to the next host when the host leaves (F2's rooms decide who keeps the campaign),
events applied at a tick inside a room (the game carries them in its records), and presence (item 4).

**Built (F2, first form, 2026-12-11): rooms in `Lockstep`** (`LockstepConfig::room`, test `tests/net/test_rooms.cpp`).
- A room is a `Lockstep` over some of the session's members: `room` (1 .. 255; 0 is the session's own stream as before),
  `room_host` (the member that completes its ticks: any member, not only the session's host), `room_members` (at its
  start). Each machine runs one room at a time; a session holds as many as its members form.
- Its messages are wrapped in service type 23 (u8 room, u8 the inner type 16 .. 22, its body), so rooms never mix; a
  room's messages between two guests pass through the session's host (Session's relay, as every guest-to-guest message).
- Slots are the session's (`capacity` required): a player keeps its slot in every room, the slots of members not in the
  room are zeros.
- Moving: the old room's host calls `dismiss(member)` (zeros from its first missing tick, as a member leaving the
  session); the member makes a new Lockstep with `room_join` (waiting, as a drop-in); the new room's host calls
  `admit(member)`: its slot from the first tick not complete, held there (`holding()`) until the game handed the room's
  state to it and called `release()` (9.20's transfer). A member leaving the session leaves its room the same way.
- Tests: four machines, two rooms at once (one hosted by a guest), lossy network; each room equal to a one-machine run
  of its own members' inputs; then a member moves from one room to the other and both rooms go on, every machine of a
  room the same, no desync. ctest 17/17.

Not yet: a room's host leaving (the room formed again from one member's state), and the clock's round trip for a room
host that is not the session's host (measured to the session's host today).

**Built (presence, 2026-12-11): `rac::net::Presence`** (`src/rac/net/presence.h`, test `tests/net/test_presence.cpp`).
- The session's directory of who is where, for the menus and for the game's choice of room at a move: one entry per
  member (its room, 0 none; its level, -1 none; a state byte of the game's: playing, menu, scene, loading; up to 32 bytes
  of the game's own), set by that member only (`set()`).
- The session's host keeps the table: its own entry at once, a guest's by a reliable message (type 28) sent at the next
  `update()` and only when it changed; at each `update()` where the table changed (an entry, a member leaving, a member
  coming) the whole table goes to every member (type 29, numbered: `version()`). A guest's Presence asks for the table
  once (type 30), since it may be made after the host's last table came (a drop-in). A member that leaves is taken out.
- Capability `engine.presence` (required in the Hello), types 28 .. 30; the Endpoint carries them only where it was
  agreed; Lockstep passes them on as it passes Progress's.
- Guards: a guest's entry naming another member, malformed messages: refused and counted.
- Tests: four machines over a lossy network (with and without a Lockstep beside it): every table the same, each entry
  as its member last set it; setting the same entry again sends nothing; a member leaving is taken out everywhere; a
  member dropping in has the others' entries before it sets its own, then everyone has its. ctest 18/18.

Not yet: the game's use (rac1 `docs/multiplayer-modes.md` 12: the Online tab's list, a move choosing its room).

**Built (blocks between guests, 2026-12-11): engine.session 3.** A room's host may be a guest (F2), and a newcomer to
its room needs the room's state, which is a block (a state transfer, up to 16 MiB). Until now only the session's host
and a guest could exchange blocks. Now `Session::send_block` from a guest to another guest goes to the session's host as
a block of its own (session type 10: u8 to, u32 type, payload) and the host sends it on as a block (type 11: u8 from,
u32 type, payload): it arrives as one kMessage from the sender. Only with engine.session 3 agreed by both ends
(`can_relay_block()` tells the sender about its link to the host; the host passes it only to a guest that agreed 3).
Tests: a 70 KB block from one guest to another through the host; refused with a host of version 2. ctest 18/18.

### 9.22 Co-op for N players: the engine's model (design, 2026-12-11)

Daino, 2026-12-11: the synced mode of 9.21 is the games' co-op: Deadlocked's co-op brought to the other chapters,
played in split screen and online alike, and sized for more than two players from the start. RAC1, RAC2 and RAC3
get it built new; Deadlocked's own co-op is adapted onto it later, keeping its original experience for two players and
allowing more.

**What the engine owns** (one model for every game):
- **The players.** A table of N players (default cap 4; the cap is the game's: memory, screen parts). Each player has a
  slot in the lockstep stream (9.11), whether its pad is on this machine (split screen) or another (online): local and
  network players are the same thing to the game. Drop-in and leave (9.20) add and remove players mid-game.
- **The views.** One view per local player, 1 to 4 parts of the screen; online, each machine shows its own players'
  views. The view list and its layouts are the engine's; each view's camera and HUD are the game's, per player.
- **The rules, as a policy the game fills in.** For each kind of state: shared or per player (RAC1 synced: one
  inventory, health per hero; Deadlocked: as its co-op is). Deaths: the countdown (a lost player back beside a living
  one when it ends, the level's soft reset when everyone is down; times per game). Menus: a pause or a shop opened by
  anyone is everyone's. Targeting: each enemy aims at the nearest living player. Pickups: the player who takes it
  (shared state then fills the one copy). Scenes: played for everyone.
- **The game's side**, an interface each game implements: where its player count lives (a count word, or the engine's
  table for a game built new), make player k's state current (rac1 today swaps contexts
  around its one-hero code; a native game holds players as values), the nearest living player to a point, put player
  k back beside player j, restart the level from its checkpoint, and per player: its camera, its HUD, its pad.

**Deadlocked.** Its co-op already has two heroes in the game's own code. What it assumes about two (arrays of two
players, the split screen's two halves, the HUD's layout, spawn points, the death countdown, the Gladiator missions'
scripts) is being asked of the Deadlocked thread; each assumption becomes either an engine table sized N or a game
change that keeps two players exactly as the original.

**What the Deadlocked thread found so far** (rac-engine `docs/deadlocked.md` 9, branch `dl/coop` 73689ec; first
notes, nothing measured yet):
- Story co-op is the same code as the story's ids 1..15, run as ids 21..35 with a mode set (the trigger `f_4ca8e8`;
  mode words 0x21edd4 / 0x21edd8 or 0x21ee18). The +20 maps have their own map data.
- The front end keeps a per-player settings table of 8 (0x1dfab0).
- The original multiplayer image (ids 41..74) handles more than two players (up to 10 online, 4 local by public
  sources, not yet checked in the code). Medius/DME is stubbed and replaced by rac::net, so no network code is fixed at 2.
- To measure, each classed as a count word or table, or a fixed pair: the hero array, the views (split halves), pads,
  HUD, the death countdown / revive / soft reset, spawn points, mission scripts naming player 0 / 1, the camera per
  player.
- Their proposal, taken into the model: a game declares where its player count lives (an EE word; default the
  original's value, 2). Fixed pairs become ported loops, proved at count 2 against the original. Deadlocked's first
  milestone: online, two players, one view per machine (no split screen).

**Steps:** C1 the player table and the views over Lockstep (rac1's players.cpp is the first user: its contexts, its
split screen, its drop-in); C2 the policy table and the deaths' countdown in the engine (rac1 S2 moves there); C3
Deadlocked's co-op on it for two players (the original's behaviour, byte-checked), then more than two.

### 9.23 The games' shared pieces: the pad record, the page state, the co-op players (step B, 2026-12-12)

RAC1's online play (its `net_play` and `players`, rac1 branch `claude/project-thread-hm1caj`) grew three pieces that are not
RAC1's: what a player's input is on the wire, how a game's state is hashed and handed to a joining guest, and who plays from
which slot. RAC3's plan (rac3 `docs/online-mp.md` 7, step B) and Deadlocked's co-op (9.22) need the same, so they move
here, into `rac::net`, unchanged: RAC1 now calls them and sends the same bytes (each test checks the engine's code against
RAC1's, copied into the test as the reference).

- **`rac/net/pad_record.h`: the N0 pad record** (online-n0.md). 15 bytes: the PS2 packet's two button bytes inverted
  (pressed bits), its four sticks XOR 0x7f (distance from the centre), a flags byte (`kPadRecordNext`, `kPadRecordPrev`,
  `kPadRecordPresent`: a player in the game; a slot whose machine left gets zeros, so its player leaves at that tick on every
  machine) and four int16 (look x/y, aim x/y: radians x 4096, rounded, clamped). An idle pad is all zeros. `PadRecord` with
  encode / decode, from / to the PS2 packet, `pad_record_quantise` / `unquantise`, and `PadRecordMerge` (several records
  as one pad, RAC1's co-pilot: buttons and flags OR'd, each stick axis the one pushed furthest, look and aim summed and
  clamped). A game whose pad is not the PS2's maps to the packet first.
- **`rac/net/state_sync.h`: the page state.** The game gives a `StateSource` (a page count, each page's 4096 bytes, its
  flush and import of state kept outside the pages); the engine gives the page hash (64-bit FNV-1a over 8-byte words with a
  fold after each), the state's hash (FNV-1a over the page hashes: Lockstep's desync check), the guest's request (u32 n,
  n x u64), the pages that differ, the host's blocks (u32 k, then k x (u32 page, 4096 bytes), at most 4000 a block: the
  Session's 16 MiB) and the guest's apply (pages past the count skipped but counted, so a short transfer fails the count
  check). `state_pages_differing` takes the size of what came beside the count it claims; the form without it is for a game
  that has checked the size itself. What goes around them stays the game's: RAC1 puts its level word before the request and its memory card, player
  parts, heroes and clock after the pages (its own messages). RAC1 has two sources: the transfer's (all RAM pages, then the
  scratchpad's four) and the desync hash's (the first 32 MB, then the scratchpad, as RAC1_RAMHASH).
- **`rac/net/coop.h`: the co-op players (9.22 step C1, first part).** `CoopSlots`: slot s plays player s + 1, except a lead
  slot (a free-mode room hosted by a guest: the room's host is player 1) that trades places with slot 0. `CoopCountdown`:
  synced co-op's death countdown as a timer (who is down since which frame, frames left, due); what down, beside and restart
  mean is the game's. RAC1 uses `CoopSlots` now; its deaths (`players.cpp`) keep their own timer until C2 moves the rules,
  because their "not down" is frame 0 and moving them is a change to prove on its own.

Tests: `net_pad_record` (20 000 random records and 5 000 merges against RAC1's code), `net_state_sync` (hashes, request,
blocks, apply against RAC1's code; a transfer makes two sources equal; skipped and cut entries), `net_coop` (every lead and
slot against RAC1's formulas; the countdown). RAC1 proof: its single player and net runs' hashes the same before and after.

- **Packed pages (2026-12-20, `engine.state_pack`).** A drop-in moved every differing page raw: RAC1's join of 19.12 sent
  2,156 pages (8.6 MB) over the internet while the host waited. `rac/net/state_pack.h` is a small LZ codec of the engine's
  own (no dependency: Linux, Windows, macOS and the Wii U alike; LZ4's block format in spirit, not its bytes), and
  `state_pages_block_packed` the packed block: u32 k | `kStatePackedBlock`, then k x (u32 page, u32 size, the packed page, or
  the raw page where packing does not shrink it). Each page stands alone, so a bad one is skipped and the state's hash after
  the transfer catches it. `state_pages_apply` reads both forms. The Session puts `engine.state_pack` 1 in its Hello
  (`SessionConfig::state_pack`, on); `Session::state_pack_with(member)` says whether that peer agreed it (the host: that
  member; a guest: the host). A game packs only for a peer that agreed and sends raw blocks to any other, so an older peer
  still joins. Measured on the pages that differ between two of RAC1's Novalis states: 479 pages, 1,916 KB raw, 834 KB packed
  (2.3 times; lz4 -1 per page 829 KB, zstd -1 per page 640 KB), packed in 5 ms and unpacked in 2 ms. Test: `net_state_pack`
  (the codec on zeros, runs, noise and EE-like pages, cut and damaged inputs under the sanitizers; packed blocks; a host and a
  guest each with and without it, in both directions).

### 9.24 Relay-only joins: `LobbyConfig::punching` (2026-12-12)

A game that joins or hosts through a relay punches for a direct path (9.15) unless its `LobbyConfig::punching` is false:
then that machine's `RelayTransport` keeps every datagram on the relay. Either side off keeps the pair relayed (the side
that does not punch never answers the other's probes). For testing (rac1's `RAC1_NET_PUNCH=0`: two processes on one PC
that would otherwise find each other directly at once) and for a player who wants the relay only. Test: `net_lobby`'s
`test_punching_choice` (both on: the host's row for the guest says direct; host off or guest off: relayed).

### 9.25 Lockstep's input messages paced (2026-12-12)

Found on the PC (rac1 r3, through the relay): a guest waiting for the host's state calls `Lockstep::update` in a loop, and
every call sent its input message: about 35 000 datagrams a second, 433 000 in a minute, all forwarded by the relay. Now
`send_inputs` sends at once when anything its messages carry changed (the complete and input ticks, the acknowledgements,
the newest records of each side, the early records: `send_signature`), and otherwise repeats them at most every 4 ms
(`kResendEveryUs`, a quarter of a tick: a lost datagram is still made good well within the tick). Nothing is delayed:
a new record goes out on the update that sees it. Test: `net_lockstep`'s `test_wait_loop_quiet` (a guest's 20 000 updates
in 100 ms send at most 30 messages, the play then goes on in sync; without the pacing: 20 000).


### 9.26 The network directory: a public list of games (2026-12-13)

The "small matchmaking server" of section 7, item 4. The server is its own project,
[rac-native-network](https://github.com/RAC-Native/rac-native-network): a list of open games per game id, over HTTPS, next to
a relay (9.12). Its `docs/protocol.md` is the API. `rac/net/directory.h` is the client:

- **The player gives one address**, or keeps the project's (`kDefaultDirectory`). The directory names its relay, and `LobbyModel::set_relay` hosts
  there. A server without a domain name signs its own certificate and gives an address that ends in `#sha256=<its key>`:
  then only that key is accepted.
- **Hosting**: `Directory::publish` each frame with what the list shows (name, mode, map, players, the game's own pairs) and
  `LobbyModel::full_code()`. The client sends what changed, a heartbeat otherwise, and lists the game again when the server
  restarted. `unpublish`, or the Directory's end, takes it off.
- **The host's key** is in the listing and in what `join_code(game)` gives, so the game joined is the one listed (9.27).
- **Joining**: `browse(true)`, `games()`, then `LobbyModel::join_code(directory.join_code(game))`. The session does not know
  how its players met, so everything above it is unchanged.
- **Games stay apart** at every step: the server keeps a list per `game_id`, the client asks only for its own and drops
  anything else, and the handshake refuses another game, protocol major or `sim:` id (9.3). A game of another build is on
  the list but not `joinable()`, so a menu can say why.
- **What the server sends is not trusted**: JSON read whole or not at all, sizes and counts bounded, texts cleaned of
  control and direction characters, a code that names another relay dropped.
- **HTTPS** (`rac/net/https.h`) is the system's: WinHTTP, or libcurl opened with `dlopen` on Linux and macOS, so no game
  links or ships a TLS library, and a system without one only loses the list. Requests run on one thread; `update` never
  waits. Another platform (Android, a console) gives its own `HttpClient` in `DirectoryConfig`. On exit the last requests
  have a second to go out.

This is the one part of `net` with a thread and a dependency on the system's HTTPS; nothing runs until a game makes a
`Directory`.

Proof: `net_directory` (the JSON reader on malformed and cut texts; addresses; browsing, another game's rows dropped, a
server that fails, is no directory or is too new; publishing: the heartbeat, a change, a lost update sent again, a restart, a
new code, a refusal not repeated, leaving). Against the real server, on Linux and with the Windows build under Wine: listed,
found, unlisted on exit; a wrong pinned key and an unknown certificate refused before anything is sent; a public certificate
accepted. Not run: real Windows, macOS.

### 9.27 The host's identity (2026-12-14)

The key exchange of 9.10 is between a guest and whoever answers. A hostile relay, or anyone else on the way, could answer as the
host and join the real one as the guest, and then read and change everything. A guest that knows the host's public key is safe
from that:

- **The key**: a listening Endpoint makes an X25519 key pair of its own (`host_key()`), kept for its life and never written down.
- **The proof**: ACCEPT ends with that public key and a proof: BLAKE2b-256, keyed by the X25519 of the host's key and the guest's
  handshake key, of a label, the host's key, both handshake keys, the nonce, the connection id and both Hellos. Only the
  holder of the secret half can make it, for this handshake alone, and nothing in the handshake can be changed without
  breaking it.
- **The guest** that was given a key (`EndpointConfig::host_key`) ignores an ACCEPT without a right proof. A true one may still
  come; if none does, the connection times out, and the detail says that what answered is not the host. A guest with no key
  connects as before, also to a host of protocol 1.0. An older guest ignores the two fields.
- **How the key gets to the guest**: on the network directory, over HTTPS (9.26), or in the full code, made to be copied:
  `K7QM-2XA@relay.example.org#<43 characters>` (`LobbyModel::full_code`, `host_key.h`). The short code, made to be read
  aloud, does not carry it: it is as safe as the relay is honest. Nor does a game found on the LAN.
- Guests connect only to the host, so there is nobody else to identify. The host does not know who a guest is: that takes
  accounts, which this project does not have.

**Whom a player trusts, by the way they join.** Every connection is encrypted; what differs is how sure the guest is that the
other end is the host it meant.

| The guest joins by | Who could stand in for the host, and read and change the game |
|---|---|
| the directory's list, or a code looked up there | whoever runs that directory: it says which key is the host's. Nobody on the way: it is HTTPS |
| the full code (`...#key`) | nobody, if the code came by a channel others cannot change |
| the short code (`K7QM-2XA@relay`) | whoever runs the relay, and whoever can change the traffic on the way to it |
| a game found on the LAN, or a typed address | anyone on that network, or on the way to that address |

So the short code and the LAN are for people who trust the relay, or the network they are on: friends on a relay of their own,
a home. On a network shared with strangers, or on an unknown relay, the full code is the one to send. A menu that shows the
short code should offer the full one to copy beside it, and not call a LAN game or a short code verified.

In every case the relay and the directory see the players' IP addresses, and so do the two players once they are direct
(9.24 turns that off). The host runs the game and is believed about it: a player trusts the host they join. None of this
protects from somebody who was given the code.

Limits that came with it, after the audit of 2026-12-13: a place is kept for 256 sequenced message types per connection
(`max_sequenced_types`), only of agreed types; a block's memory grows with what has arrived, not with the size it announces;
a guest that connects and does not join within 10 s is closed; the LAN list holds 256 servers. A table from the host with a
slot past 63, a slot given twice or an impossible member is dropped, and a Lockstep of more than 64 slots is refused. The hash
of an address is keyed at random in each process, so nobody can choose addresses that fall together.

Proof: `net_endpoint`: the right key connects, another does not; an ACCEPT with any one byte changed after its nonce, cut short,
or made by another host that shows the right public key, does not connect; packets recorded at the start and sent again after
40,000 others deliver nothing, hold nothing up and keep nothing alive; 1,000 made-up types leave 16 behind at a limit of 16.
`net_relay`: 1,000 made-up addresses leave nothing, a wrong code too many is not answered. `net_lockstep`: made-up reports are
refused and accuse nobody. `net_session`: the silent guest is closed, the made-up tables dropped. `net_lobby`: the full code, and one with another key.

### 9.28 Starting together from a lobby: StartGate (2026-12-14)

`Session::start` tells every member at once, but their games then load for different times, and a game that travels (a co-op
campaign: every machine to the host's level) cannot begin before all are there. `rac::net::StartGate` (`start_gate.h`,
capability `engine.start_gate`, service message 31) is made on every member at `kStarted`. Each says `here()` when it has loaded;
the host opens the gate once the members of the start are all there, itself included, and tells everyone who is missing
meanwhile, for a waiting line. A member that leaves is not waited for. After `limit_us` (60 s from the first one there) it opens
without the late ones and names them: the game lets them in as late joiners (9.20) or drops them. What "here" means and what
follows (a state transfer, a Lockstep) stay the game's. `LobbyModel::start_now` is a lobby's Start button: the host's own
readiness is given by pressing it, and `not_ready()` names who is still waited for before that.

Proof: `net_start_gate` (loss, delay and jitter: not open before all are there, the same missing members on every machine, one
leaves, one never arrives, the host itself late, the host alone) and `net_lobby`.

### 9.29 Out of sync: the host's state again (2026-12-14)

Until now a mismatch of the state's hashes was only reported, and the machines played on apart. `Lockstep::resync()`, the
host's, stops the stream at T, the first tick not complete, and tells every machine (a desync message, 19, that names no member, reliable: every number
from 16 to 31 is taken; a guest of an older build only logs it). Every machine plays up to T. There the host is `holding()`, and the game hands out its state
as to a drop-in's newcomer (9.20, 9.23): each guest sends its pages' hashes, gets the pages that differ, and checks the whole
state's hash. `release()` then lets the stream go on. Hashes of ticks before T are dropped on both sides, so one divergence makes
one resync and not one for each report on its way.

When to ask is the game's: rac1 asks at the first mismatch, waits for a frame its state may go over at (in play, no dialogue
stream), and waits longer each time when mismatches keep coming. A dedicated host has no state to give and refuses.
Tests: `net_lockstep`, `test_resync` (one machine's state spoiled in the middle of a run with loss and jitter).

### 9.31 The guests' inputs follow the network (2026-12-16)

A lockstep's inputs are for a tick a few ahead (`delay`, 3 in rac1: 50 ms). A guest's must reach the host in that time, the
round trip and its variation included; on a wifi that delays and loses packets they often do not, and then every machine waits.
With `LockstepConfig::max_lead` the host follows each guest: it counts the times the stream waited for that guest's inputs
(4 ms or more), and when that keeps happening (twice in a second, or in two of the last five) it raises the guest's lead by a
tick, up to `max_lead`. After 15 s without a wait it tries one tick less; a lowering that brings the waits back within 15 s
doubles that time. A single late moment changes nothing. The try may cost the host one wait of a tick: a guest that fell behind
while the network was bad comes back in step with it.

The lead is only when a machine's inputs are given. The stream, the ticks and the simulation are the same with any lead, so
nothing of it can part two machines. The host tells it in the clock message (21), a byte after the clock: a guest of an older
build reads the clock alone and keeps its lead. The game submits again in the same frame while `needs_input()` (a lead that grew
asks for one more record) and skips the frame whose input is not asked for (a lead that shrank). It is for a game that simulates
at most one tick a frame: one that takes every tick there is "waits" each frame by design. `max_lead` is off (0) unless the game sets it.
Cost: the guest's own inputs are felt later by the ticks added, 17 ms each.

With it, the messages leave sooner. `Endpoint::update` sends what was queued before it, and a Lockstep queued the inputs of a
frame in the next frame's update: they left two frames after they were given, and the host's complete ticks one frame after
they were known, about 50 ms of the round trip spent in queues. With `LockstepConfig::send_at_once`
`advance()` sends them (`Endpoint::send_now`) in the frame they are given in; a Session sends at once what it passes on between
two guests. A frame's packets are two where they were one.

Tests: `net_lockstep`, `test_lead`: 15 to 40 ms each way with 3 % lost.

### 9.32 Random bytes on the Wii U (2026-12-20)

Everything secret in 9.10 and 9.27 starts from `crypto::random_bytes`: the handshake's X25519 keys, the host's own key, the
server's cookie secret and the relay's tokens. Every PC host takes them from its system's generator (BCryptGenRandom,
arc4random_buf, getrandom). The Wii U has no such source for a game: wut offers none, and the console's hardware generator sits
behind IOSU's `/dev/crypto`, which only IOSU's own modules may open. There the bytes come from a pool seeded once from the
timer's jitter (thousands of readings of the tick counter around short sleeps), then BLAKE2b of the pool, a counter and the
time for each 64 bytes, with the pool hashed forward after each call.

That is weaker than a system generator, and how much weaker is not measured: the seed's real entropy depends on how much the
tick counter's readings vary on that console. What it means:

- **A Wii U as a guest**: its handshake key and its share of the session key come from that pool. A weak seed would let someone
  who recorded the traffic try to guess the key; the host's half (from a PC) does not help, because X25519's shared secret
  needs only one side's secret.
- **A Wii U as the host** is the weaker case: its host key (9.27), its cookie secret (9.4) and every guest's session depend on it.
- **The rule for the games**: a game on the Wii U hosts only LAN and local games. An internet game, through the directory or
  a relay, is hosted by a PC; the Wii U joins it. Adding a real source later (an IOSU call opened to the PPC, if one is found)
  changes only `random_bytes`.

### 9.33 The game's port opened on the player's router (2026-12-24)

Hole punching (9.15) leaves three kinds of pairs on the relay: a symmetric NAT with a port-restricted or another symmetric one.
For players far from the relay that is a long detour. A home router can often be asked to open a port, and one open port, on
either side, is enough for all three.

| | needs | opens the way when |
|---|---|---|
| hole punching (9.15) | nothing | at most one of the two NATs is symmetric, and the other lets any port of a host in |
| PCP, NAT-PMP, UPnP (this) | one of the two routers has it on, and a public address | always, whatever the other NAT is |
| neither | | both players behind a provider's NAT (carrier-grade), or routers with all of it off: the relay, as before |

`PortMapper` (`rac/net/portmap.h`) asks for it on a thread of its own: PCP, then NAT-PMP, at the default route's router (1.25 s
without an answer), then UPnP's Internet Gateway Device (multicast search on that router's interface, 2 s; its description;
`AddPortMapping`). `RelayTransport::set_port_mapping` uses it:

- **When**: a host asks as soon as it has its code; a guest only when its first probing window (2 s) found nothing.
- **What**: the game's own UDP port, to this machine, for ten minutes, renewed every five and removed when the session goes. The
  same number outside when it is free; a port another machine has is left alone and a random high one asked for. A game that
  crashes leaves it at most ten minutes. A router that opens ports only for good (UPnP error 725), ignores the time, or gives more
  than asked is not used.
- **Only when the player turns it on**: `LobbyConfig::port_mapping` is off, and each game has a switch for it ("The setting" below).
- **An external address that is not public** (the provider's NAT, a second router) means the port helps nobody: not used, removed.
- **Telling the peer**: *CANDIDATES* (14), from client to client inside a FORWARD, with the pair's token: the relay needs no change.
  Probes then go there too, and 9.15's rules hold (nothing is trusted until the peer's Endpoint acknowledged a datagram sent that
  way). The two sides may settle on different ways, so a direct datagram is taken from any address the peer proved or told.
  Only public IPv4 addresses are probed, four at most, and a peer can change its list eight times. They must be the address the
  relay sees that peer by, so it cannot turn a player's machine on that player's own network, nor on anyone else. (A peer the relay
  sees by a private address, at home with it, has nothing to compare: the other limits hold. One it sees by IPv6 gets no such probes.)
- **Peers from before it** (engine up to 0.1.26; rac1 0.9.0) drop CANDIDATES as a datagram that is not theirs. With one of them the
  port still helps when the router keeps the port's number; otherwise the pair is as before.
- **What a router sends is data from the network**: only the default route's router is asked, no names, no redirects, answers up to
  256 KB, and none of its text is sent back but the control path, checked.

`punching` off turns it off too. The Wii U has none of it. A game's log gets one line
a player when the way changes (`LobbyModel::poll_log`, by `GameLobby` to the game's log), without addresses:

```
the way to Clank: direct (to the port open on the other player's router; this router: not asked; the other player's: port open)
the way to Clank: relayed (no direct way found; this router: port not opened (UPnP: refused (606)); the other player's: nothing said)
```

Proof: `net_punch`: with a port open on the host's router, the guest's or both, all 16 pairs of NATs go direct and stay so; the
reports; a peer that sends rubbish, private addresses or a new list all the time. `net_portmap`: a router of the test's own on
127.0.0.1 for each protocol (opened, renewed, removed), and ones that refuse, have the port in use, open only for good, sit behind
another NAT, answer rubbish or nothing; damaged answers under the sanitizers. By hand, two LANs behind Linux NATs with miniupnpd 2.3.4 as the
router (UPnP, PCP), a relay between them, real processes: a symmetric NAT with a port-preserving one, and two symmetric ones,
relayed without it and direct with it on either side; the port gone afterwards; the same with a peer of engine 0.1.25 on either end.

**Security (reviewed 2026-12-24).** What the open port adds, and what stands in front of it:

| | |
|---|---|
| Who can send to the port | anyone on the internet, while it is open. **`RelayTransport` drops them unanswered**: only the session's players (through the relay, or by an address proven with the pair's token) and the home network get through, from the moment a port is asked for until the session ends. Before this review they reached the Endpoint: a stranger who found the port got the game's name from a LAN query and could join with no code (reproduced with miniupnpd, now a test). A second lock beside 9.34's, which covers IPv6 too; a host who turns `by_address` on opens both |
| The code a stranger reaches | the first lines of `RelayTransport::receive`: size, magic, the peer and its token. At most 2,000 such datagrams a frame |
| A flood at the port | costs the player bandwidth, as at any address known to someone; the code cannot prevent it. The router is asked for one port, not for the machine |
| A crash, a power cut | ten minutes at most, then the router closes it; meanwhile nobody listens there, unless the game is started again: then what holds is the setting as it is now, and `by_address` (9.34) either way. A normal exit removes it, waiting a second at most, also when the program ends with a game open |
| This machine's address changes, a VPN is turned on | not renewed: gone within ten minutes; with a VPN on, nobody new is told of the port from two seconds later. With a VPN on from the start the home's router is never asked, which would tell the players the address the VPN hides; where the VPN has a gateway of its own (OpenVPN), that one is asked, as the way out |
| Ports the player or another program opened | never replaced or removed: another number is asked for |
| A hostile device at home | it is not listened to unless it is the default route's router. One that takes the router's place (ARP) sees all of the home's traffic anyway: here it can lie about the port, which leaves the game on the relay, or a wrong address, which the other players do not try |
| A hostile router answer | bounded and checked (`net_portmap`: 40,000 damaged ones under the sanitizers); an error in the thread ends the mapping, not the game |
| The other players | learn the public address, as they do from the relay since 9.15. One the host has removed still knows it for the session: `Session` refuses that machine by the address the relay saw, whatever way it comes back, and its datagrams count as a flood's |

What it cannot do: tell a game's port from another's for whoever scans the internet. It answers nothing, so they see a filtered port.
The two settings are apart: this one opens the way for the session's own players, `by_address` (9.34) lets anyone in without a code.

**The setting.** Each game shows it in its online settings, off until chosen, kept with the other online choices, applied at once
(`LobbyModel::set_port_mapping`) and never turned on by an update or by a host for its guests:

- EN: *Open Router Port (UPnP)*: "While you play online, asks your router to open one port for the game, so you can connect directly to more
  players. Closes it when you stop. Off: some games go through the relay server and may lag."
- IT: *Apri porta sul router (UPnP)*: "Mentre giochi online chiede al router di aprire una porta per il gioco, per collegarti direttamente
  a più giocatori. La chiude quando smetti. Disattivata: alcune partite passano dal server e possono avere più ritardo."

One of the two players having it on is enough. Off is the default because a player's router is not the game's to change unasked,
and because without it the game works as before.

By hand, on a home router: `tools/net_router/router_check.py` with `rac-net-router` (built with `tests/net`): the port opened, reached from
outside, closed at exit, and closed by the router ten minutes after a crash; the router's list the same before and after.

Left: home routers of flesh and blood; Windows and macOS runs; IPv6 (two players with it need no NAT at all, only both firewalls
opened by the same probes: CANDIDATES already carries any address, and older builds skip the kinds they do not know).

### 9.34 Who may join by address: `LobbyConfig::by_address` (2026-12-24)

A lobby's host is reached in three ways: through the relay (a code, the online list; punched or not), from the home network,
and by its address over the internet. The last asks for no code, so it is the host's choice: `LobbyConfig::by_address`, off by
default, `LobbyModel::set_by_address` while hosting (who is in stays in).

Off, a datagram from the internet straight to the host's socket is dropped before it is read (`EndpointConfig::hear`): no
refusal, no answer to a discovery, nothing that says a game is here. The relay's players come as relay addresses, punched ones
once they have proven the pair's token, so they are not concerned; no byte on the wire changes, and players of earlier engines
join as before.

What counts as the home network (`UdpTransport::at_home`), for a host's guests:

| | |
|---|---|
| IPv4 | private and link-local addresses, this machine's loopback; 100.64.0.0/10 when this machine has one too (Tailscale). A public address never, even on the same wire (some universities, Hamachi's 25.0.0.0/8): there the host turns the option on |
| IPv6 | link-local and unique local addresses; this machine's own /64. A home of several /64 networks: from another one, by IPv4 or with the code. Teredo never |

A router that puts its own private address on what it forwards hides who is outside, and its address cannot be refused: a
machine that shares its connection has the same. So the option cannot help there.

**The player who tries** an address on the internet and gets no answer in 5 s sees `LobbyEnd::ask_for_code` (reason `kTimeout`),
decided on that player's own machine: the host sends nothing. Earlier games show their time-out text.

A dedicated server (9.14) hears everybody, as before: being joined by address is what it is for. Tests: `net_lobby`
(`test_by_address`), `net_udp` (the addresses).

**The setting.** In each game's online settings, for who hosts, off until chosen:

- EN: *Allow Joining by Address*: "Lets anyone on the internet who knows your address join your game without a code. Off: they
  need the code. Your home network always works."
- IT: *Permetti accesso con indirizzo*: "Chi conosce il tuo indirizzo può entrare da internet senza codice. Disattivata: serve il
  codice. La rete di casa funziona sempre."

### Opt-in stream incarnations and staged transfers

Games negotiating a matching application capability can set
`LockstepConfig::generations`. Bind a distinct nonzero value on both ends
of each leader/member link before sending state or admitting that member.
Joining a running session then requires explicit `admit`. The normal room
envelope gains a 64-bit link generation, including for room zero. Unbound
traffic and delayed records from previous bindings are discarded. Applications
must fence their own reliable messages with the same identity and revoke the
binding on cancellation. Existing games use the previous admission and wire
formats by default.

`TransferWindow` and `TransferBuffer` in `rac/net/transfer.h` are optional.
Send the offset and total with each ordered slice and acknowledge the next
offset at the final receiver. Limit each recipient to four 48 KiB slices
outstanding. Send decisions independently from this queue.
`StateJournal::stage` validates every block before installation. At the
game fence swap once to install, retain through the decision, then discard
on commit or swap again on abort. The game owns validation of non-page state.
