# N0: players, views and the input record in the contracts (proposal, 2026-12-10)

Status: **a proposal, no code.** For the threads writing the first contracts that name a player: the camera's C2
([camera.md](camera.md)), the pad's input, the hero's view. It refines [online.md](online.md) section 4, items 1 and 2, and
[DESIGN.md](DESIGN.md) 12.3. Nothing here changes what a game runs today: with one player every index is 0 and every object
stays byte-identical. Each point ends with what is asked of whom.

## 1. Three indices, three types

| Type | What it numbers | Range | Same on every machine? |
|---|---|---|---|
| `PlayerId` | a player in the game, local or remote: the session's slot (`Roster` slot = `Lockstep` slot, [online.md](online.md) 9.9, 9.11); offline, the local players 0 .. n-1 | 0 .. `kMaxPlayers` - 1 | yes: the sim's index |
| `ViewId` | a view the **sim** keeps (a camera, its work blocks, the active camera): view *v* belongs to player *v* | 0 .. `kMaxViews` - 1 | yes: in the sim |
| `PadSlot` | a device on **this** machine (a gamepad, the keyboard and mouse) | the host's | no: presentation |

- Each is a distinct type (`enum class PlayerId : uint8_t {}` and so on), so that passing a pad slot where a player is meant
  does not compile. They cost nothing at run time.
- **Why the sim keeps every view**: lockstep and rollback need the same RAM on every machine, so a remote player's camera
  runs everywhere even though only its owner draws it ([online.md](online.md) section 4, item 1). In RAC3's split-screen
  program the game's own view index is already the player's; the rule "view *v* is player *v*'s" keeps that.
- **What a machine draws** is presentation: a screen layout maps this machine's local players' views to rectangles (one
  full screen online, split screen on the couch). It is not part of C2 and it is not in the sim.
- **The description gives** `kMaxPlayers` (the sim's player capacity) and `kMaxViews` (the sim's view capacity, today equal
  to it where a game has per-player cameras). A machine's local player count and its devices are the launcher's and lobby's.

Asked of the camera thread: keep the name `ViewId` in C2 as camera.md has it, and state the rule "view *v* is player
*v*'s; the sim keeps all of them; drawing chooses". No rename, no churn.

## 2. The input record

The sim reads one **record per player per sim frame**, never a device. The host fills the records before the frame from the
devices (locally) or from the network (Lockstep / Rollback deliver every slot's record).

- **The engine's part** (`rac::pad`): the record type and its slot (`PlayerId`), the PS2 pad's common layout first (buttons
  `u16`, sticks 4 × `u8`: the 6-byte packet both rac1 and RAC3 already feed their pad code), then a game-defined tail. The
  tail rac1 and RAC3 both need, proposed as a shared v1 layout: a flags byte (bit 0 next item, bit 1 previous item), then
  look x, look y (and rac1's aim x, aim y) as `int16` in 1/4096 rad, zero when the mode is off: 6 + 1 + 8 = 15 bytes. The
  size is fixed per game (`kPadRecordSize` in the description, at most 255: `LockstepConfig::input_size`).
- **The game's tail** holds whatever else the sim reads from the host. Known today:
  - rac1: the PC actions next / previous item (#61, #117), two bits; the **direct mouse look** and aim (#117), today
    `float` radians handed to the game beside the packet. They go into the record **quantised** (fixed point, e.g. `int16`
    in 1/4096 rad), and the game reads the quantised value offline too, so offline and online play the same and a replay
    reproduces it. The rac1 thread confirmed (2026-12-10) that no tour golden uses mouse look (tours drive pad sequences
    through `RAC1_SIM_INPUT`; `RAC1_SIM_MOUSE` is never set), so quantising changes no golden.
  - RAC3 (the RAC3 thread's answer, 2026-12-10): the same as rac1. Beside the 6-byte `PadState` (`libpad.h`),
    `host_pad_frame` (`src/host/host_pad.cpp`) feeds each frame the enhancements' next / previous item (weapon cycling,
    M7 / M21) and `look_x` / `look_y` (M22's direct mouse look, non-zero only in Direct mode). They go into the tail the
    same way: two bits and two quantised look values. `RAC3_INPUT_LOG` already records `PadState` and next / previous; it
    gains the look values when the record exists.
- **Pressure bytes** (DualShock 2's 12 analog buttons) stay out of v1: no port reads real pressures. A game that wants them
  adds them to its tail; the record's size is part of the sim's identity (`sim:<id>`, [online.md](online.md) 9.3), so builds
  with different records never meet.
- **Rumble and lights** are outputs, per local player, to its pad slot: presentation, outside the record.

Asked of the pad / engine thread: the record type and `kPadRecordSize` in the pad contract when it is written; nothing before.

## 3. The hero and the other per-player contracts

Every facade entry that means "the player" takes a `PlayerId` from its first version: the hero's view, the hero's state,
the HUD's owner. With `kMaxPlayers` 1 (rac1, rac2, RAC3's single-player program) the parameter is always 0 and the code is
today's. Asked of every stage-B thread: no new global "the hero" accessor without the index.

## 3a. The players this frame: `rac/core/players.h` (agreed 2026-12-20, with the rac1 multiplayer thread)

The indices of section 1 say *which* player; `PlayersT<MaxPlayers, MaxViews>` says who the players are this frame, for the
engine code that means "the player" (sound's ear, the mobys' update and draw centres, later the scene's views). A game's
engine units have it as `rac::game::Players` (game.h).

| Field | What it is | Same on every machine? |
|---|---|---|
| `count` | slots in use, 1 .. `kMaxPlayers` | yes |
| `present` | a bit per `PlayerId`: in the game now (not dropped out, not an empty slot) | yes: from the lockstep records |
| `down` | a bit per `PlayerId`: dead or waiting to come back (net/coop.h's countdown) | yes |
| `team[p]` | 0 none (co-op); competitive modes' teams from 1 (Deadlocked, RAC3 multiplayer) | yes |
| `hero[p]` | position and yaw (`HeroPose`) | yes |
| `view[v]` | camera eye, forward, up, fov and flags (`kViewUnderwater` for the sound's filter); view v is player v's | yes: the sim's camera |
| `LocalPlayers::mask` | a bit per `PlayerId` played on this machine | **no**: presentation |

The rules (also in the header):

1. Every engine entry point that means "the player" takes `const Players&` (and `LocalPlayers` when it is about what this
   machine shows or plays) as a parameter. No global "the players" accessor (section 3).
2. The game fills it **once per frame**, after its simulation step, from its own state (rac1: from the players' contexts
   after the step), before the engine code that reads it. The engine never writes it; it is never part of the hashed state.
3. Code that changes the simulation (the mobys' update centres, anything whose result reaches the sim's memory) reads only
   what is identical on every machine: the sim's cameras and heroes, `present` and `down` as the lockstep records give them.
   Never `LocalPlayers`, never a drawn or interpolated camera. Sound and drawing may use `LocalPlayers`.
4. The defaults are one player (count 1, player 0 present and local): today's behaviour. Nothing reads the struct until a game
   passes it.

Not in it: whose turn it is in a context swap (rac1 swaps many times within a step, so one value a frame would be wrong); a
consumer that needs it takes it as an argument of its call. Doppler and the other per-game sound details stay in the game.

A sound's two ears, rac1's: `nearest_present(players, pos, &who, &distance)` is the session's ear, the nearest of all
present players, the same on every machine (its volumes reach the 989snd commands the IOP's mirror plays and its hash
covers, so it must not depend on this machine); `nearest_local(players, local, pos, ...)` is this machine's own ear,
presentation only. Both are `nearest_view` over a mask (ties: the lower `PlayerId`, a strict `<`; the distance as rac1's
`sound_nearest_listener` computes it). net/coop.h counts players from 1: `coop_player_id(n)` and `coop_player_of(p)` convert.

Next, one module per step, each with one player byte-identical: rac1's two ears through `nearest_present` and `nearest_local` (the first user);
the mobys' update centres from `view[]` (replacing rac1's `g_extra_view_centre`, rule 3); the scene's views.

## 4. Per game, today

| Game | `kMaxPlayers` | `kMaxViews` | Record today | Notes |
|---|---|---|---|---|
| rac1 | 1 | 1 | 6-byte packet + next / prev + direct look (floats) | online co-op needs the sim to hold a second hero: game work, later |
| rac2 | 1 | 1 | 6-byte packet (to check) | |
| RAC3 single player | 1 | 1 | `PadState`, 6 bytes + next / prev + direct look (floats) | the same tail as rac1's |
| RAC3 multiplayer (`I5BOOTN.ELF`, not ported) | 4 locally | 4 | per player, the same packet | online: more than 4 later |
| Deadlocked | 2 co-op, 4 local MP | as players | to read when Matteo agrees | |

## 5. Open, for the user or the threads

1. The quantisation step of rac1's direct mouse look (feel versus record size): 1/4096 rad proposed.
2. Where `PadSlot` → `PlayerId` is chosen: the launcher's player setup or each game's own menu (proposed: the launcher,
   shared by all games).
3. Whether a collection binary (DESIGN.md 11.5) needs `kMaxPlayers` at run time: not before the collection exists.
