# Movement and aiming styles in every game (`rac::control`)

Status (2026-12-16): S1 built, `src/rac/control/` with tests/control (opt-in module `control`); RAC3's prototype and its
Controls rows on rac3 branch `claude/project-thread-ehoh50` (host code; not yet on this module). Section 3 is the code
study of RAC3 and RAC2. Thread "Portare gli stili di movimento e mira su tutti i giochi".

## 1. Why

Daino, 2026-12-15, after playing RAC3 on the engine: now that the engine is common, the movement system with the
presets rac1 already has should live in the engine, so a player picks the style they like in RAC1, RAC2 and RAC3
(Deadlocked later: its controls differ more). Above all the aiming of rac1's Advanced page, the modern one (L2 aims,
R2 fires, over the shoulder) and the lock-strafe one with the triggers, should be offered in RAC2 and RAC3 too.

His words, as requirements:

- RAC3 already has its own control options (Third Person, Lock-Strafe, First Person). Add **Modern** there, right before
  or right after the classic Third Person, so that it is plain to see.
- Modern takes what rac1 built: the aim **over the shoulder or centred** (an option), the **rotation speeds** rac1's menu
  already has, **L2 to aim and R2 to fire** as part of the package, **adaptive triggers and vibration**. In general rac1's
  Advanced controls rows, since there is no dedicated controls menu yet.
- rac1's "RAC 3" movement is partly invented (animations reconstructed back then, not taken from RAC3). Where a game
  has the real behaviour, the real one wins.
- Later: the same options menu in every chapter, each in its own game's menu style, until the single common game. No
  debug or ImGui panels.

## 2. What rac1 has (native/1.0 d7209f8d)

All in `src/game/enhance/advanced.{h,cpp}` (1,872 lines), `vibration.{h,cpp}`, `controls.{h,cpp}`; documented in rac1's
`docs/advanced.md`. Rows of Options > Advanced (a playthrough's settings, kept in `save<N>.pc` and in
`advanced_options.txt`):

| Row (save id) | Values | What it is | Origin |
|---|---|---|---|
| Movement (3) | Original, Strafing, RAC 3 | Strafing: L2 / R2 held strafes, rac1's own movement numbers. RAC 3: UYA's on-foot numbers and rules (run speed by tilt, turn springs, jump take-off and heights, immediate stop, wrench combo timings, strafe flip) on rac1's hero code | numbers and rules read from UYA's code (rac1 docs "How it was built"); the strafe legs (pelvis twist, backpedal) and the facing spring are invented: rac1 has no strafe clips |
| Aiming (2) | Original, Modern, Modern No Zoom | Modern: L2 aims (strafe), R2 fires (remapped to Circle), right stick turns aim yaw and pitch (-0.75 .. 0.55 rad), shoulder view (3 behind, 0.75 right, 1.2 pivot, 8 frames ease, wall test), reticle, shots along the screen centre (80-unit ray) for 13 weapons and the gloves. No Zoom: the same at the follow camera's own distance (rac1 calls it the lock-strafe of RAC3 and Deadlocked) | invented for the port (a modern shooter's aim) |
| Vibration (6) | Off, Low, High | the port's own pulses from game events (hits, shots, explosions, landings), panned by the camera | invented ("an experiment") |
| Adaptive Triggers (9) | Off, On | DualSense trigger effects for L2 aim / R2 fire with Modern, light bar follows health | invented |
| Quick Select / Rings / Buy All Ammo / Skip Cutscenes / Fades | | not controls: stay per game | |

Controls page (`controls.cpp`, the machine's): bindings, Invert Look, Mouse Sensitivity, Mouse Mode (Direct / Stick),
**Aim Sensitivity** (the mouse in the modern aim). The stick's aim speeds are constants today (`AIM_TURN_RATE` 0.045,
`AIM_PITCH_RATE` 0.03 rad a frame at full tilt): the "rotation speeds" become rows (section 4).

New Game's **Original / Modern** sets the rows as a preset (Modern: Aiming Modern, Movement RAC 3, Vibration High,
Adaptive Triggers on a DualSense, and the non-control rows).

Hooks: about 30 calls from ported functions into `advanced.cpp` (the table in rac1 docs/advanced.md "Where it plugs
into R&C1's hero code"): `pad_build` (the remap), the stick speed, velocity heading, turn spring, vertical / horizontal
velocity, run update, jump entry, transitions, `moby_skin_all` (the legs), `gameplay_frame` (aim before / after hero and
camera), and 10 weapon hand updates (shot direction).

Split screen and online (rac1 `local/split-screen`, docs/multiplayer-modes.md 13): the rows are the **host's for the
whole session** (their bytes are game memory, the state transfer carries them); each hero's transient aim state is
swapped per player (`advanced_hero_swap`).

## 3. What the other games have of their own

From a read-only study of the generated / recompiled code of level 1 (2026-12-15; nothing run yet). Addresses are level
1's; every function named exists as a copy in each level. Buttons: L2 1, R2 2, L1 4, R1 8.

### RAC3 (UYA): the game already has most of Modern

- **Controls / Camera page** (title 0x18c8): rows built by code, not a table (list made by 0x49c590, labels by
  0x4950a8, values 0x49cf28 / 0x49cc58, step 0x49c368, pad picture 0x49cda8 with 3 modes x 12 controls, leave 0x49cb48).
  Rows: CAMERA MODE (menu order Third-Person, First-Person, Lock-Strafe; byte **0x1439f4**: 0 third, 1 lock-strafe, 2
  first), Up/Down and Left/Right inversion and **Rotation Speed** (0..100), each **per mode** (0x143964 / 0x143994 /
  0x1439c4 + mode x 0x10; live copies 0x143a10 / 0x143a70 / 0x143ad0 + mode x 0x20), Controller Vibration (0x1439fe +
  player), Quick Select Pause (0x143a06). Every table has three places per row, so a fourth value needs hooks on those
  six functions. Modern is kept in the port's settings, never as 0x1439f4 = 3 (the game indexes 3-entry tables by it).
- **Third person**: L2 or R2 held strafes (the tick 0x4ea708 sets the strafe counter 0x1a6014; 0x4ea628 / 0x4ea5b0 turn
  Ratchet to the camera; the legs twist on their own, 0x4ef060: **real strafe animations**, nothing to invent).
- **Lock-strafe / first person**: 0x50ff18() gives the mode in force (0 when blocked: death, vehicles, camera type 5);
  0x510530(mode) applies it (active mode **0x1a6290**, pitch limits 0x1a61d4 / 0x1a61d8, view offset 0x1a61e0); 0x50ee90
  keeps the **aim object 0x1a6120** each frame (yaw, pitch, direction from the right stick 0x410b08, collision-checked
  position 0x411538) and, with a weapon, holds the strafe and Ratchet's heading on the aim. The lock-strafe has its **own
  camera type 0x20** (accept 0x3ec7c8, init 0x3ec730, update 0x3ec828) copying the aim object; offset x -6 (behind), y 0
  (**y positive is left**: the right shoulder is y negative), its wall test already covering a sideways y. 0x510000 resets
  only x each frame.
- In modes 1 / 2 the game remaps (0x45e3b8, 0x50ee20): R1 fires (0x4faa68 adds it to the fire mask 0x1a5df0), L2 looks
  (holding it goes to first person), R2 crouches, L1 jumps.
- **Weapons** fire along the camera when `state 0x1a71a4 == 0x1d || 0x1a6290 != 0` (repeated in each weapon: Shock Blaster
  0x36a790, N60 0x3a5928, Disc Blade 0x36efc0, Hydra 0x31fb90 and about 15 more); the auto-aim 0x44d930 is off in mode
  1. Open: with a shoulder offset the shot leaves the hand parallel to the view, so up close it misses the screen centre;
  rac1 turns it onto the centre ray's target.
- **Vibration**: the game's motors (0x3f07a0 -> scePadSetActDirect) reach `host_pad.cpp vibration_frame` ->
  `rac::rumble`; `rac::rumble::Output` already has the DualSense's L2 / R2 effects and light bar (RAC3 leaves them off).
- Hooks: two of the points are hooked already (0x3f3660 the camera update, 0x3e7668 the follow turn). New hook points
  change the generator's fingerprint: one regeneration (about 4.5 h on Daino's PC, 1 core) and a rebuild of every level
  (about 4 min each): all new hooks go in one batch.

### RAC2 (GC)

- Camera page (table 0x287d78): inversion 0x1a7ba4 / 0x1a7ba8, **rotation speed** 0x1a7bac (Slow / Medium / Fast); no
  control mode. Our pages go after it through `rc_menu.h` (`menu_set_pages`: 4 pages, all used).
- Strafe: L2 or R2 held (hero tick 0x2b4070, counter 0x18b274); Lock On L2+R2 (0x2c3458); L1 looks (first person).
- A hidden **First Person Mode** (0x1a7908; 0x2cbbe8 tests it, 0x2ca928 is the ancestor of RAC3's aim object: aim
  direction 0x18b300, pitch +-1.48, right stick, strafe held, Ratchet turned with the camera).
- **No lock-strafe and no third-person aim camera**: that part is ours to add (after the ported `camera_update`
  0x2cf340).
- Shots: almost all through one place, the hand's matrix 0x18a550 / direction 0x18a580 written by 0x2b0318 (third
  person) or 0x2cb110 (first person): one write after 0x2b0318 should turn most weapons (to check one by one).
- Hero and weapons are recompiled (`tools/recomp`, replacements in `overrides.txt`); vibration through SDL, engine
  `rac::pad` not linked yet.

### 3.4 The Lock-Strafe Mode itself, for the games without it (`lock.h`)

Daino (2026-12-16), after trying rac1 dev: rac1's "Lock-Strafe" tab was our Modern aim without the shoulder view (L2
held), not the mode of RAC3 and Deadlocked ("Blocco spostamento" in Italian). He wants the real one in the engine,
selectable in rac1 (and RAC2). Read from the games' code (level 1 of each, not run; full numbers in
`rac1-scratch/control-styles/lock-numbers.md` on Daino's PC), and kept in `LockTuning`, one preset per game:

| | RAC3 | Deadlocked |
|---|---|---|
| strafe | always, with any item but the wrench; heading = aim yaw | the same, not with items 1, 0xe, 0xf |
| camera | 6 behind the pivot along the aim, pivot 2.0 over the hero (starts 1.75), height spring 0.0044444 / max 0.5333334 a tick | 6, 2.0; spring 32 u/s2, max 64 u/s |
| jump | the pivot stays put under 3.0 above the ground | under 3.5 |
| walls | sphere 0.4 hero to pivot, ray along the offset (dist + 0.5), allowed = hit - 0.5; in at once, out by 0.0055556 / max 0.3333333 | the same springs |
| pitch (p > 0 down) | -60° .. +70°; first person ±89°, the up limit easing back to 60° by 0.0349066 a tick | ±70°, first person up 70° down 89° |
| stick | x = -rx, y = ry, squared (v·\|v\|); speed × (fov / 1.1100293) × lerp(0.25, 1.25, setting / 64), setting 0..64, default 50; yaw 0.0261799·x a tick (accel 0.00193926·\|x\|), pitch 0.0349066·y (accel 0.00145444·\|y\|); turbo past 0.99: 0.1047198 (accel 0.00581776, ×0.333 with a target, after 9 ticks with one); a smaller wanted speed is taken at once | linear; yaw 0.0523599·x; turbo accel 0.00349066, from the 2nd tick |
| assist | ray along the aim, else the cone 15° (× fov / base), score (c - C) / (1 - C), cost d + d·score, best with a free line of sight; range 30 by default, by weapon; slows yaw ×(1 - 0.5·s), pitch ×(1 - 0.6·s); keeps the reticle on the target while strafing (relative movement capped to 0.1333333: yaw ±0.0261799 × 0.666·s, pitch 0.85·s, faded under 12); a flick past 0.85 toward it stops on it | cone 20°, range 45 by default; multiplayer: cap 0.0666667, factor 0.5, ±0.01309 |
| L2 | held standing still: first person (eye 1.75, crouched 1.0), distance eased to 0; released: back at max(current, 2.0) | the same (eye 1.15 / 0.6) |
| buttons | look L2, crouch R2, jump Cross or L1, fire Circle or R1, select Triangle, wrench Square | look and crouch L2, select Triangle or R2, the rest the same |
| suspended | level camera zones, vehicles, camera type 5, form 5, dead, some states (the game's own state numbers: each game lists its own) | the same idea, its own states |
| defaults | Third Person; inversion flags for the mode: pitch 1, yaw 0 | Lock-Strafe; 0, 0 |

`rac::control::Lock` steps it per player: the game gives whether the mode may run, the item, the look, the stick, the
assist's target measures (its own cos and ray tests), the wall test's distance and the height above the ground; it
gets the aim's yaw / pitch, the camera distance and pivot height, strafe and first person. `lock_remap` puts the
layout's buttons on the game's own bits (rac1: look L1, crouch R1, jump Cross, fire Circle, select Triangle). The
settings: `lock_layout` (RAC3 or Deadlocked buttons), `lock_speed` (0..64), `lock_invert_yaw` / `lock_invert_pitch`
(on top of the game's flags), `aim_assist`. Not in yet: the flick, Deadlocked's multiplayer assist numbers, which flag
value the original menus call "Normal" (check on screen).

## 4. The model: one style, three layers

### 4.1 The style (what the player picks)

Per local player (1..4, as the pad Chooser):

| Setting | Values | Notes |
|---|---|---|
| **Style** | Original, Modern | the visible choice. Original = the game's own scheme (in RAC3: its own Third Person / Lock-Strafe / First Person stay as they are) |
| Aim View | Shoulder, Centred | Modern only. Centred = rac1's "Modern, No Zoom" |
| Aim Distance / Side Offset | 2.5 .. 6 / 0 .. 1.2 | Modern, Shoulder: the view behind and to the right of the pivot |
| Aim Height | -0.5 .. +1.5 (0 = the game's own) | Modern, both views: added to the game's height while aiming (rac1 / RAC3 shoulder 1.3, RAC3 centred 1.6). Anya's ask on rac3 PR #7 (2026-12-17): lower or higher for flanking |
| Modern Gadgets | Off, On | Modern, a game with gadgets of its own (`GameRows::gadgets`): the gadgets aimed with the Modern aim. RAC2's Tractor Beam keeps the view level and the right stick up / down pushes and pulls what it holds. Anya's ask on rac2 #45 (2026-12-18, Daino: a new option); stored as `gadget_modern` |
| Aim Speed (horizontal) | 25 % .. 200 % | of rac1's 0.045 rad a frame at full tilt |
| Aim Speed (vertical) | 25 % .. 200 % | of rac1's 0.03 |
| Aim Sensitivity (mouse) | as rac1's Controls row | the mouse's Direct aim |
| Invert Aim | follows the game's own camera inversion | no new row |
| Trigger Fire | On, Off | Modern: R2 fires (as well as the game's fire button); Off keeps R2 the game's |
| Movement | Original, Responsive | rac1 only for now: its "RAC 3" row. Not offered where the game already moves that way (RAC3) |
| Vibration | Off, Low, High | the engine's event pulses; in a game with its own vibration (RAC2, RAC3) Off / On = the game's, Low / High the engine's added events |
| Adaptive Triggers | Off, On | DualSense only (shown only then) |

Speedruns: tricks that lean on the camera (its proxy, its collision, where it stands) can behave differently with Modern,
whose view and its wall test are ours. The **Original** style does not touch the camera at all: runs that need the
original behaviour keep Original (Third Person).

Presets: **Original** (everything the original's) and **Modern** (Modern, Shoulder, speeds 100 %, Trigger Fire on,
Responsive where offered, Vibration High, Adaptive Triggers on a DualSense). rac1's New Game Original / Modern becomes
this preset.

### 4.2 Layer 1, the engine: `src/rac/control/` (target `rac::control`)

Game-neutral host code, no EE memory, unit-tested (tests/control), like `rac::pad`:

- `style.h`: the settings above, presets, per-player storage, text save / load (`player 1 style modern view shoulder ...`,
  written beside `controls.txt` / `pads.txt`), a revision counter for writing. rac1's `save<N>.pc` ids 2 / 3 / 6 / 9 map
  to it both ways (old saves load).
- `aim.h`: the aim's state machine per player: L2 held -> aiming; yaw / pitch integrated from the right stick (rates,
  limits, inversion), the mouse's angles added, the release easing (rac1's 60 frames), the shoulder weight eased (8
  frames). Returns the view to draw and the aim ray; asks the game for a wall test and a ray test through callbacks.
- `remap.h`: the trigger mapping on a PS2 pad word (L2 kept as the aim and hidden from the game where needed, R2 given as
  the game's fire button), only in gameplay, with rac1's rules (not on the hoverboard, quick-select rings take L/R).
- `quick_tap.h`: Tap Triangle (rac1's option): a short press of the quick select's button takes the item used before
  (among the last 2 or 3), a hold opens the quick select. `QuickTap` keeps the last items and tells the press from the hold
  (9 ticks of 1/60 s), for a game that can wait before it opens the wheel (rac1). `RingTap` is for a game that opens it on
  the press (RAC2, RAC3): the button and the ring stay the game's, and a ring that opened and closed on a short press with
  nothing chosen is the tap. So a press that belongs to a vendor or a scene is never one, and the ring shows for those
  few frames.
- `shot.h`: a shot's direction from a point toward the aim target, turning a direction or a frame onto it (rac1's
  `aim_shot`, `aim_frame_hand`, `aim_angles`).
- `feel.h`: the event pulses and the DualSense trigger / light bar choices of rac1's `vibration.cpp` (the device side is
  already `rac::pad::rumble` / `dualsense`).
- `menu.h`: the rows (ids, value lists, texts in the six languages, which rows a game shows), so every game shows the
  same rows in the same order; each game draws them with its own menu code.

### 4.3 Layer 2, each game's adapter (in the game's repo)

What only the game knows, given to layer 1 each frame or through callbacks: gameplay or not, the hero's position,
heading and state (strafe-able or not: ground, jump, not magnetic, not on a vehicle), the camera's rows, a collision ray,
the reticle drawn with the game's own effect, the weapon hooks, its fire button. Per player in split screen.

### 4.4 Layer 3, the game's hooks

The calls from the game's code into its adapter: rac1's ~30 existing ones; RAC3's and RAC2's new hook points
(section 5).

## 5. Per game

### rac1 (first, no behaviour change)

`advanced.cpp`'s generic parts move to `rac::control` (aim state, remap, shot math, settings text, pulses); the hooks and
the EE-memory parts stay. Gate: with everything off the RAM hashes are the original's; with Modern the measured numbers of
rac1 docs/advanced.md ("What the RAC 3 movement measured") and the aim's runs unchanged.

### RAC3 (the first new one)

- **The behaviour, the game's own**: Modern = the game's **lock-strafe while L2 is held** (with a weapon), third person
  otherwise. The aim object, its pitch, its collision-checked camera type 0x20, the strafe with the real animations and
  the weapons along the camera are all the game's. Ours: the trigger mapping (L2 aims and is not given to the game as its
  first-person look; R2 fires, given as the game's R1 fire), the view offset (y negative for Shoulder, 0 for Centred, a
  shorter distance than 6 for Shoulder), the shot turned onto the centre ray's target (as rac1), the rotation speeds
  (the game's own per-mode Rotation Speed row: Modern uses the lock-strafe's), and vibration / adaptive triggers in
  `vibration_frame`.
- **The menu**: CAMERA MODE gets a fourth value **Modern**, right after Third-Person (Third-Person, Modern,
  First-Person, Lock-Strafe), the pad picture showing Modern's buttons; Modern's own rows (Aim View, Trigger Fire,
  Adaptive Triggers) on our Controls page in RAC3's menu style.
- **Order**: R1, a prototype without regeneration, from `enhance::controls_game_frame` (between game frames): while L2
  is held with a weapon, 0x1439f4 = 1 and 0x510530(1), offset y set; on release 0 again; R2 -> R1 and L2 held back in
  `host_pad.cpp`. Risks: 0x1439f4 is a saved setting (a save while aiming must not keep 1: written back before the save),
  the camera switch 0 <-> 0x20 may have its own blend, the distance stays 6. R2, the full version, one regeneration with
  all the hooks (0x50ee90, 0x50ff18, 0x510000, 0x45e3b8, 0x50ee20 and the page's six functions).

### RAC2

After RAC3. Its strafe (L2 / R2) is the game's; the aim state built on 0x2b4070 + 0x2ca928 (its first-person aim object)
+ 0x2b0318 (the hand's direction), the shoulder / centred view after `camera_update`; a row on PC Controls (its four pages
are used). More work than RAC3: no aim camera of its own.

### Deadlocked

Later. Its lock-strafe is already "Modern, Centred" in spirit; the adapter maps its own rows.

## 6. Per player, split screen and online

- Each local player has their own style (as their own pad).
- The style changes the simulation (the strafe, the shots' direction), so in a synced session every machine must know
  every player's style: it travels with the player in the lobby, as rac1's host settings do today (multiplayer-modes.md
  13.2), but per player. Until that lands rac1 keeps "the host's for all".
- Profiles and saves (Daino, 2026-12-15): the style belongs to the player's profile and is also written in the save
  for each profile in it; loading a co-op save restores the styles of the profiles present, a missing one is skipped
  ([options-menu.md](options-menu.md) section 3). rac1 keeps reading its `save<N>.pc` ids, as player 1's. The rest of
  the per-player save format follows the save compatibility design Daino approved (2026-12-13).

## 7. Steps

| step | where | what | proof |
|---|---|---|---|
| S0 | engine | this page | review |
| S1 | engine | `rac::control`: style.h (settings, presets, text, profiles and a save's block, rac1's bytes), aim.h (the aim's state, rac1's numbers), remap.h, shot.h, feel.h (DualSense triggers), menu.h (rows and words in 5 languages): **done 2026-12-16** | tests/control |
| S1b | engine | `lock.h`: the Lock-Strafe Mode of RAC3 / Deadlocked (3.4), its settings | tests/control |
| S2 | rac1 | advanced.cpp on `rac::control`; the Style tabs Modern / Third Person / Lock-Strafe (the real one, S1b) | rac1 gate, all off and Modern; targeted runs of the lock |
| S3a | rac3 | prototype R1: Modern on the game's lock-strafe while L2 is held, no regeneration | targeted runs on level 1 |
| S3b | rac3 | R2: the menu value and the hooks, one regeneration | port checks, level 1 + one other level |
| S4 | rac3 | vibration events and adaptive triggers | runs |
| S5 | rac2 | the same | its gate |
| S6 | all | the same rows in each game's options | menus in each style |
| S7 | Deadlocked | the adapter | later |

The menu structure that holds these rows (a Controls section with the style tabs): [options-menu.md](options-menu.md).

## 8. Open questions

1. RAC3's Modern right **after** Third-Person (proposed: Third-Person, Modern, First-Person, Lock-Strafe) or right before it?
2. Should Modern in RAC3 also offer rac1's "Responsive" movement? Proposed no: RAC3 already moves that way.
3. rac1's invented strafe legs: keep them in rac1 (it has no strafe clips) and use the real clips in RAC2 / RAC3.
