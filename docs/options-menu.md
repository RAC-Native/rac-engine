# The options menu: one structure for every game

Status: plan (2026-12-15). Owners: rac1's menu layout and look (Options, Controls, Style pages, HUD, Quick Select) are
Codex's (Daino, 2026-12-15; rac1 branch `codex/menu-b` from native/1.0); the control-style logic (`rac::control`,
the rows' meaning and storage) is the control-styles thread's. 2026-12-16: Daino gave the RAC3 / RAC2 menu layout (M3, M4)
to Codex too; the control-styles thread keeps `rac::control`, the rows' words (menu.h), RAC3's control_style.cpp and the
hooks. On 2026-12-16 rac1's menus on `dev` came back to the control-styles thread (Codex idle, its work merged). Companion of [control-styles.md](control-styles.md) and [pad-choose.md](pad-choose.md).

## 1. Why

Daino, 2026-12-15: rac1 keeps gaining options scattered here and there (most in Advanced), which is not nice. Not only a
restyle: a better structure, rac1 first, then every game. A real **Controls** section holding everything about controls:
the controller choice, then the style presets as tabs (Modern, Third Person, Lock-Strafe, First Person), the same in every
game, vibration, adaptive triggers. Display and Graphics stay. Real icons later (low priority). Always in each game's own
menu style, never debug or ImGui panels.

## 2. rac1 today (native/1.0)

Options (pause and main menu): the game's own Camera page, then ours before Quit Game: Display, Graphics, Controls,
Advanced, Language, Sound rows, and in the main menu Bug Fixes and Updates. Controls holds only the bindings and the
mouse; the control style (Aiming, Movement), Vibration and Adaptive Triggers are in Advanced beside Quick Select, Buy All
Ammo, Skip Cutscenes and Fades.

## 3. The structure (every game, same order)

```
Options
  Controls            everything about playing with your hands
    Controller        which pad (rac::pad::Chooser: Auto / a pad / None, "press a button"), per player
    Style             tabs: Modern | Third Person | Lock-Strafe | First Person   (the game's own ones it has)
                      the chosen tab's rows below it: Aim View (Shoulder / Centred), Aim Speed H / V, Invert,
                      Trigger Fire, Movement (rac1: Original / Responsive)
                      Modern Gadgets (RAC2: the Tractor Beam on the Modern aim)
    Buttons           the bindings (Gamepad / Keyboard and Mouse), Reset
    Mouse             Mouse Look, Mode (Direct / Stick), Sensitivity, Aim Sensitivity
    Feedback          Vibration (Off / Low / High), Adaptive Triggers (DualSense only), light bar
  Camera              the game's own camera page (rac1's; RAC3's Controls / Camera keeps only camera rows)
  Display             as now
  Graphics            as now
  Sound               as now
  Language            as now
  Gameplay            what is left of Advanced: Quick Select pause and rings, Buy All Ammo, Skip Cutscenes, Fades
  Game Version        main menu: 1.02 Fixes, 1.02 Gameplay, Bug Fixes, Cut Content, Corrected Texts
  Updates             main menu
```

- **Style tabs**: L1 / R1 (or left / right on the tab row) switch the tab; the tab shown is the style in use. A game shows
  only the styles it has: rac1 Modern, Third Person (the original), Lock-Strafe (rac1's "Modern, No Zoom"); RAC3 all four
  (its own three plus Modern); RAC2 Modern, Third Person (First Person once its hidden mode is checked). The rows under
  the tab are that style's: its speeds and inversion (RAC3 already keeps them per mode).
- **Presets**: New Game's Original / Modern (rac1) picks the tab and its rows; nothing else changes.
- **Split screen**: players 2..4 open only Controls in their pause menu (Daino 2026-12-12: P2-4 only controls and
  non-graphic tweaks); each player has their own Controller, Style, Buttons and Feedback.
- **Saves and profiles** (Daino, 2026-12-15): the style (and the rest of Controls) belongs to the **player's profile**
  and is **also stored in the save** for the profiles playing it. Single player: the profile's settings, written with the
  save. Co-op (local or online): a save records each profile that played (say Daino and his guest Pippo) with its
  settings; loading it gives each profile present its own settings back, and a profile that is not there this time is
  simply not loaded (no one else takes its settings). rac1's `save<N>.pc` ids stay readable (Aiming 2, Movement 3,
  Vibration 6, Triggers 9): an old save's rows become player 1's profile settings.

## 4. Where it lives

- Engine (`rac::control`'s `menu.h`): the list of sections and rows, their ids, values and texts in the six languages,
  which a game shows, and the values' storage. One list: every game the same order and words.
- Each game: draws the list with its own menu code (rac1: copies of the Camera page and its settings widget; RAC3: its
  GUI pages; RAC2: `rc_menu.h` pages; Deadlocked: its own) and hooks the actions.
- A section with sub-pages needs each game's menu to open a page from a page (rac1's Options already lists pages; a
  Controls list page with five entries is the same mechanism one level down).

## 5. Steps

| step | what |
|---|---|
| M1 | rac1 (Codex, codex/menu-b): Controls becomes a section page (Controller, Style, Buttons, Mouse, Feedback); Style takes Aiming and Movement, Feedback takes Vibration and Adaptive Triggers; Advanced renamed Gameplay with the rest. Save ids and preferences keys unchanged |
| M2 | rac1 (Codex): the Style tabs, fed by `rac::control`'s rows |
| M3 | RAC3 (Codex): the same Controls section in its GUI pages; its Controls / Camera page's mode row becomes the Style tabs |
| M4 | RAC2, then Deadlocked (Codex) |
| M5 | icons |

The Controller row is the pad thread's (rac1 #203 put it in Controls > Controller): M1 keeps it where it is, as the first
entry.

## 6. Display and Graphics: the settings and their file (module `settings`)

Status: built 2026-12-24 (`src/rac/settings/graphics.h`, tests/settings; opt-in). Deadlocked is the first game to take it; RAC1,
RAC2 and RAC3 keep their own readers until each moves. It holds values only: which rows there are, what they can be, their
defaults, and the preferences file. The rows' words and their drawing stay the games' for now.

The keys and values are those of RAC1's `graphics_options.txt`, which RAC3 shares, one `key value` a line:

| key | values | default |
|---|---|---|
| `display` | 0 window, 1 fullscreen | 0 |
| `monitor` | the monitor's name, empty the primary | empty |
| `window` | width height, 320x240 .. 16384x16384 | 960 720 |
| `vsync` | 0, 1 | 1 |
| `fps_cap` | 30, 60, 120, 144, 240, 0 unlimited | 60 |
| `focus_pause` | 0, 1 | 0 |
| `render_scale` | percent of the picture's pixels on the window, 50 .. 200 by 25; 0 the PS2's own 448 lines ("The resolution", below) | 100 |
| `aspect` | 0 the game's own 4:3, 1 16:9, 2 the window's shape, 3 21:9 | 0 |
| `fit` | 0 black bars, 1 stretched | 0 |
| `hud` | 0 the original's box, 1 16:9, 2 21:9, 3 32:9, 4 the picture's width | 0 |
| `fov` | percent, 75 .. 150 | 100 |
| `lod` | 0 Original .. 4 Maximum | 0 |
| `texture_detail` | 0 full, 1 the PS2's | 0 |
| `graphics` | 0 Original, 1 Enhanced | 0 |
| `ambient_occlusion` | 0 Off .. 10 (`kAoNames`) | 0 |
| `ao_intensity` | percent, 25 .. 125 | 75 |

- **What is in it**: the rows at least three games have. The others (RAC1's grass, the shadows, the languages) stay each game's,
  in the same file: `Preferences::own` holds every line the engine does not know, in its order, and writes it back. So a row
  a newer build wrote is not lost either.
- **A game's part** (`Game`): its defaults, its rows, the shapes it has, and `old_line`, which reads
  the lines of its older files whose words or numbers differ. The engine knows no game's old spelling.
- **A bad file** never stops a game: a number out of its list moves to the nearest, a line that makes no sense leaves the default.
  The file is written whole through a temporary one; its comments are not kept, but for the game's first line.

What each game's move takes (tests/settings reads a file of each):

| game | its file today | `old_line` |
|---|---|---|
| Deadlocked | `graphics.txt`, key value, words | `display window\|fullscreen`, `widescreen off\|auto\|16:9\|21:9` (now `aspect`); `render_scale 0 .. 4`, times the PS2's picture (0 as the window needs) |
| RAC1, RAC3 | `graphics_options.txt`, the format above | none for these rows; `lighting` without `graphics` (before the switch) is theirs to read. RAC3 keeps `focus_pause` in `advanced_options.txt` |
| RAC2 | `settings.ini`, `key=value` (read too) | `fullscreen`, `screen`, and four rows with its own numbers: `fps_cap` and `hud` by their place in its lists, `lod` in percent, `ambient_occlusion` in its own order |

### The resolution

Asked for by Daino on 2026-12-26: it works the same way in every game, with the same rows, values and words. In the Display page, in this
order:

| row | what it says | values |
|---|---|---|
| Display Mode, Monitor | a window or the whole screen, and which | |
| Window Size | the resolution in a window; the whole screen has the monitor's own | `kSizes`, 640 x 480 .. 3840 x 2160 |
| Aspect Ratio | the picture's shape | 4:3 Original, 16:9, Fill Screen (21:9 where a game has it) |
| Fit to Screen | how a picture of another shape fills the window | Black Bars, Stretch |
| Render Resolution | how many pixels the 3D is drawn with: a multiplier of the picture's on the window | Original, x0.50 .. x2.00 by 0.25 (`kRenderScales`); x1.00 at first |

- **The first window** (`first_window`), while the player's file has no size: 85 % of the monitor's usable height, in the shape of the picture the
  game starts with: 4:3 in RAC1, RAC3 and Deadlocked, the monitor's own in RAC2, whose Aspect Ratio starts at Fill Screen. A 4:3 window is
  1224 x 918 on a 1080-line monitor. A size the player has stays.
- The row's value shows the pixels it gives: `x1.50 (2160x1620)`, `Original (597x448)` (`render_scale_text`). They are the ones of the picture's box
  (`picture_size`), without the black bars. *Original* is the PS2's 448 lines.
- A game whose 3D can be drawn at any size takes `render_share` (RAC1, RAC2, RAC3).
- **Whole multiples.** The GS replica without the MRP draws 1, 2, 3 .. times the PS2's picture and nothing between: its copies between targets
  and its reads of a target as a texture go pixel by pixel. Deadlocked is drawn by it, so there the multiplier picks the multiple (`original_times`), the picture is
  then scaled to the window, and the row shows the pixels really drawn. Values that would draw the same are stepped over
  (`next_render_scale`), so each step is seen: on a small window, or a very tall one, the row has fewer of them. A finer step needs
  the 3D in a target of its own size, as the MRP has it for RAC2 (`set_output_size`, `set_render_scale`): for Deadlocked, its native
  scenes drawn into a target that is not the GS frame's.
