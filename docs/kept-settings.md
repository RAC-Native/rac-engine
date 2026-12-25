# The settings kept with each saved game

`rac::kept` (src/rac/kept, opt-in), and the saves' news from the virtual card (`mc_card_on_save`, rac/ps2/memcard.h). RAC1 has
kept its gameplay settings with each save since its `save<N>.pc`; this is the same for the games that came after it.

## What it does

- Each save remembers the playthrough's settings: loading it puts them in force.
- A setting its file does not say, or a save without a file, takes the player's **general** settings, those of the game's own
  settings file. (RAC1 leaves the ones in force: after a save with others, those were the other save's.)
- A setting the player changes is general too, and goes with the next save written. Loading a save never changes the general
  settings.
- A new game starts from the general ones.

**The save is not touched.** The file is ours and lies outside the card: `<data>/BASCUS-97268RATCHET-save0.pc` for
`<data>/memcard/BASCUS-97268RATCHET/save0.bin`. In the save's folder the game would list it and count its room. So an older
build, an emulator or a PS2 reads the save as ever, and a save from one of them has no file and plays with the general settings.
The file goes when the game deletes the save. A save copied over a slot by hand (or imported) takes the settings of the one that
was there, until it is saved again: what imports saves should delete the file beside them (`rac::kept::beside`).

## What is kept

A playthrough's settings, as RAC1's: the control style with its own settings, Fades, Skip Cutscenes, Buy All Ammo, the quick
select's rings. Not the machine's: the picture, the sound, the language, the bindings, the vibration and the adaptive triggers,
the mouse's sensitivity, the bug fixes.

## The file

RAC1's form, little-endian, with each game's own four letters:

| Offset | Size | Contents |
|---|---|---|
| 0 | 4 | the letters (`R1PC`; `R2PC`, `R3PC`) |
| 4 | 2 | version (1) |
| 6 | 2 | the number of values |
| 8 | ... | values: a 2-byte id, a 2-byte size, the data |

Ids are never reused. A reader skips those it does not know, so older and newer builds read each other's files; a later
**version** is a form this one cannot read, taken as no file. The ids of a setting RAC1 has too are RAC1's:

| Id | Setting | Value |
|---|---|---|
| 4 | Fades | 0 fast, 1 the original's |
| 5 | Buy All Ammo | 0, 1 |
| 10 | Skip Cutscenes | 0 the game's rule, 1 always |
| 16 | Quick Select Rings | 0 one, 1 three |
| 0x41 | the control style of player 1 | `rac::control::to_text`'s line; its vibration and adaptive triggers are not applied |

(RAC1's own ids 1 to 0x40 and 0x200 to 0x400: its docs/saves.md.)

## In a game

1. `RAC_GAME_MODULES` (or `RAC_GAME_OPT_IN`) names `kept`.
2. At the start, the settings read: `kept.start(values)`.
3. `mc_card_on_save`: for the game's own save folder, `loaded`, `written` or `deleted` with the save's file. The card tells a save
   **loaded** when the game has read past its first block: the pages that list the saves stop before it.
4. Each host frame: `if (kept.take(v)) { apply v; kept.settle(what the game holds); }`, then the player's changes, then
   `kept.choose(what the game holds)`.
5. The settings file is written with `kept.general()` for these settings, not with what is in force.
6. Where the game starts a new game (or goes back to its title): `kept.fresh()`.

A save the game refuses for a bad checksum has been read whole, so its settings are in force until another is loaded or a new
game starts; the general ones are as they were.

Tests: `tests/kept`, `tests/ps2/memcard_test.cpp`.

## Deadlocked: what is needed

Not done: its options are being made again. It uses the same virtual card, so steps 1 to 6 are all there is:

- its save folder is `BASCUS-97465RATCHET`, five slots `save0.bin` to `save4.bin`; beside them `net.bin` (the profile and the
  network's settings), `patch.bin`, icons, which `mc_card_on_save` does not tell;
- the calls its save machine makes when it lists and when it loads are to be traced, to be sure that listing stops before the
  second block;
- the letters `R4PC`; what to keep: the Modern control style (0x41), and of the rows still to come those RAC1 keeps;
- where a new game starts, for `fresh`.
