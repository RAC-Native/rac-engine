# Bug Fixes: the original games' own bugs, each fix a switch

Every game can have a **Bug Fixes** page: small fixes of the original game's own bugs, one row each, **Off / On**, off by default.
RAC1 has had one since 0.8.0 (its `docs/advanced.md`, "Bug Fixes"); this is the part of it that is the same in every game.

## What belongs there

- A bug of the original's code or data, with a small, local change: the sites that a later print or another region's disc fixed are
  the clearest ones, because the original's own authors say what is right.
- Not a change to how the game plays. A difficulty changed, or an exploit players use (for speedruns or for fun) closed, is a
  gameplay row's matter. Where a fix also ends a trick, its help text says so.
- Not a fault of ours. What the port breaks is fixed for everyone, with no row.
- Not what stops the game: a crash or a hang the console has too is fixed for everyone, as RAC2's `tools/recomp/fixes.py` does.

## The rules

1. With every switch off the game runs as the original and its memory is the same frame by frame. Online play compares it.
2. Fixes that are on change the simulation. Players of one session need the same ones: the host's choice, or none.
3. A global setting of the machine, in the preferences file, never in a save. Changed on the main menu, so that a playthrough has it
   from its start; a game whose menu cannot tell the two apart says which rows need a new game or a planet's load.
4. A number is for good: never used again for another fix, never renumbered (`<GAME>_BUG_FIXES`, the docs, the reports name it).

## The code

`rac/settings/bug_fixes.h` (header only, no module to name): a game's table (`BugFix`: number, key, name, help) and its switches
(`BugFixes`).

```cpp
constexpr rac::settings::BugFix kFixes[] = {
    {1, "bugfix_museum_exit", "Museum Exit", "Leaving ... (the original ...)."},
};
rac::settings::BugFixes g_fixes(kFixes, "RAC2_BUG_FIXES");
bool bug_fix_on(int fix) { return g_fixes.on(fix); }
```

- `enable(true)` in a player's run only: tests, headless runs and replays have every fix off.
- `read(key, value)` / `text()`: the `bugfix_<name> 0|1` lines, in whichever preferences file the game keeps.
- `<GAME>_BUG_FIXES=1,3` (`all`, `none`) decides for one run, over the rows and in a headless run too. It is never written to the file.
- `on(number)` where the original goes wrong, with a comment naming the fix at the site. It is one atomic load: a site that runs for
  every object every frame can ask it.

The menu page stays the game's: each draws it as its own Options pages.
