# The player's progress for the launcher (module `progress`)

`rac::progress` writes `progress.json` in a game's data folder: the planet played, the planets reached, the percentage and the
time played. The launcher (rac-native-launcher) shows them on its map. The module replaces two near copies, rac1's
`src/host/progress.cpp` (the one it comes from) and rac2's, and lets RAC3 and Deadlocked have the same file.

```json
{"planet": "novalis", "planet_name": "Novalis", "level": 1, "visited": ["veldin", "novalis"], "percent": 11,
 "playtime_s": 1234, "updated": "2026-10-25T10:00:00Z"}
```

- **When**: at each new level, once a minute in a level, and at the end (`finish()`). A thread of the module's writes the file, so
  a slow disk never holds the game's; the file is replaced whole, so the launcher never reads half of one.
- **What it counts**: the planets and the time are counted here, not read from the memory card. They follow the last game
  played, and start again with a new game: the title going to `first_level`. A save made on that first level looks the same;
  a game whose saves all start there sets `first_level` to -1 and calls `restart()` when it knows of a new game.
- **The percentage**: the planets reached of those `counted`, each once whatever its levels.
- **A level without a planet** (`id` null: a mission, a comic) leaves the planet before; its time counts.

## How a game takes it

1. `progress` in `RAC_GAME_MODULES` (opt-in, needs `platform`), and `rac::progress` linked.
2. A table of `rac::progress::Planet` by its own level numbers. The ids are the launcher's: `games/<game>.json`, `planets`.
3. Once a frame on the game's thread: `frame(level, title)`, with a negative level while a loading screen runs. A game that
   counts its own time gives the seconds: `frame(level, title, seconds)`.
4. `finish()` before `std::_Exit`; a normal end needs nothing, the destructor calls it.
5. No `Progress` at all in a headless run or a testing tool: they must never write the player's file.

What a move changes: nothing in the file for rac1 (the same keys and words in the same order). For rac2 the write leaves the
game's thread, and the time is the clock's if it takes `frame(level, title)`.

## Checks

`tests/progress`: planets made up, no game data. The keys, two levels of one planet, a level without a planet, a loading screen,
a new game, a restart, a long frame, damaged files, a folder with accents, with the thread and without it.
