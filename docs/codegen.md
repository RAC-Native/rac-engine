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
for 64. Deadlocked, its 13: 101,286 functions, 14,285 bodies, 886 MB of source down to 126, again none different. **Not checked yet: a game running on it, and its speed** (a number that differs between levels is a load from the table).

What a game does to use it:

- compile `fold_*.cpp` with the level units' flags in place of the units (every file in the executable whole: nothing but the
  dispatcher's registrations refers to most of them);
- call `fold_select(level)` where it changes overlay, before any of the new level's code runs. A function takes the table when it is
  entered, so one still running from the level before keeps its own.
