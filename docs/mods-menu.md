# The mods folder and the Mods page

`rac::mods` (opt-in, `src/rac/mods`) is what the games' mods have in common: finding them, the player's choices, and the Mods page
without its picture. It started as rac1's `mods_menu.cpp` and the choices of its `mods.cpp` (dev 447ec65a), whose words, order and file
it keeps. What a mod may contain and how it is cooked is [modding.md](modding.md).

| header | what |
|---|---|
| `rac/mods/library.h` | the mods folder: `mod.json`, `mods.txt`, the load order, which mods are on in this run |
| `rac/mods/choices.h` | `mods.txt` alone, for rac1, which finds its mods with code of its own |
| `rac/mods/builds.h` | the builds of the mods on, over a disc read by sector (rac3's way): sectors and files |
| `rac/mods/installed.h` | library and builds from the game's own folder (`mods/`, `assets/generated/mods/`, `<PREFIX>MODS`), and the setup's cook |
| `rac/mods/menu.h` | the page: a row's name and value, the help, the window over a long list, the second press for a mod with code |

**With no mods folder nothing happens**: no mod is listed, nothing is written, every read is the disc's, and the games show no Mods entry.

## The rules every game shares

- `mods/<folder>/mod.json`: `name`, `author`, `version`, `description`, `priority`, `game`. All are optional. A mod whose `game` is another's
  (`rac1`, `rac2`, `rac3`, `dl`) is listed as not loaded.
- Load order: the highest priority first, then the folder's name. The first one wins a conflict.
- `mods.txt` in the game's config folder: `<folder> on`, `off` or `on-code`. A mod not listed is on, unless it contains code: that one waits for the
  player to turn it on and confirm it. A choice applies at the next start.
- A mod that is chosen but cannot be on says why (`Mod::wait`): the row says "Needs setup", the help the reason. When what is missing is another
  game (`Mod::needs_game`, set by `Config::check`; `Item::needs_game` for a source of its own), the row says "Needs a game".
- The help begins with the mod's name: a folder's, one word, was cut by a game's box when longer than a line.

## What a game does

1. `RAC_GAME_MODULES` (or `RAC_GAME_OPT_IN`): `mods`; link `rac::mods`.
2. An `Installed` with its id, its cook steps and its disc; `cook_all` with the same steps in its setup. (rac1, whose mods hold levels and
   plugins, has its own list; a game with other folders uses `Library::find` and `Builds::set` directly.) `Config::check` gives the reasons only
   the game knows and gets the manifest, so a new field needs no change here.
3. `Builds::disc_sectors` after each read of the image and `file` where it opens a texture table.
4. Its page: a `Menu` over a `LibrarySource`, drawn with the game's own list. `row_state` and `help` give the row; `step` is Cross, left or right.
   A list that scrolls by itself needs no `scroll`, but calls `drop_confirm` when the row changes.
5. The language: `lang_of_game` of the game's own byte. The texts have their accents; `ascii` is for a font without them (rac1's).

## State

| game | |
|---|---|
| rac1 | its page's rows, words and presses and its choices file are the module's; its manifests (level mods, plugins) stay in its `mods.cpp` |
| rac3 | library, builds and page |
| rac2, Deadlocked | the builds under their reads and the cooker of textures; to do: the page, the setup's step, a source for their levels |

`tests/mods` compares the page with a copy of rac1's code on random lists and presses, and tries the library and the builds on made-up mods.
