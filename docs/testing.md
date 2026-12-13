# Testing: three tiers

Approved by the user on 2026-12-13. The reasons, the costs measured and the rollout are in the proposal
(https://claude.ai/artifact/B8LfKQuNoL2WT4sGQ7gXny). The gates compare a build with an older one, so a defect the older one
had passes; the smoke run judges a build on fixed limits.

| Tier | When | What |
|---|---|---|
| T0, targeted | every change, about 2 minutes | only the tests of the files touched |
| T1, smoke | every engine bump, and before a build is handed to the user; about 3 minutes a game | `tools/smoke/smoke.py` with the game's scenarios |
| T2, heavy | at night or with the PC idle, on batched changes | each game's gate, unchanged |

**What each tier allows.** T0 and T1: a working branch. `native/1.0`, `engine-1.0` and every `main`: T2 too. `main` of a released
game (RAC1, RAC2) must never break. When T2 fails on a batch, the batch is split to find the change.

## The smoke run

`tools/smoke/smoke.py <scenario> --game-dir <repo> --out <dir>` plays a scenario (`tools/smoke/scenarios/`) without a window, in a
scope of its own (8 GB, no swap, a time limit), and judges the game's profiler CSV, its memory every second and its log.

- **Known failures.** A new check that fails is listed in the scenario's `known` with its bug: reported, not blocking. It is taken
  off the list, and blocks, once it passes. With `--baseline <result.json>` (the last accepted run) a known failure still fails
  when speed or memory got worse than the tolerance.
- **Speed needs a quiet PC.** With another game running, or other processes using more than `others_cpu` cores, the speed is
  `NOT MEASURED` and the verdict `INCOMPLETE`, never `PASS`.
- **What was run.** Each result records the binary's hash and time, the game's and the engine's commits, and a build made with
  `RAC_ENGINE_DIR` (said in a `NOTE`: such a run is not the state of the branch).
- **Memory runs.** Each game also has a `*-memory.json` scenario: 5 minutes of play (18,000 frames), resident memory every
  second, a fixed ceiling and a growth limit over the last third. The short tours cannot see a steady leak (RAC2's level 3).
  They judge no speed, so a busy PC does not spoil them.
- **Pictures.** A `*-pictures.json` scenario takes screenshots and measures what a player sees at once (`tools/smoke/pictures.py`): a
  menu stretched in the wide view (against the same frame at 4:3), a thing the wider view drops (against 21:9), a flame
  squashed with the view (its height at 4:3), a flat colour at the sides, things that flicker, a glow out of its
  place, a strip at the edge. They need no accepted picture. Their limits come from the defects the user found by hand in RAC3:
  the new checks must fail on that build.
- **One heavy job at a time.** `~/.rac-heavy.lock` is the PC's one lock, for every game run and heavy build in every tier:
  `~/progetti/rac-tools/heavy-flock <command>`, which lets a play session (a `*-play.service`)
  go first. The smoke runner takes it by itself (do not wrap it: it would wait for itself), and also waits for games started without it.
- **Not here yet:** audio underruns and stalls, the pictures against approved ones, things that stay away in the side bands, split screen, the T0 picker, the night run.
- Pictures, traces and results are the game's content or a machine's: never committed.
