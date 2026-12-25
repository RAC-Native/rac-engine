# Trial merge of round four

This branch, `integration/round-4`, is a trial: it is never merged as it is and has no pull request. It stands on
`integration/round-3`'s code (a241d68; [integration-round-3.md](integration-round-3.md) is there).

In it: 90 (3807ee8c), 91 (e4409858), 100 (bc392913), 102 (165e4120), 104 (74e04473), 106 (4dcc4bea), 103 (ec842cac).

Not in it: 67, 92 and 99, which change generated code or what it is checked against, and go together in a round that generates the games'
code again.

## The order

90, 91, 100, 104, 106, then 102 and 103. This branch took 102 before 104: the files come out the same. 104 holds 90 and 91, 106 holds
104. 102 stands on 76 and is to be pointed at `dev` once 76 is in.

## The conflicts

One, not in the engine's code: `tests/run_all.py`, between 102 and 104. Both functions are kept (`find_dxc`, `python_tests`) and the text at the top
says both things. Solved in 6c1f711: `git checkout 6c1f711 -- tests/run_all.py` gives the file.

## What was built and run

In a cloud container (Ubuntu 24.04, 4 cores), with no game data and no GPU, as an ordinary user. The engine's sources differ from round
three's in three files (skin.cpp, content_fs.cpp, look.cpp and its header), so the slower builds ran on what those and the new tests touch.

| what | result |
|---|---|
| `tests/run_all.py`, g++ 13.3, Release, with 90, 91, 100, 102 | 43 of 43 |
| codegen, core, verify, cook, editor (new with 104, 106, 103), g++ | 5 of 5 |
| those five, and skin, content, mods, look, borrow, edit, with clang 18 | 11 of 11 |
| the same eleven, address and undefined behaviour sanitizers | 11 of 11 |
| RAC1's description with the changed modules for Windows, MinGW 13, compiled only | compiles |

codegen is the slowest: 92 s with g++, 329 s with the sanitizers, on a machine busy with other builds.

## What was not checked

No game was run. Nothing was run on Windows, macOS or ARM: `python tests/run_all.py d3d12` on a real Windows computer is the check 102 asks for.
