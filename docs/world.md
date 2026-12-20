# The shared world: facts (module `world`)

The games' persistent layer (Daino, 2026-12-20: "un livello comune" kept from the main menu to the exit, in single player
too). Phase 1 is the facts. A level's flags are kept and merged across levels and players. The levels themselves stay the
game's: one level in memory at a time, so the Wii U is no different.

| Part | Where | What |
| --- | --- | --- |
| The store | `rac/world/facts.h` (`rac::world::Facts`) | The game's save rows, harvested each frame and written back |
| The session | `rac/world/world_net.h` (`rac::world::Link`, header-only) | The store over `rac::net::Progress` |
| The rules | `rac/net/progress.h` (`Merge`) | `kOr`, `kMax`, and since this phase `kLast` and `kBits` |

## The rows

The game describes its rows once, and the description is the same on every machine (the game's own capability says so).
Each row has the following:

- A save row: its `base`, a `stride` between levels' slices, and `words` per slice.
- A rule.
- Whether it is `shared`.
- The loaded level's working copy (`live`), if the game keeps one.

rac1's rows, from the flag-reader scan (rac1-scratch/flag-readers, phase.txt):

| Row | Save row | Slice | Working copy | Rule | Why |
| --- | --- | --- | --- | --- | --- |
| 3004 | 0x14c050 | 16 B | 0x15fc88 | kGrow | A level's doors and items only open |
| 3005 | 0x14c190 | 256 B | 0x1ba4d0 (copied to the save row at checkpoints) | kBits | A bit per moby gone for good; classes 655 and 1038, Quartu's 233 and 491 clear bits again |
| 3006 | 0x14d590 | — | — | kGrow | Global flags |

sections.cpp's `session_bit_clear` and `rows_put` are a mod's own session state: a row with `shared = false`, or nothing.

## Each frame

1. `harvest(memory, mine)` runs after the game's step. It reads every row and returns the words the game changed: this
   machine's facts. For the loaded level it reads the working copy, not the save row. A bit set there is a fact at once, not
   at the next checkpoint.
2. `Link::record(mine)` sends the shared ones.
3. A fact from elsewhere (`Link::poll`) is carried to a tick the room agrees on (the game's lockstep records, as in
   progress.h). Then `apply(memory, row, level, word, value)` writes it:
   - into the save row;
   - into the working copy when its level is the loaded one (design point (a): both places);
   - and for a word of the loaded level, or a global row, it calls `on_fact_live(fact)` (design point (b)).

   In the hook, the game makes the level show the fact. About 70% of rac1's readers see the word by themselves. The others
   read it only when a moby spawns, so the game re-creates that moby or gives it a reaction by hand: the Blarg bridge (1028),
   the cut ships, the Batalia shuttle, Rilgar 855, Clank's pad, switch 1038, the pickups (437) and the sandmouse, mover 631,
   walker 857, Umbris's lava (1069), and the Veldin ending (885).

## The order of writes that go back

`kOr` and `kMax` need no order. `kLast` and `kBits` take the writes in the order the host merges them. The host sends each
merged word to everyone, the writer included, so every machine ends with the host's word.

One echo can be older than a newer local change: another machine's write, sent before the host had this one. That echo
must not undo the change for a frame, which would make a moby come back to life. So a word or bit this machine changed in
the last `Facts::kPendingFrames` harvests (120) keeps this machine's value:

- A fact that agrees with the change ends the wait.
- A fact that disagrees is held back, and written when the frames run out.

The count is in harvests, not in time, so the members of one room (one lockstep) hold the same words.

## Levels

- `enter(memory, level)` comes after the game's own setup has copied the slices to the working copies.
- `leave(memory, how)`:
  - `Leave::kDrop` is the game's own rule: what was not saved is lost. Single player stays the PS2's, byte for byte.
  - `Leave::kKeep` writes the store's words into the save row. Use it with a session, where the others have those facts
    already.
- `rebase(memory)` comes after a save is loaded or a new game starts. The rows as they are become the store, and none of
  them counts as this machine's fact.

Daino's rules (2026-12-20):

- A level no player is on starts again from zero. Crates and enemies come back; what `kGrow` and `kBits` keep stays.
  rac1's 3005 is written only for placements with uid ≥ 0, so what respawns never touches it.
- A player who enters a level another player is already on gets the room's state while the ship flies in.

## At the session's start

A session can start at any moment from the store, because single player keeps it too.

- The host's `Link` records its whole world.
- A guest's `Link` records only the rows that only grow (`kGrow`, `kMax`). Merging those takes nothing from anyone.
- For the rows that go back, a guest takes the host's words: `Link::adopt(memory)`, once `Progress::synced()`. A word the
  host never wrote is 0 there.

## Next

The MP thread owns phases 0 and 2 (rac1's side): rac1's rows, the hook's re-creations, and the room ticks. Progress's kind
10 in rac1 changes from OR to the rows' rules there.
