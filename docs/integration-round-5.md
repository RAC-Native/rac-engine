# Trial merge of round five

This branch, `integration/round-5`, is a trial: it is never merged as it is and has no pull request. It stands on `integration/round-4`
(54c0bd2; [integration-round-4.md](integration-round-4.md) is there).

In it: 107 (119a1721), a depth that Vulkan cannot blit is drawn; 95's newer head (0676703), the driver's version in a crash report on
Direct3D 12.

It goes into the tag only if RAC1's check on a Radeon 890M (below) passes in time; otherwise into the next one. The two do not touch each other's
files: either can go in alone. The games' pins need nothing else changed.

## The order and the conflicts

Any order, no conflicts. 107's pull request is on `integration/round-4`: it is to be pointed at `dev` once round four is in.

## 107, read against the code around it

- It changes nothing where the device can blit the depth's format: the same call as before.
- The two embedded shaders are, word for word, what the text beside them compiles to, and the SPIR-V validator accepts them.
- The source is read through its depth-only view and both images of the scaled scene have the usages the draw needs.
- RAC1 is the only game that blits a depth, and its three users of the stencil (drop shadows, ambient occlusion's marks, the world's) clear it
  before they use it: that the draw leaves the stencil alone is not seen.
- Two things the test does not cover, right in the code: a destination given upside down, and the viewport bound again
  after the draw. The first was tried here with cases of its own, and with 4K and 8K pictures.

## What was built and run

In a cloud container (Ubuntu 24.04, 4 cores), with no game data and no GPU (Vulkan on lavapipe).

| what | result |
|---|---|
| `tests/run_all.py`, g++ 13.3, Release | 48 of 48 |
| `tests/vk`, g++, clang 18, and address and undefined behaviour sanitizers | 34 of 34, three times |
| `depth_blit_test` under the validation layer, with `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1` (VK_VALIDATION alone leaves it off) | nothing about the new code; with the barriers taken away it reports hundreds of hazards |
| `depth_blit_test` with the fix taken out, or its compare or last layout wrong | fails, as it should |
| `tests/crash`, clang 18 and sanitizers | passes |
| `rac_vk` of RAC1 and RAC3 for Windows (MinGW 13), `rac_crash` of RAC2 and Deadlocked and its test for Windows | compile |
| the picture tests of the GS (replica, caches, marker, g2b) and `gpu_vk` | pass; run before 95 was merged |

The sanitizers and clang were not run on the whole suite again: round four's runs stand for what these two do not touch.

## What was not checked

- No game was run and no real GPU used. The check that decides: RAC1 on Vulkan on the 890M at a render scale of 50%, 75% and 150%, with
  effects behind a wall, against 100%.
- 95's new lines run on Windows only: `python tests/run_all.py crash` there, on a computer with a graphics card.
