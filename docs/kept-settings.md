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

## RAC1: could it move here?

Read in its dev at 447ec65, and files made by its own writer (`src/formats/save_r1s.cpp`) passed through `from_bytes` and
`to_bytes`. **The form is the same and its files need no change, but `Values` must not rewrite them, and `Kept` does not fit as it
is.** RAC1 keeps its own code for now.

- **Reading**: `from_bytes(d, "R1PC", v)` reads its settings as they are, and RAC1 reads what `to_bytes` writes.
- **Rewriting loses data**: an id may come more than once in RAC1's files (0x200, one for each level mod; 0x300, one for each
  plugin), and `Values` holds one value an id. Of two level mods and two plugins, one each was left: a mod's progress lost.
- **The order changes**: RAC1 writes id 16 second, `to_bytes` by id. Its readers do not mind; the bytes are not the same.
- **Values of mods that are off** are carried from the file to the next save written. `Kept` leaves out ids it does not know.
- **The place**: `save<N>.pc` in the save's own folder, not `beside()`; the `.r1s` form and the online sessions' recovery copies
  hold the same bytes elsewhere. RAC1 writes and reads them through its save system, not through a path.
- **The card**: RAC1 has its own (`src/game/lib/libmc.cpp`), without `mc_card_on_save`, and does not need it: its card machine is
  translated, and calls `advanced_save_written` and `advanced_save_loaded` where a save or a load is over.
- **Another rule**: in RAC1 a loaded save's settings become the general ones too (`advanced_frame` writes the preferences whenever a
  row differs from the file), and a save without a file keeps those in force. Here a load leaves the general ones alone. Moving
  RAC1 to `Kept` would change that for its players: a choice to make, not a clean-up.

What could be shared without touching a file: the form alone, over an ordered list of (id, bytes) that keeps repeated ids, with
`Values` made from it. RAC1's `ItemList::pc_bytes` / `from_pc` and `decode_pc` / `encode_pc` would then be that code. It is about 60
lines, and RAC1's tests (`save_r1s_test`, `save_system_test`) would have to give the same bytes before and after.
