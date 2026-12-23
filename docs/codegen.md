# The code generators the games share (`tools/codegen`)

A game's `tools/codegen` translates the game's own code into C++ on the player's machine. What is the same in more than one game is here;
a game keeps what describes its own image (`image.py`, the units' lists, the hook points).

## One body for the levels' functions: `fold_levels.py`

Each level of these games is the whole engine linked again at its own addresses, so each generated level unit repeats it. The tool makes
one body of the functions that differ only in what a relink moves, and a table a level for the rest (its header has the format):

    fold_levels.py --ns rac3 --out <folder> [--parts 24] 1=level1.cpp 2=level2.cpp ...

It writes every level's functions again from the bodies and the tables and compares them with the units it read; one difference and it
writes nothing. The units stay the input: what else reads them (RAC3's VU0 copies) still can.

RAC3, its 34 units: 178,546 functions, 10,457 bodies (7,284 shared, 3,173 in one level), 1,547 MB of source down to 156, a table of 20,249
numbers and 739 functions a level; 7 minutes, 175,373 copies written again and none different. Of three levels the compiled code is 32 MB
for 64. Deadlocked, its 13: 101,286 functions, 14,285 bodies, 886 MB of source down to 126, again none different.

**RAC3 running on it** (all 34 levels in, no unit; 2026-12-16, the 890M): four of its gate's tours, the menu's and the start of levels 2, 9
and 12, leave the same behaviour trace, the same memory and the same pictures as the program made of the units, byte for byte. The
program's code is 168 MB for 825, its file 390 MB for 1,192. The frames take the same time: 6.2 and 7.2 ms on the first two, 6.05 to 6.42
for 6.15 and 6.17 on level 9 (three runs and two), 6.50 and 6.52 for 6.53 and 6.60 on level 12. Deadlocked's thread has it compiled and
its start identical. RAC2: not run yet.

`fold_images.py` is the same for RAC2's form of generated code, a folder an image with one statement an instruction. Its 27 levels:
117,287 functions, 7,927 bodies, 719 MB of source down to 52, none different; of three levels, 29 MB of compiled code for 59. There
`fold_select` takes the image's name, where the runtime finds which overlay is in memory, and every image's table of functions by
address still has all of them, under the shared names.

What a game does to use it:

- compile `fold_*.cpp` with the level units' flags in place of the units (every file in the executable whole: nothing but the
  dispatcher's registrations refers to most of them);
- call `fold_select(level)` where it changes overlay, before any of the new level's code runs. A function takes the table when it is
  entered, so one still running from the level before keeps its own.

## The translators RAC3 and Deadlocked share

`mips2cpp.py` (the EE's code), `regflow.py` (its registers between functions), `vu2cpp.py`, `vu2cpp_fast.py`, `vu_timing.py` (the VUs'),
`r5900dis.py` (the disassembler), `gen_common.py`. They were the same files but for a few lines in two of the games; here they are one,
and what differs is an option of `mips2cpp.py`:

| | RAC3 | Deadlocked |
|---|---|---|
| hook points | `--hooks <file>`: `callee key` lines | `--points gen/hooks.txt --points gen/hooks_levels.txt --image <name>` |
| a SYSCALL in a function of the game | an `#error` | `--syscalls`: `kernel_syscall` |

Checked against each game's own copy, in folders apart: the core, the boot or front end, the VU programs and one whole level of each
(RAC3's 2, Deadlocked's 1) come out byte for byte the same, but nine lines of RAC3's `vu1_tie_a.cpp` and as many of its fast form that
no longer keep a result nothing reads.

To take them: put `engine/tools/codegen` on the generators' `sys.path` before importing them, run `mips2cpp.py` from there in `mkall.py`,
delete the game's copies, and add the folder to what `generate_all.py` takes its fingerprint of (`CODE_INPUTS`), or a change here would
not ask for the code to be generated again. RAC2 has an older `mips2cpp.py` of its own, not merged: only its tools for hand ports use it.

The VUs' translators are RAC2's too, with `vu2cpp.CYCLES = True`, and RAC1's ([shared-code.md](shared-code.md)).

## The units' driver and the VU programs' (RAC3 and Deadlocked)

- `mkall_units.py`: the driver of `mkall.py`'s units (`gen_mkall.py` in the games): the skeletons, the dispatcher's registrations, the
  headers. A game's `gen_mkall.py` becomes `mkall_units.main(HERE, <derived units or None>)`; RAC3's derived units are its levels made
  from level 1's (`level_unit.py`), an object with `names`, `load`, `files_of` and `skeleton`.
- `vu_sets.py`, `vu_micro.py`: a game's `gen_world_vu.py` keeps its tables (the sets' addresses, hashes and entries) and calls
  `vu_sets.Sets(...)`; the files' heads and the writing are here. `includes` and `tail` are RAC3's `vu_bubble.h` line and Deadlocked's
  resident tail.

`mkall.py` (the closure of a unit) stays in each game: RAC3's has the levels derived from level 1, Deadlocked's finds more functions
reached by pointer, which would change what RAC3 generates. So do `generate_all.py`, `image.py` and `level_image.py`, the disc's layout.

Checked in folders apart against each game's own copies: every VU program, the core's start and, of RAC3, level 2 and the front end read
back, of Deadlocked, the boot module and level 1: byte for byte the same (76 MB and 108 MB of code). The other units were not generated.

## Which function is which, between two games: `xmatch.py`

RAC1's functions paired with another game's, with a score and what changed: how a port written for RAC1 is carried over, and how the
functions the games share are found. It is RAC3's tool and RAC2's, which were the same but for how the game's code is read and the pairs
used as checks. A game's `tools/xmatch/xmatch.py` becomes a `GameSide` (its name, `load`, `spot`, `spot_data`) and
`xmatch.run(Side())`. Checked: every file it writes for RAC3 and for RAC2 is the same as their own tools'.

Deadlocked needs no inventory: its side takes the function starts from its `image.py` (`is_function_start`) and the calls. Tried on the
three games (level 1 against Veldin): RAC1's functions with a counterpart are 2,124 in RAC2, 1,571 in RAC3 and 1,082 in Deadlocked;
924 of them in all three, 677 with high confidence in all three. Those are the first candidates for game code written once.
