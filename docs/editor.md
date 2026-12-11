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

## The in-game edit mode (plan, 2026-12-11)

Design only: nothing here is built yet. Today the editor shows the level from above, and the game is only started to play
the cooked result. The edit mode makes the game itself the editor's view: you see the real level, its models and lights,
from a free camera; you pick an object in it, move it, and see it move at once; then save and cook as today.
[modding.md](modding.md) section 7 set the shape: a separate editor program driving a game program over a local socket.

### What stays where

| piece | holds | why |
|---|---|---|
| the editor (`rac_editor.py`, later its own program) | the level source (rac1's `level.txt` through `level_source.py`, an original level's gameplay document), undo, the panels, Save, Cook | one editor for the four games; the source is the truth, never the game's memory |
| the game in edit mode | the level loaded as the player sees it, a free camera, picking, the selection drawn, live previews of an edit | it already draws the level and runs its code: the editor never re-implements a format |
| the cooker (`Cooker`, rac1's composer and plugin builder behind it) | source to the files the game reads | an edit becomes real only through the cook, as for a player |

A live preview is only a preview: the game moves the object in its memory so you see it, the editor writes the source.
Cook, then reload, makes the level from the source again: what you see then is what a player gets.

### The game's side (rac1 first)

- **Start**: `rac1-native --edit <mod folder>` (or `RAC1_EDIT=<port>` with `RAC1_GOTO`): the game loads the level, opens
  a socket on `127.0.0.1` (a port of its own, printed in the log), and waits for the editor. Without `--edit` nothing of
  this runs: the game is byte for byte what it is now (tours 00, 07 and 08 and the parity layer stay the gate).
- **Time**: `pause` (the level's code stops; the renderer keeps drawing the frame, a debug overlay on top), `step <n>`,
  `play`. Edits are made paused.
- **Camera**: a free camera (fly, orbit the selection) that replaces the game's own while paused; `play` gives the game's
  camera back (`camera_set` / `camera_release`, ABI 11, already do this for plugins).
- **Picking**: a ray from the camera through the cursor: the nearest moby (its class's collision or bounding sphere), tie,
  shrub, or level.txt entity (an object, a trigger box, a checkpoint, a rail point), returned as the editor's entity id.
  `collide_ray` and `mobys_near` (ABI 2) are the starting point.
- **Drawing**: the selection's outline, a move gizmo (three arrows and a plane square), trigger boxes, rails and paths as
  lines, checkpoints and entries as arrows. Drawn after the frame, through the renderer's debug lines (`rac::vk`), never
  into the game's memory.
- **Live edits**: through the typed services (ABI 20): `moby_set_pos`, `moby_set_yaw`, `moby_moved`; a tie or shrub moved
  in the renderer's instance list only (its collision follows at the cook). Each live edit is undone on `reload`.
- **Reload**: after a cook, `reload` loads the level again from the new build without leaving the game (rac1's sessions
  reload sections already: `section_reset` and the soft reset are the starting point), the camera kept.

### The protocol

JSON lines over TCP on 127.0.0.1, one request and one answer per line, and events from the game (`picked`, `level_loaded`,
`paused`). Every request names the editor's entity ids, never memory addresses: the game maps ids to its objects (a moby's
uid, a tie's index, a level.txt line's id from `level_model.py`). What is game-shaped (the kinds, their fields, which can
move) the game sends at `hello`, so the editor has no `if game ==`. The same requests serve RAC3 once it loads mods (M8),
and RAC2 and Deadlocked later.

| request | answer |
|---|---|
| `hello` | the game, its level, the kinds of entity and their fields |
| `pause`, `play`, `step n` | the frame number |
| `camera {pos, yaw, pitch}` / `camera_follow id` | ok |
| `pick {x, y}` (the cursor in the window) | the entity id and the point hit, or none |
| `select [ids]` | ok (drawn selected) |
| `preview {id, pos, yaw}` | ok (moved in the game's memory only) |
| `reload` | `level_loaded` once the new build is in |
| `entities` | every entity with its kind and place, as the game sees them (to check the source against the game) |

### Steps and their proofs

| step | what | proof |
|---|---|---|
| E1 | `--edit`: the socket, `hello`, `pause` / `play` / `step`, `entities` | without `--edit` the tours and the parity layer byte-identical; with it, `entities` on the Arena and on Veldin equal to what the editor's model lists (the level source's places), and a paused game's trace unchanged after `play` |
| E2 | the free camera and picking | a scripted pick at each entity's projected point returns that entity on the Arena (all 91) and on Veldin |
| E3 | drawing: selection, gizmo, boxes, rails, paths | screenshots with the overlay against ones without: only overlay pixels differ |
| E4 | live previews, undone on reload | `preview` moves the moby in memory (a RAMDUMP), `reload` puts it back |
| E5 | the editor drives it: select in either window, drag the gizmo, Save, Cook, reload | `arena_acceptance.py editor`'s legs run through the edit mode: the cooked level the same bytes as today's path |
| E6 | RAC3 | after M8 and RAC3's own `--edit` |

**E1 done (2026-12-11).** The engine's side is `rac::edit` (`src/rac/edit`: the link, JSON lines on 127.0.0.1, and the
clock that holds, steps and plays the game; opt-in module `edit`, `tests/edit` with a stand-in game) and
`tools/editor/edit_link.py` (the editor's end). rac1's side is `tests/build/rac1/m5-edit.patch` (over m3-typed and
m4-cooker; `src/host/edit_mode.{h,cpp}`, `--edit [port]`), for rac1's thread and its gate. Ids: a level.txt object by its
name, a trigger or path by its name, a level moby `moby:<uid>`, a moby the game's code spawned `moby@<slot>`.
`arena_acceptance.py editmode` passes: held at frame 0 and answering; the Arena held at its start (frame 1469) with the
level source's 73 main-part entities found, 62 at their place and 11 moved by their code at the load (crates and the hero
set on the ground); held, stepped, played to 2200 frames with a trace byte-identical to the same run without `--edit`;
Veldin's 296 mobys each found by uid with its class, 112 at their place, 116 dropped to the ground the frame after the
start, 68 moved by their own code (birds, the ship, debris). A headless game with no editor for 120 s quits, one whose
editor's link closes holds, and the check kills its games as a process group, so a driver that dies leaves nothing
running. Not yet: ships, checkpoints, rails and entries in `entities` (the Arena's 9 of them).

### Risks

- **Replays and the journal**: rac1's renderer replays code inside a journal of memory. Live edits are made paused and
  through the journaled writes, the same path plugins use; a preview never runs during a replay.
- **What the level's own code does with a moved object** (a moby placed by its code goes back): the preview shows it, as
  the game will. The editor says which objects did not stay put after `play`.
- **Ties' and shrubs' collision** changes only at the cook: a preview moves what you see, not what you stand on.
- **Determinism**: an edit session is never part of a trace; the gate runs without `--edit`.
