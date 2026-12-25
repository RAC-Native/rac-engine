# Trial merge of round four

This branch, `integration/round-4`, is a trial: it is never merged as it is and has no pull request. It stands on
`integration/round-3`'s code, with the last heads of 87 and 82 (bc54749; [integration-round-3.md](integration-round-3.md) is there).

In it: 90 (3807ee8c), 91 (e4409858), 100 (bc392913), 102 (165e4120), 104 (74e04473), 106 (4dcc4bea), 103 (44088c3c), 105 (17e75763).

Not in it: 67, 92 and 99, which change generated code or what it is checked against, and go together in a round that generates the games'
code again.

## The order

90, 91, 100, 104, 106, then 102, 103 and 105. This branch took 102 before 104: the files come out the same. 104 holds 90 and 91, 106 holds
104. 102 stands on 76 and is to be pointed at `dev` once 76 is in. 105 stands on 82 and merges clean.

## The conflicts

One, not in the engine's code: `tests/run_all.py`, between 102 and 104. Both functions are kept (`find_dxc`, `python_tests`) and the text at the top
says both things. Solved in 6c1f711: `git checkout 6c1f711 -- tests/run_all.py` gives the file.

## What was built and run

In a cloud container (Ubuntu 24.04, 4 cores), with no game data and no GPU, as an ordinary user. All of it at ea9622b: what was merged after
it is documents and the last head of 103 (a tool that reads code, and its test: `codegen` run again, three times out of three).

| what | result |
|---|---|
| `tests/run_all.py`, g++ 13.3, Release | 48 of 48 |
| the same with clang 18 | 48 of 48 |
| the same, address and undefined behaviour sanitizers (g++) | 47 of 48: `script`, below |
| `script` with the address sanitizer alone | passes |
| RAC1's description with the changed modules for Windows, MinGW 13, compiled only | compiles (before 105 and the new heads of 87 and 82) |

`script` fails as in rounds two and three, and for the same reason: a store of wasm3's own (m3_compile.c:650) to an address that is not
aligned, which the undefined behaviour sanitizer stops at. No code of the engine is in it.

codegen is the slowest: 92 s with g++, 345 s with the sanitizers, on a machine busy with other builds.

## What was not checked

No game was run. 105 was read against the four real discs by its own thread, not here. `d3d12` ran its Vulkan half only. Nothing was run on Windows, macOS or ARM: `python tests/run_all.py d3d12` on a real Windows computer is the check 102 asks for.
