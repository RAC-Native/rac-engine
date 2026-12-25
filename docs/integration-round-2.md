# Trial merge of rounds one and two

This branch, `integration/round-2`, is a trial: it is never merged as it is and has no pull request. It holds, on `dev` 36121e0, the
pull requests below at the heads named in its merge commits. `integration/round-3` stands on top of it (its own file:
[integration-round-3.md](integration-round-3.md), there).

- **Round one**: 57, 58, 59 (1afef40a), 60, 62, 63, 64, 65, 66, 68, 69. Not in it: 67, moved to a later round (it changes generated code).
- **Round two**: 70 to 86, 89, 88, 93.

## The order

The order above, as it was merged. What fixes it: 57 before 60; 64 before 69 (69 stands on it); 79 before 82 and 84 (they stand on it);
81 before 82 (82 holds it); 74 and 75 before 76 (76 holds both, so after them it brings only its tests). The rest can go in any order.

No order avoids the conflicts below. They come from lists that several pull requests lengthen at the same place, so of N such requests
all but the first conflict, whichever goes first. Two of them (79, 82) add their module with a `list(APPEND ...)` line of their
own and do not conflict: the form to use for the next modules.

## The conflicts

Ten merges conflict, none in the code: every one is two additions at the same place, and both are kept. The result of each is in the merge commit
named, so `git checkout <commit> -- <file>` gives the solved file when the same order is followed.

| PR | file | against | solved | commit |
|---|---|---|---|---|
| 64 | tests/ps2/run.sh | 62 | both test blocks, 62's first | a50a75f |
| 72 | CMakeLists.txt | 58 | one list of opt-in modules with both names (`glyphs`, `settings`) | 4279432 |
| 73 | CHANGELOG.md | 57 | both entries under one "Next" heading (73 had its own "Unreleased") | d516ee9 |
| 77 | docs/README.md | 58 | 58's longer line for options-menu.md, then 77's bug-fixes.md | 15d98d5 |
| 78 | CMakeLists.txt, docs/README.md | 58, 72, 77 | both modules in the three places, both lines | 70bf0ff |
| 80 | docs/README.md | 77, 78 | all the lines | 94012f4 |
| 85 | docs/README.md | 79 | both lines | 2ebf5b2 |
| 86 | CMakeLists.txt | 58, 72, 78 | the list with all the names | 8cd6dc5 |
| 89 | docs/graphics.md | 73 | both points | f27280f |
| 88 | CMakeLists.txt, README.md | 58, 72, 78, 86; 79 | the list and the needs with all the names; one README line with games and mods | 23ed87f |

## What was built and run

In a cloud container (Ubuntu 24.04, 4 cores), with no game data and no real GPU. The tests ran as an ordinary user.

| what | result |
|---|---|
| `tests/run_all.py`, g++ 13.3, Release | 39 of 39 |
| the same, address and undefined behaviour sanitizers | 37 of 39 at first, see below |
| the same, clang 18, Release | 38 of 39 at first, see below |
| `tests/vk` (66's refused submits), on llvmpipe | 32 of 32 |
| `tests/gs` run_caches.sh, run_scene_marker.sh; `tests/gpu_vk`, on llvmpipe | pass |
| `tests/build` with the four games' descriptions, g++ | all compile |
| the same for Windows, MinGW 13, compiled only (no Wine here) | all compile |

`tests/gs/run.sh` (the replica against RAC2's) and `run_g2b.sh` (the GPU core against RAC2's) were run on round three, which holds all of
this: the same pictures and memory.

## The tests that failed

| test | with | cause | now |
|---|---|---|---|
| audio_out (80) | sanitizers, a busy machine | the test, not the queue: its writer stopped at 6 vsyncs queued while the reader, after running dry, waited for 8, so both waited for ever. A game pushes without waiting | fixed here in dbd3f0f; for `dev` a small pull request after 80, or this commit picked |
| platform_coroutine (76) | clang | the test, not the coroutine: clang moved its divisions past the change of rounding | fixed here (`-frounding-math` for that test, as the games are built); the same way for `dev` |
| script, meter | undefined behaviour sanitizer | wasm3 itself (m3_compile.c:650, a 64-bit store at an address that is a multiple of 4), a library outside this repository, no change of these pull requests | passes with the address sanitizer alone; left as it is |

## What was not checked

No game was run. macOS and ARM were not built. Nothing was run on Windows.

A detail in 73's text: docs/graphics.md gives `RAC_LOOK_RAYS_NEAR`'s default as `d < 0.99999`, the header has `d < 1.0`.
