# The editor: editing RAC1's levels

How to open one of RAC1's original levels, change it, and play it, with the engine's editor (`tools/editor/rac_editor.py`).
What each step writes, and why, is in [modding.md](modding.md), sections 7 and 8.2.

## What you need

- Python 3 with Tk (`python3 -c "import tkinter"`).
- RAC1's assets, as rac1's setup cut them from your NTSC-U disc (`<rac1>/assets`, with `disc/levels/levelNN/`).
- For Play: a rac1 checkout with `build/rac1-native`, built with the mods dir patch (`RAC1_MODS_DIR`).

## Open a level

```bash
python3 tools/editor/rac_editor.py --rac1 <rac1>/assets 0 --game <rac1>
```

The number is the level (0 Veldin, 1 Novalis, 2 Aridia, 3 Kerwan, 4 Eudora, 5 Rilgar, 6 Blarg, 7 Umbris, 8 Batalia,
9 Gaspar, 10 Orxon, 11 Pokitaru, 12 Hoven, 13 Gemlik Base, 14 Oltanis, 15 Quartu, 16 Kalebo III, 17 Drek's fleet,
18 Veldin, the finale). The first time, the level's gameplay file becomes a document, `rac1-mods/level00.json`; the
next time, the editor opens that document again, with your changes. `--mod <dir>` picks another mod folder (the
default is `rac1-mods/level00-edit`).

The map shows the level from above: the ground is its collision, lighter where it is higher. The dots are its objects:
orange the mobys (things with behaviour: crates, enemies, doors), grey the ties (fixed scenery), green the shrubs
(plants). The list on the right has every object with its class and place.

## Edit

| Do | How |
|---|---|
| select | click a dot, or a line of the list |
| move in x and y | drag the selected dot |
| raise, lower (0.25) | Up / Down, or Page Up / Page Down |
| copy (2 units along x) | Copy, or Ctrl+D: a moby, a tie or a shrub |
| remove | Remove, or Delete: a moby only |
| change any field | edit the line under the list (the record as JSON), then Apply |
| zoom, pan | the wheel, the right button |
| save | Save, or Ctrl+S (the title shows `*` while there are unsaved changes) |

## Cook and play

- **Cook** writes the mod's disc files into the mod folder:
  - `disc/levels/levelNN/gameplay_ntsc.bin`, the level's objects;
  - `gameplay_pal.bin`, its PAL twin;
  - `data.wad`, only when a tie with collision was moved or copied, so its collision goes with it.
- **Play** saves, cooks and starts the game in that level with the mod (`RAC1_MODS_DIR`, `RAC1_GOTO`).

The same steps work without the window, for scripts:

```bash
python3 tools/cook/rac3_gameplay.py rac1-to-json <rac1>/assets 12 hoven.json
python3 tools/editor/gameplay_model.py list hoven.json
python3 tools/editor/gameplay_model.py move hoven.json 40 100 200 30
python3 tools/editor/gameplay_model.py copy hoven.json 40 2 0 0
python3 tools/editor/gameplay_model.py remove hoven.json 41
python3 tools/editor/gameplay_model.py cook hoven.json <rac1>/assets rac1-mods/hoven-edit
RAC1_MODS=1 RAC1_MODS_DIR=rac1-mods RAC1_GOTO=12@80 <rac1>/build/rac1-native
```

## What to know

- **Removing a moby** works as if it had been destroyed before the level loaded. If the level's own code waits for it
  (a mission target, a door's switch), that part of the level may not finish.
- **Some mobys are placed by their own code**: moving them in the editor changes nothing in the game (on the 19 levels'
  check, a few of each level's still mobys, like Orxon's uid 9, class 87).
- **A copied tie or shrub** keeps its original's lighting, baked for the original's place.
- **Ties and shrubs** are moved, raised and copied, not removed.
- **Collision**: a moved or copied tie takes its collision faces along. When they no longer fit the collision's place
  in the level file, the collision moves to the end of the level's data. The level's memory has room for that up to a
  limit, measured on each level: about 7 MB on Veldin, almost none on Quartu, Blarg and Rilgar. Cook says so when an
  edit is too large.
- **PAL**: the PAL file is written, but rac1's port runs at 60 Hz, which reads the NTSC-U file only.
- **On Gemlik Base and Quartu** a few ties share their occlusion id: a copy there may make one of them pop in and out.
- **Not yet**: undo; the game drawing the level inside the editor; RAC2 and RAC3 levels in this window (RAC3's documents
  open, but copy, remove and cook are RAC1's).

## How it is checked

`tools/checks/arena_acceptance.py`:
- `editor`: Veldin's edits, each seen in the game: mobys moved, added and removed; ties and shrubs moved and added; the
  landing pad moved with its collision, and copied with it.
- `levels`: the same workflow on all 19 levels: the level through the editor and back byte-identical, then a moby
  moved, a tie raised with its collision and a shrub copied, each found in the game's memory in that level.
