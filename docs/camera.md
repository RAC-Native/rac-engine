# The shared camera: plan (2026-12-10)

The camera is the first piece of game code meant to live once in the engine for every game (DESIGN.md section 7, stage D). This page
says what moves, in what shape, in what order, and how each step is proved. Nothing here moves code yet: rac1's camera is still
changing (its native stage 6), and rac3 only starts porting its own now (its stage 2).

## 1. What there is today

**rac1** (native/1.0 `dad0add0`), about 7,400 lines:

| file | lines | what |
|---|---|---|
| `src/game/camera/cameras.h` | 2,628 | the view: the record `Camera` (0xa0 bytes, 48 of them), the work blocks of each type (`CameraFollowWork`, `CameraLookWork` and ten more, 0x280 bytes), the fixed words `CameraGlobals`, and `camera_view()`, typed field objects over EE memory (`.ref()`, `.as<U>()`, `.ee_addr()`, `.copy_from()`). No address in its interface: a fixed block's address is its Veldin address translated as `OV()` translates it |
| `src/game/camera/cameras_state.{h,cpp}` | 383 | the storage: `RAC1_CAMERAS=ee` (default) or `native` (the live flags, the fixed words 0x166e00..0x167020, the per-frame copy of the active record and work block in a host object; the EE bytes an image, flushed / imported / lent; `RAC1_CAMERAS_CHECK=1`) |
| `src/game/ovl/camera.cpp`, `camera_follow.cpp`, `camera_look.cpp`, `camera_mods.cpp`, `camera_types.{h,cpp}` | 4,375 | the logic: the update, the type table (id, accept, init, update, exit), the follow and look cameras, the modifiers, types 5 .. 7 and their helpers |
| `kerwan_camera`, `novalis_camera`, `oltanis_cameras`, `shared_race_camera`, `shared_pump_camera`, `veldin_finale_camera_pan` | | cameras of one level or one kind of level: level code, stays per game |

**rac3**: its camera still runs as generated code. xmatch pairs 102 of its 126 camera functions with rac1's (rac3's `docs/native.md`,
stage 2); its record and work block layouts are not identified yet (its behaviour trace leaves `cam_type` unrecorded). Its fixed
words are in its levels' copies, reached through `LV()`.

**rac2, Deadlocked**: not looked at. Their camera code is the GC / UYA family, like rac3's.

## 2. Where it is going

Three layers, each with a different owner:

1. **The game's description of its camera** (per game, constexpr, in the game's repo): the record's and work blocks' layouts (their
   C++ structs with their `static_assert` offsets, as `cameras.h` has them), the fixed words' addresses in the game's base level and
   the function that translates them to the level in memory (rac1 `OV()`, rac3 `LV()`), the type table's ids, and one hook per
   function whose body differs between the games (the 24 of 126 xmatch leaves unpaired, plus any pair whose code differs).
2. **The view and the storage** (engine, `src/rac/engine/camera/`): `camera_view()`'s field objects and `cameras_state`'s modes
   (ee, native, check, lend), made generic over the description. The machinery is already game-neutral in rac1: what is rac1's is
   the layouts and the addresses, which become layer 1.
3. **The logic** (engine, same directory): the update, the type table's dispatch, the follow / look / scripted / orbit cameras and
   the modifiers, written once against the view, with the description's hooks where the games differ. The level cameras stay in the
   games.

**Views.** The camera is per view from the first contract: each record, work block and the active camera belong to a view
index, and a description says how many views it has (`kMaxViews`). rac1 and rac2 have one; RAC3's multiplayer program (split
screen, two to four players: [online.md](online.md) section 1) and Deadlocked's split-screen have one per local player. Layers 2 and 3 keep one view's state per index; with one view the code is what it is today.

The binding is at compile time, as for every module (DESIGN.md section 3): one game per binary, the description a header the game
supplies (`<rac_game/camera.h>`), checked by `requires` expressions. A collection binary (all four games in one) would need the
description chosen at run time; that is the open question of DESIGN.md section 11.5, and the layout above does not close it off: the
logic only reads the description through one header.

What this buys the later goals: a fan-made game or a level from another game uses the same camera types by id, with its own layouts
and addresses only.

## 3. Order and proof

| step | where | what | proof |
|---|---|---|---|
| C1 (now) | rac3's repo | RAC3 ports its camera along xmatch pairs **with rac1's file names, function names, signatures and module split** (`src/game/camera/`, `src/game/ovl/camera*.cpp`), a port table row per function (`from rac1 <commit> <file>:<function>`), RAC3's differences behind RAC3-side accessors and hooks (never edits inside a shared body), level data through the `lvd::` names rac1 uses. It identifies its record and work block layouts and records `cam_type` in its trace | rac3's `RAC3_PORT_CHECK` on every level, the oracle, its tours and gate |
| C2 | engine branch | `src/rac/facade/camera.h`: the contract of layer 1 (the names the logic needs from a description, checked with `requires`), from rac1's `cameras.h` at a pin, once RAC3 has its layouts. Every entry takes a view index (`ViewId`, 0 .. `kMaxViews` - 1; the description's `kMaxViews` is 1 for rac1 and rac2, 4 for RAC3's multiplayer program: online.md section 1): split-screen (Deadlocked) is then no API change (DESIGN.md 12.3). Both games supply `<rac_game/camera.h>`; nothing uses it yet | `tests/build` compiles each game's description against the contract; every object byte-identical |
| D0 | engine | `ee_memory`'s accessors first (stage A5, after A4's headers: a union of rac1's session heap and mods and rac3's guard hooks, not a rename) (the view reads and writes EE memory through them) and the bridge guard's scopes the storage uses. The camera cannot move before the memory it views | A4's own gates in both games |
| D1 | engine branch | layer 2: the view and the storage, from rac1 at a pin, generic over the description. rac1 keeps `RAC1_CAMERAS` / `RAC1_CAMERAS_CHECK` through `RAC_ENV`; rac3 gains `RAC3_CAMERAS` (default ee: no change) | rac1: its gate (the 9 tours byte-identical, the `RAC1_CAMERAS=native` runs with `[cameras] differs` 0); rac3: its gate, then a native run with its check |
| D2 | engine branch | layer 3: the logic, one file at a time (camera.cpp, then follow, look, mods, types), each from rac1 at a pin with rac3's hooks | each game's gate on each file; rac3's port check |

Each step is its own branch on the engine, pinned by both games and merged into `engine-1.0`'s successor after both gates pass.

## 4. Rules while it waits

- rac1's camera keeps moving in rac1. A fix there after a pin is found with `git log <pin>..<new> -- src/game/camera src/game/ovl/camera*`
  and ported to rac3 (C1) or to the engine (from D1).
- No camera code enters the engine before D1. Until then the engine only answers RAC3's questions about the API it should mirror,
  and adds the contract (C2) when asked.
