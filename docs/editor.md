# The editor: editing RAC1's levels

How to open one of RAC1's original levels, change it, and play it, with the engine's editor (`tools/editor/rac_editor.py`).
What each step writes, and why, is in [modding.md](modding.md), sections 7 and 8.2.

## What you need

- Python 3 with Tk (`python3 -c "import tkinter"`).
- RAC1's assets, as rac1's setup cut them from your NTSC-U disc (`<rac1>/assets`, with `disc/levels/levelNN/`).
- To edit in the game too: a rac1 checkout with `build/rac1-native`, built with the edit mode (the patches under
  `tests/build/rac1/`, up to `m13-scenery.patch`).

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

## Edit in the game

With `--game <rac1>`, the level can be open in the game at the same time:

- **Game** saves, cooks, and opens the game held on the level. The first view is the game's own camera.
- A level mod's rails (green), checkpoints (magenta), entries (yellow), paths and triggers are drawn over the picture, and
  can be selected and dragged like the objects. A rail's own mesh follows at Reload.
- In the game's window: the left button selects what is under the cursor; the selected object has three arrows and a
  square, dragged with the left button; the right button held turns the view, and W A S D, E and Q fly it (Shift: faster).
- What is selected or moved in one window is selected or moved in the other.
- **Undo** (Ctrl+Z) and **Redo** (Ctrl+Y), in either window: every edit since the file was opened, made in either
  window; what it moves is moved in the game too. A copy or a removal shows there after Reload.
- **Find** turns the game's view to the selected object.
- While the game is held, its window shows **the whole level** from wherever you fly: every object, the ground, ties and
  shrubs at any distance, and the sky on every side, not only what the game's camera had drawn. What the game never shows
  stays hidden.
- **Reload** (F5) saves, cooks and has the game load the level as it now is, without closing it.
- **Play** lets the game run; **Hold** stops it again to edit. Play starts from the level as last loaded: a move not yet
  reloaded goes back to where it was, in the game only.

In one of the game's own levels the ties and shrubs are dragged in the game too, by clicking where no object is; what you stand on
follows after Reload. The game opens with your own Mods choices: a level
mod with code must be turned on and confirmed in Options > Mods once, as for a player.

A level mod opens the same way: `python3 tools/editor/rac_editor.py <mod>/level/level.txt --game <rac1>`.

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
- **Not yet**: RAC2 and RAC3 levels in this window (RAC3's documents
  open, but copy, remove and cook are RAC1's).

## How it is checked

`tools/checks/arena_acceptance.py`:
- `editor`: Veldin's edits, each seen in the game: mobys moved, added and removed; ties and shrubs moved and added; the
  landing pad moved with its collision, and copied with it.
- `levels`: the same workflow on all 19 levels: the level through the editor and back byte-identical, then a moby
  moved, a tie raised with its collision and a shrub copied, each found in the game's memory in that level.

## The in-game edit mode (plan, 2026-12-11; E1 to E5 built for RAC1)

The edit mode makes the game itself the editor's view: you see the real level, its models and lights,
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
  lines, checkpoints and entries as arrows. Drawn after the frame, never into the game's memory: the engine's
  `rac::edit::Overlay` makes the lines, the game paints them (rac1: its debug menu's ImGui foreground list; the engine has
  no debug-line pass in `rac::vk`).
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

**E2 done (2026-12-11).** rac1's side is `tests/build/rac1/m6-pick.patch` (over m5-edit). The edit view is the editor's
own camera, kept by the edit mode: `camera {pos, yaw, pitch, fov, aspect}` (yaw about +z from +x, pitch up, fov the
vertical angle) moves nothing of the game's (E3 draws the picture from it while held), so a pick asks about any place of the level, seen
or not. `pick {x, y}` (-1..1, right and up) casts the view's ray against each entity's shape: a moby's or an object's
bounding sphere (the moby's words +0x00..+0x0c, in 1/1024 units, the ones the game's own collision test reads), a
trigger's box, a path's first point (0.5), the hero (1.0); `entities` now lists each shape. Of the shapes the ray meets it
answers the one the cursor is most on (its centre's distance from the ray over its size: a crate under the cursor rather
than the large mesh whose sphere holds it), the nearest along the ray between equals; a sphere round the camera only when
nothing is met from outside. The answer: the id, the kind, the distance, the point and that score; the sky gives none.
`arena_acceptance.py editmode` places the view, its maths written again in `tools/editor/edit_link.py`, so that each
entity's centre falls at a point of the picture of its own (the view turned another way each time), and picks there:
the Arena's 219 entities and Veldin's 289 each picked; a pick 0.6 of its size to its side the same as the check's own pick
over every shape, on all of them; the sky from above the level nothing. The legs of E1 pass unchanged.

**E3 done (2026-12-11).** rac1's side is `tests/build/rac1/m7-draw.patch` (over m6-pick). While held, the picture is
drawn from the edit view (the renderer's host view, as the debug menu's free camera: 60 degrees high, the picture's aspect,
which `camera` answers as `picture` and takes when it is given none); the game's camera comes back when it plays.
`rac::edit::Overlay` (`src/rac/edit/edit_overlay.{h,cpp}`, tested in `tests/edit`) turns boxes, spheres, paths and the
move gizmo into segments in the picture's pixels, cut at the near plane and the picture's edges, from the view-projection
the picture was drawn with. Over the held picture: trigger boxes (orange) and paths (blue, every point: `entities` now
lists a path's `points`) always; the selection white, a sphere's three circles or a box's edges, and the gizmo at its
place (x red, y green, z blue, the xy square yellow) about the same size on the picture however far. New requests:
`select {ids}`, `overlay [{on}]` (its lines last drawn, `[x0, y0, x1, y1, width, colour]`), `shot {file}` (the next
picture as a PPM, then the event `shot`). A build without the debug menu (`RAC1_DEVTOOLS` off) draws nothing and says so
(`drawn: false`). `arena_acceptance.py editmode`'s `arena_draw`, on the iGPU: the same view three times the same picture
and the view turned 99% of the pixels other; with the overlay against without, 3568 pixels other, all on its 85 lines
(within half their width and 2 pixels) and none off them; the gizmo of the selected object at 0.00 pixels from where the
check's own view maths puts it. `arena_play` now sets the camera and a selection while held: its trace is still
byte-identical to the run without `--edit`. Not yet: rails, checkpoints and entries (not in `entities` yet, E1).

**E4 done (2026-12-11).** rac1's side is `tests/build/rac1/m8-preview.patch` (over m7-draw; the engine needs nothing
new). `preview {id, pos[, yaw]}` (held) moves a moby or an object (its carrier moby) through the plugins' journaled
writes (`moby_set_pos`, `moby_set_yaw`, `moby_moved`), or a trigger's box (its low corner, its size kept) in the level's
list; ties, shrubs, paths and the hero are not moved live. `revert` puts each previewed entity back where it was before
its first preview. `reload` makes the game's own level change to the level it is on (a level mod's chosen again by its
level_id, as `RAC1_GOTO` does: its build read from the disk as it is now), then holds at the first frame after its start
(`level_loaded`, `paused`); the live edits are gone with the old level. `entities` now gives a moby's and an object's
yaw. `arena_acceptance.py editmode`'s `arena_preview`: held at the Arena's start, a moby, an object and a trigger moved
live to where asked (place and yaw) and nothing else of the level's 227 entities moved; `revert`: all 227 exactly where
they were; previewed again, then `reload`: the Arena loaded again and held, the three back where the load puts them and
all 227 where the first load put them, and 60 frames on it plays.

**E5 done (2026-12-12).** rac1's side is `tests/build/rac1/m9-editor.patch` (over m8-preview, on a rac1 that takes the
engine's `disc` form; the engine's ref: `integ/a5-edit-rac1-reload`). The editor's session with the game is
`tools/editor/game_session.py`, without a window of its own; `rac_editor.py` shows it (Game, Find, Reload, Play).

- **The mouse**: `rac::edit::gizmo_hit` and `gizmo_point` (what part of the gizmo is under a pixel; where a drag along an
  arrow or on the square has come to). In a window the left button selects or drags, the right one turns and flies the view;
  the request `mouse {x, y, left}` does the same without one. New events: `picked {id}`, `moved {id, from, pos}`, `view`.
- **What moves in the model** is the difference, never the game's place: the game's places carry a level mod's offset, and
  where an object's own code put it. An object the level's source does not have is said to be the game's own.
- **Reload reads the files as they are**: the mods' files are looked for again (`ContentFs::rescan`), the disc's open files
  closed and their places resolved again (`disc_files_changed`), a level mod's slot read from its new build. So a `data.wad`
  first made while the game ran is read. A build the game would not take at its start is refused with the same reason.
- **In a window** `--edit` keeps `RAC1_MODS_DIR` and `RAC1_GOTO` without the debug switch; a mod's code still needs the
  player's own yes.

`arena_acceptance.py editmode`'s `arena_session` and `veldin_session`: an object clicked in the picture and dragged 2 by its
arrow, the model's line the same 2; Save, Cook, Reload in the same game: the cooked files the same bytes as the editor's
without the game, the object where it was put, on Veldin also a landing pad raised with its collision (Ratchet stands 0.5
higher), and every entity where a game started on those files has it. `tools/checks/editor_window.py` drives the two real
windows with the mouse and keys on a display of their own.

The held view first drew only what the game's own camera saw; below, m11 and m12 draw the whole level and the sky, and m13
drags ties and shrubs.

**Undo, and the level mod's marks (2026-12-12).** rac1's side is `tests/build/rac1/m10-marks.patch` (over m9-editor; the engine
needs nothing new).

- **Undo**: `tools/editor/history.py` keeps the source document after each edit and puts a step back into the same records,
  so the selection and the match with the game's objects hold. What a step moves is moved in the game by `preview`. Ctrl+Z
  and Ctrl+Y (or Ctrl+Shift+Z) work in both windows: the game sends `undo` / `redo`, the editor does it.
- **Rails** (green), **checkpoints** (magenta) and **entries** (yellow) of a level mod, in the section Ratchet is in: listed by
  `entities` (`<kind>:<section>:<name>`), picked (a rail at any of its points), selected and dragged, as are the paths now.
  These, unlike a moby, are marks: the drag moves the line the edit view draws, not what the running game reads. Ratchet
  grinds the rail, and its own mesh is drawn, where the level was cooked until Reload.

`arena_session` drags the Arena's rail `ritorno` and entry `rientro`, reverts them, and finds them where they were dragged after
Cook and Reload; `arena_entities` finds all of the main part's rails, checkpoints and entries at their place. Not listed yet:
the ship.

**The whole level in the edit view (2026-12-12).** `tests/build/rac1/m11-edit-view.patch`, over m10-marks; the engine needs nothing
new. The held picture was made of what the game's own camera had last drawn, so a crate across the Arena showed only its shadow,
and on Veldin everything far from Ratchet was black. With `--edit`, and only then:

- the objects: the renderer's extra object pass, the one that already fills the sides in widescreen, draws them all. It runs in
  the memory journal, which puts the game's memory back after it;
- the ground, ties and shrubs: while the game is held, the renderer takes all of them, with the detail and fog for the distance
  from the edit view.

The game's own passes are not changed. `RAC1_EDIT_VIEW_CULLED=1` gives the old picture back. The editor now holds a level five frames after
its start, when its picture is lit. `arena_session` and `veldin_session` look at far objects from near, in the picture: 10 of the
Arena's 10 crates and 27 of 37 on Veldin (0 and 0 before; the ten left are hidden behind others, dark or have nothing to draw).

`tests/build/rac1/m12-edit-sky.patch`, over m11-edit-view:

- **the sky on every side**: while the game is held, the level's own sky code runs again with the edit view's camera, in the memory
  journal, each time the view turns; its picture takes the place of the part the game's camera had in front. Looked at on Veldin,
  Kerwan, Blarg, Orxon, Hoven and Kalebo; `veldin_session` measures it on four sides;
- **what the game never shows stays hidden** (wrong in m11, on Veldin): objects with no draw distance were drawn (a grey wall by the
  landing pad), and small scenery that has a far stand-in was drawn as that stand-in, large and wrong, near the camera. Now the
  former are left out and the latter are drawn whole.

**Ties and shrubs in the game (2026-12-13).** `tests/build/rac1/m13-scenery.patch`, over m12-edit-sky. `scenery {on}` puts the
level's ties and shrubs among the entities (`tie:<class>:<n>`, `shrub:<class>:<n>`): listed, selected, dragged by the gizmo, put back
by `revert`. A click takes one only where it meets nothing else, as their spheres are large and everywhere. A live move changes
the instance and its bounds in the game's memory; its collision moves with the cook. The editor asks for them on the game's own
levels only (a document has them; a level.txt does not) and names each by its place: on Veldin all 1114 ties and 1697 shrubs
(`veldin_session`, which also drags one of each, sees it move in the picture, and reverts it).

### Risks

- **Replays and the journal**: rac1's renderer replays code inside a journal of memory. Live edits are made paused and
  through the journaled writes, the same path plugins use; a preview never runs during a replay.
- **What the level's own code does with a moved object** (a moby placed by its code goes back): the preview shows it, as
  the game will. The editor says which objects did not stay put after `play`.
- **Ties' and shrubs' collision** changes only at the cook: a preview moves what you see, not what you stand on.
- **Determinism**: an edit session is never part of a trace; the gate runs without `--edit`.

## The look: lights, materials and the sky in the editor (design, 2026-12-11)

Daino's ask (2026-12-11): the properties rac1's modern lighting reads, the lights, the materials and the emissive surfaces
that Anya-Thoughtmane and we tune today in the game's debug menu, edited in the editor instead, for the graphics
improvements and for modded levels alike. Only with Graphics: Enhanced; Original stays the original, byte for byte.

### Where they are today (rac1)

- **The files**: `data/lights/levelNN.txt` (one per level) and `data/lights/classes.txt` (moby classes on every level), in
  the game's own repository, shipped with it (`RAC1_LIGHTS_DIR` moves both). Text lines, `#` comments
  (rac1 `docs/lighting.md`, "The light editor", and `docs/materials.md`, "Tagging a texture"):

  | line | what |
  |---|---|
  | `light x y z r g b intensity radius flicker on` | a point light placed by hand |
  | `emit <tie\|shrub\|moby> <class> <offset> <rgb> <intensity> <radius> [flicker] [down] [aim ...] [joint n]` | a light on every instance of a class |
  | `emissive <kind> <class> tex <n> [strength] [threshold]` | a glowing texture |
  | `material <tfrag\|tie\|shrub\|moby\|surface> <class> tex <n> <type> [a b c] [glow ...]` | metal, wet, puddle, lava, water, mud, quicksand, grass |
  | `sun <azimuth> <elevation>`, `sun_rays off`, `sun_rays_strength s`, `sky r g b`, `rain on` | the level's sky |
  | `particles <kind> <density> ...` | the ambient particles |
  | `noauto <class>`, interiors | an automatic emitter off; the zones the sun does not reach |

- **The editor of them** is the debug menu (F1, Lights tab; debug tools on): a point picked by the crosshair or the mouse,
  the surface and the objects under it, lights added and moved, a texture tagged, Save writing the file in place (its
  comments and order kept, numbers rounded to nearest so a Save changes nothing it did not edit).
- **A level mod** carries its own `lights.txt` (rac1 `docs/mods.md`, a level's folder), read in place of the base level's.
- **Original**: none of it is read for the picture; Graphics: Original binds the original programs (rac1's
  `docs/lighting.md`, "Guarantees"; its gate checks it). The lighting only reads the game's memory, never writes it.
- **RAC3** has rac1's modern lighting ported (its M12) but none of these files yet: its interiors are a table in its
  source, and it has no hand-placed lights, materials or emissive lines.

What is in the way: the debug menu writes into the game's install (the shipped files), so a change is either the project's
or lost; a mod can only replace a level's whole file (copy everything to change one lamp, and miss later fixes to the
shipped one); the tools are the game's debug menu, on the game's window, one value at a time.

### The design

**1. Layers, merged by key.** The shipped files stay the base. A mod adds a layer with the same lines, under
`look/levelNN.txt` and `look/classes.txt` in its folder (a level mod's `lights.txt` stays read as today: it is its level's
base). The game reads the base, then each mod's layer in load order, and an entry of a later layer replaces the entry with
the same key:

| entry | what it replaces in the layers below |
|---|---|
| `light` | the one with the same `id <name>` (new, optional), or the one whose place its `was <x y z>` names; with neither the line adds a lamp |
| `emit` | the same, among the lines of its kind and class (`was`: the offset) |
| `emissive`, `material` | the same kind, class and texture (either word replaces either) |
| `sun`, `sun_rays`, `sun_rays_strength`, `sky`, `rain` | the line's word |
| `particles` | every earlier layer's line of that kind (a file may have several: levels 09 and 18 do) |
| `interior` | the same box |
| `interior_set`, `noauto` | the number |

(`was` in place of the first design's "place among the file's lights": a place number would name another lamp as soon as the
shipped file gained one.) Inside one file nothing replaces anything, as in rac1 today. The entry replaced keeps its position in
the list, so the shaders' slots do not move,
and `remove <key>` drops an entry of an earlier layer (a shipped lamp a mod does not want). A mod therefore holds only what
it changes, and a fix to the shipped files still reaches the players of the mod.

**The writer (built).** Line by line: a line whose entry was not edited keeps its bytes and its line ending, whatever its numbers'
form (rac1's Save rounded every entry's); an edited entry goes back to the line it came from, a mod's layer included; a new one
to the base file; deleting an entry that had replaced an earlier layer's writes a `remove`.

**2. One reader, in the engine.** The format, the merge and the writer that keeps comments, order and numbers
(`ps2fpu::NearestScope`) move from rac1's `mrp_lighting.cpp` to an engine module (`rac::look`, opt-in, beside
`rac::content`, which finds the layers' files: `ContentFs` lists a subtree's files from every mod instead of the first
one). The game keeps what is its own: what a kind and a class mean (rac1's tfrag, tie, shrub, moby; RAC3's the same
names, the MRP's lineage), and what it does with an entry. RAC3 then reads the same files with the same code, and its
interiors table can become lines.

**3. The editor drives the running game.** These are things you judge by eye, in the game's own picture, so the editor
does not draw them itself: it asks the game in edit mode (the protocol above), with the window on Graphics: Enhanced.

| request | answer |
|---|---|
| `look` | (held) the layers and every line of theirs: its file, its mod, its number, the entry as merged, and whether it is in the picture or replaced |
| `look_layer {file, mod, text}` | that layer's text in place of its file, in memory only, drawn at the next picture; `text: null`: the file's again. Refused with Graphics: Original |
| `look_at {x, y}` / `{click: true}` | the event `look_at`, a few pictures later: the point, its normal, the surface (kind, class, texture) and the objects there (a moby's joint), what the Lights tab shows under the crosshair today; `click`: the window's left click asks it, in place of selecting |

(`look_layer` in place of the first design's `look_set` and `look_remove`: the game's picture is always the merge of texts the
editor holds, so an undo is an earlier text, Save writes exactly what was shown, and the game edits nothing. The editor's side is
`tools/editor/look_model.py`; a `reload` drops the texts and the editor gives them again.)

The editor's Look panel lists the entries by kind with their source ("shipped", or the mod's name), edits the fields with
sliders and a colour picker, adds a light or an `emit` at the picked point, tags the picked texture with a material, and
moves the sun. Save writes the edits to the layer chosen in the panel: the mod being edited (the default), or, run in the
game's repository, the shipped files themselves (the project's improvements: the same files the debug menu writes today,
so Anya's work and the editor's are one). The debug menu's Lights tab stays as it is.

**4. Original stays original.** The look is read only with Graphics: Enhanced, as today; with Original the edit mode
answers `look` but refuses `look_set` ("Graphics: Original"), and the editor says so. Proofs: rac1's tours on Original
byte-identical with a mod that carries look layers; on Enhanced, a picture with one edited entry against one without
differs only where that light or surface reaches; the shipped files read through `rac::look` give the same light set,
entry for entry, as rac1's reader today, on all 19 levels; a file saved without an edit byte-identical to the one read.

### Steps (after M8 and E2)

| step | what | proof |
|---|---|---|
| K1 (written) | `rac::look`: the format, keys, the merge, `remove`, the writer; rac1 reads through it | the 19 levels' sets the same as rac1's reader; read and saved unchanged byte for byte; tours on Original and Enhanced byte-identical |
| K2 (written) | mods' `look/` layers (rac1) | a mod moving one lamp and tagging one texture: only those differ; with Original nothing does |
| K3 (written) | edit mode's `look`, `look_at`, `look_layer`; the editor's Look window (`tools/editor/look_panel.py`) and Save to a layer | the panel's edits seen in the game and saved to the mod; a Save to the shipped files the same as the debug menu's |
| K4 (written: `tests/build/rac3/m9-look.patch`) | RAC3 reads the same files (its interiors as lines): lights placed by hand, the sun, its rays, the interiors, and a mod's `look/`. Materials, glowing textures, lights on objects and particles are read and counted in its log, not drawn: RAC3's renderer has none of them yet. No edit mode in RAC3: its files are edited without the game's picture | RAC3 on Original unchanged; a level with a light added in the editor |
