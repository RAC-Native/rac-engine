# Trial merge of round three

This branch, `integration/round-3`, is a trial: it is never merged as it is and has no pull request. It stands on
`integration/round-2` ([integration-round-2.md](integration-round-2.md)). **Its code is frozen at a241d68**, which the games' trial
branches are pinned to: the commits after it change only documents and one test's flags.

In it: 87 (72daed22), 94 (855706ad), 96 (a6e68f77), 97 (9d0591e9), 98 (5d084a5b), 95 (96903b0d). 87 is still being changed: its new head
goes in here when it is ready, and what follows is about the one above.

Not in any round: 67, 90, 91, 92 and 99.

## The order

As above. 98 holds 71, so it goes after round two. The others can go in any order.

## The conflicts

87 and 94 merge clean (2b17168, 27f7d3d). As in round two, all but one are two additions at the same place, both kept; the commit has the
solved files.

| PR | file | against | solved | commit |
|---|---|---|---|---|
| 96 | docs/README.md | round two | all the lines | 2365fe6 |
| 96 | src/rac/ps2/memcard.cpp | 69 | **code**: `OpenFile` keeps 69's `kept` and 96's `read_to`, `wrote`, `failed`. A save that 69 leaves as it was is not told as written | 2365fe6 |
| 97 | CHANGELOG.md, tests/net/CMakeLists.txt | round two | both entries, both blocks | 0c5f90c |
| 98 | CHANGELOG.md, CMakeLists.txt | 97, round two | both entries; one list of opt-in modules with all the names | 8009324 |
| 95 | CMakeLists.txt | 58, 72, 78, 86, 98 | the list with all the names | f659a57 |

## What was built and run

In a cloud container (Ubuntu 24.04, 4 cores), with no game data and no real GPU. The tests ran as an ordinary user.

| what | result |
|---|---|
| `tests/run_all.py`, g++ 13.3, Release | 43 of 43 |
| the same, clang 18, Release | 43 of 43 |
| the same, address and undefined behaviour sanitizers | all but `script`: wasm3's own store, as in round two |
| `tests/vk`, `tests/gpu_vk`, `tests/gs` (run.sh, run_g2b.sh, run_caches.sh, run_scene_marker.sh), on llvmpipe | pass; the same pictures and memory as RAC2's own core |
| `tests/build` with the four games' descriptions, g++ | all compile |
| the same for Windows, MinGW 13, compiled only | all compile |
| the same, clang 18 | all compile |

On a real Windows computer (clang64, run by another thread): 37 of 38. The one that fails is in `tests/setup`. `d3d12` needs DXC's
path by hand (`--cmake=-DRAC_D3D12_DXC=...`) until the small pull request about `tests/run_all.py` is in.

## What was not checked

No game was run here. macOS and ARM were not built.
