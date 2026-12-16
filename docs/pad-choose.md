# Choosing the gamepad (`rac::pad::Chooser`)

Status: engine module built and tested (tests/pad, 2026-12-15); games hooked up one by one (section 5).

## 1. Why

Daino, 2026-12-15: with two pads connected (an Xbox pad left on by mistake beside his DualSense) the game took only the
Xbox pad, and the settings only switched between keyboard and gamepad. With more players it was hard to tell which pad
was whose. Every game had its own rule and none let the player choose:

| game | before |
|---|---|
| rac1 | every mapped pad merged, a pad counting once it moved (issue #98); split screen (local/split-screen): G3b's Controllers page |
| rac2 | every pad opened, the last used leading |
| rac3 | the first gamepad GLFW lists, the others ignored (Daino's case) |
| Deadlocked | the first gamepad added |

So the choice is the engine's, one rule for all four, and each game shows it in its own menus, in the original's style.

## 2. The rules

Each local player (1..4) has a **choice**, kept between runs:

- **Auto** (the default). Player 1: every pad nobody else has, merged; with more than one, a pad counts only once it has
  moved from its first reading (#98: a pedal or a drifting stick does not hold an input for ever); the last pressed leads
  (vibration, button labels). Players 2..n: the next free pad in connection order, kept while connected; unplugged, the
  player waits for a pad connected after that (the pads present then are player 1's), so the same pad plugged in again
  comes back to it.
- **A pad**, by GUID and its place among the pads with that GUID (two DualSenses share a GUID: the first connected is
  0). A pad keeps its place while connected and one plugged in again takes the first place free: unplugging the first
  of two does not make the second "the first", so two players' choices do not swap. Only that pad drives the player. Away: player 1 falls back to Auto (never left without a pad), others wait; it is
  taken again when it comes back, whatever slot or id the system gives it.
- **None**: no gamepad for that player (keyboard only, or a player the game drives otherwise).

**Press a button to choose** (`listen`): the next pad pressed becomes the player's. A player that had it gets the
listener's old choice (a swap). The choosing press is muted until let go, so it does not reach the game.

A pad chosen by one player is nobody else's.

## 3. The API (src/rac/pad/choose.h)

The game reads its pads with its own library (GLFW in rac1 / rac3, SDL3 in rac2 / Deadlocked) and gives them every frame
as `Present` (handle, GUID, name, 15 buttons and 6 axes in GLFW's gamepad layout). Then:

- `pads(player)`: the handles that player reads this frame (merge them); `lead(player)`: the one for vibration and labels;
- `choice` / `set_choice` / `step(player, dir)`: the menu row (Auto, each pad present, the chosen one when away, None);
- `label(choice)`: the pad's short name ("DualSense", "Xbox 2"), at most 14 letters; Auto and None are the game's words;
- `listen(player)` / `listen_result()`: press a button to choose;
- `list()`: the pads present, with the player who has each;
- `save()` / `load()` / `revision()`: the choices as text lines (`player 1 pad <guid> <nth> <name>`, `player 2 auto`);
  the game writes them where it keeps its controls when `revision()` moved.

No OS call and no global: one `Chooser` per game, one thread.

## 4. Tests

`cmake -S tests/pad -B build/pad && cmake --build build/pad && ctest --test-dir build/pad`: Daino's case (idle Xbox pad
plus DualSense), the choice by GUID across reconnection in another slot, two pads of one model, split screen dealing,
listen with its mute and swap, a stick resting off centre, the saved text; two pads of one model unplugged and plugged
in again in a split screen, chosen and Auto (found in the Windows test of rac1 PR #204, 2026-12-16: the pads swapped
players).

## 5. Games

Each game includes `<rac/pad/choose.h>` under `__has_include`: with an engine pin that lacks it the game keeps its old rule,
so a game branch builds before or after its pin moves. The row is live once the pin has this module.

| game | branch | what |
|---|---|---|
| rac1 | claude/project-thread-lmveeo (from native/1.0) | Options > Controls > **Controller** (after Device): left / right Auto or a pad, Cross "Press a button"; `pads.txt` beside controls.txt; texts in the page's four tables |
| rac2 | claude/project-thread-lmveeo (from native/1.0) | Options > PC Controls > **Controller**, the same; takes the module `pad` |
| rac3 | claude/project-thread-lmveeo (from main) | Pause > Options > Controls > **Controller**, the same; five languages |
| Deadlocked | claude/project-thread-lmveeo (from native/engine) | no options page yet: every pad opened, Auto (the one pressed last), `DL_PAD=<name part>`; takes the module `pad` |

Next: rac1's split screen (local/split-screen, docs/multiplayer-menus.md G3b's Controllers page) onto the chooser's
players 2..4 (`set_players`, `listen`, swaps), so a pad chosen for player 1 in Controls and the split screen's assignment
are one thing.
