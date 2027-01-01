# PS2 memory cards as files (module `ps2_card`)

Opt-in, host code only. It gives a game two things: PS2 memory cards read and written as files, and its saves moved between
them from the command line, so that a player can bring saves from PCSX2 or a real card, and take them back.

R&C1 wrote the card library and has commands of its own on top, which also know its save format (its `docs/saves.md`). The
commands here know nothing of a save's contents: they move whole save folders, so they fit every game.

The memory card the running game talks to is another thing: `rac/ps2/memcard.h`.

## The cards (`rac/ps2_card/card.h`)

| Class | What it is |
|---|---|
| `CardImage` | A raw 8 MB image, `.ps2`, with or without the spare bytes. Changed in memory, written whole |
| `FolderCard` | PCSX2's folder memory card (`_pcsx2_superblock`, `_pcsx2_index`) |
| `ProductDir` | A plain folder holding the save folders: the games' own `memcard` folder |

## The commands (`rac/ps2_card/transfer.h`)

```
rac3-native --save-list <card>
rac3-native --save-import <card> [--dir <name>] [--force]
rac3-native --save-export <card> [--dir <name>] [--force]
```

`<card>` is any of the three kinds, told apart by itself, or one save folder. `--save-export` to a `.ps2` file that does not
exist makes a new card.

- **Nothing is lost.** Everything is read before anything is written. Saves already there are replaced only with `--force`, and
  kept: beside the game's card in `memcard-backup/<folder>-<date>`, beside a folder card in `<card>-backup/`, an image as a
  `.bak` of the whole card. An import is made whole in another folder and then renamed into place.
- **Not only the transfers put saves there.** With `mc_card_keep_saves` (rac/ps2/memcard.h), when the player says yes to making the
  save data, a slot of whole length stays as it is, and one cut short is made again after a copy of it is in
  `memcard-backup/<folder>-cut/` (`save0.bin`, then `save0-2.bin`): the log names it. No game reads that folder, and no one empties it.
- **The other region** is listed and never imported: `Release::playable` says which discs' saves the port reads.
- **The files' times** go with them, to the second, into and out of every kind of card (`rac/platform/host_time.h`: a host file's
  time converted exactly). An entry with no date leaves the file with the time of the copy.
- Files the port keeps beside the game's (`own_endings`, such as `.pc`) stay out of images and folder cards.
- Files the port keeps for a save beside its card (`beside_endings`, `<folder>-<save>.pc`: the settings kept with a save) are put
  away by an import, in `memcard-backup` too: they belong to the saves replaced.
- Standard output is one JSON object a line (`dir`, `serial`, `region`, `files`, `bytes`, `modified`, `card`, then `playable`,
  `imported` or `exported`, `changed`, `backup`). A failure is one line on standard error, status 1, or 2 for a wrong command
  line.

The game and the emulator must be closed: each keeps its own copy of the card in memory and would write it back.

## Taking it

Add `ps2_card` to `RAC_GAME_MODULES`, link `rac::ps2_card`, and at the start of `main`, before the window:

```cpp
if (argc > 1 && rac::ps2_card::is_transfer_command(argv[1])) {
    const rac::ps2_card::TransferGame game{"rac3-native", {{"BASCUS-97353", "SCUS-97353", "ntsc-u", true}}, mc_default_card_dir(), {}};
    return rac::ps2_card::transfer_run(game, {argv + 1, argv + argc}, std::cout, std::cerr);
}
```

The arguments are UTF-8. On Windows take them from the wide command line, or a folder with accents is not found.

## Tests

`tests/ps2_card`: the card library's own test, and the commands over every kind of card with saves made up. An image exported
by them passes the check of an independent tool (mymc++), which reads the same bytes back.
