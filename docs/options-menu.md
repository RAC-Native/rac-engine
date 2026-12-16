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
