# Trial merge of round three

This branch, `integration/round-3`, is a trial: it is never merged as it is and has no pull request. It stands on
`integration/round-2` ([integration-round-2.md](integration-round-2.md)). The games' trial branches are pinned to a241d68. After it came one
test's flags, this document and two new heads: 87's (96cb09c3: the push constants' register, and pipelines tried at the start) and 82's
(26133f11: what `rac-borrow` says of a mip that is not on the disc, `formats`).

In it: 87 (72daed22, then 96cb09c3), 94 (855706ad), 96 (a6e68f77), 97 (9d0591e9), 98 (5d084a5b), 95 (96903b0d). For `dev`, 87 and 82 go
in at their last heads.

Not in any round: 67, 90, 91, 92 and 99.

## The order

As above. 98 holds 71, so it goes after round two. The others can go in any order.

## The conflicts

87 and 94 merge clean (2b17168, 27f7d3d), and so do the new heads of 87 and 82 (f305774, bc54749). As in round two, all but one are two additions at the same place, both kept; the commit has the
solved files.

| PR | file | against | solved | commit |
|---|---|---|---|---|
| 96 | docs/README.md | round two | all the lines | 2365fe6 |
| 96 | src/rac/ps2/memcard.cpp | 69 | **code**: `OpenFile` keeps 69's `kept` and 96's `read_to`, `wrote`, `failed`. A save that 69 leaves as it was is not told as written | 2365fe6 |
| 97 | CHANGELOG.md, tests/net/CMakeLists.txt | round two | both entries, both blocks | 0c5f90c |
| 98 | CHANGELOG.md, CMakeLists.txt | 97, round two | both entries; one list of opt-in modules with all the names | 8009324 |
| 95 | CMakeLists.txt | 58, 72, 78, 86, 98 | the list with all the names | f659a57 |

## What was built and run

In a cloud container (Ubuntu 24.04, 4 cores), with no game data and no real GPU. The tests ran as an ordinary user. The table is a241d68's.

| what | result |
|---|---|
| `tests/run_all.py`, g++ 13.3, Release | 43 of 43 |
| the same, clang 18, Release | 43 of 43 |
| the same, address and undefined behaviour sanitizers | all but `script`: wasm3's own store, as in round two |
| `tests/vk`, `tests/gpu_vk`, `tests/gs` (run.sh, run_g2b.sh, run_caches.sh, run_scene_marker.sh), on llvmpipe | pass; the same pictures and memory as RAC2's own core |
| `tests/build` with the four games' descriptions, g++ | all compile |
| the same for Windows, MinGW 13, compiled only | all compile |
| the same, clang 18 | all compile |

With the new heads: `borrow`, `texel_order` and `d3d12` (its Vulkan half) with g++, clang and, but for `d3d12`, the sanitizers. The whole
`run_all.py` with all of it is round four's ([integration-round-4.md](integration-round-4.md), on that branch).

The Direct3D 12 backend itself was not compiled here (this MinGW's headers are too old for it, and the builds above leave it out). 87's new
head was tried by its own thread on a real Windows computer, with RAC3.

On a real Windows computer, a241d68 (clang64, run by another thread): 37 of 38. The one that fails is in `tests/setup`. `d3d12` needs DXC's
path by hand (`--cmake=-DRAC_D3D12_DXC=...`) until the small pull request about `tests/run_all.py` is in.

## What was not checked

No game was run here. macOS and ARM were not built.
