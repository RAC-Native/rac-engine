# The mouse in the games' menus (`rac::ui`)

2026-12-16. Asked by Daino: the main menus of the games (and the others: pause, options, vendor) could not be used with the
mouse, and the pointer disappeared. Is a shared structure worth it, with each game bringing its own parts? Yes: what differs
between the games is only where their items are and how their selection is kept; the pointer, the window, the clicks and the
cursor are the same work four times.

## 1. Who does what

| The engine (`src/rac/ui`) | Each game |
|---|---|
| The pointer's samples, taken on the host's thread and read on the game's (`pointer.h`) | Its window library's few calls: position, buttons, wheel, focus |
| The window's mapping to the menu's canvas: HiDPI, bars, a 4:3 menu in a wide window (`Mapping`) | Where its frame is in the window |
| The items under the pointer and what it does to them: choose, confirm, back, scroll, drag (`menu.h`) | Registers each item's box where it draws it; turns the answer into its own selection and pad presses |
| When the pointer sleeps and wakes, when the cursor shows | When a menu is open |
| A page of grids (`sections.h`): each cell's box, the neighbour in a direction with the holes skipped, the way in from another grid | Its lists, which cells can be chosen, and which grid lies beside which |
| The cursor's picture, drawn in colours (`cursor.h`) | Its colours |

Nothing in `rac::ui` knows a window library, a renderer or a game address: rac1 and rac3 use GLFW, rac2 SDL3.

**Items are registered by the drawing code**, every frame, beside the call that draws them. A table of boxes kept by hand
would have to follow every language's text, every list's scroll, PAL's taller frame and the widescreen; the drawing already
knows. An item is `{owner, index, box, action}`: the owner and index are the game's own names (its widget, its row).

**The answer goes in as the pad's.** The game sets its selection to the item and presses its own confirm button for a frame.
Its menu code then runs as it always did: a greyed entry refuses, a page flies in, the sounds play. No menu logic is written
twice, and a menu never seen by this code can at worst ignore the mouse.

## 2. The rules

- Hover chooses, the left button confirms, the right one goes back, the wheel is one step along the list. A slider follows
  the mouse while it is held.
- A click is a press and a release on the same item. So a click that opens something never leaves a held button behind it (a
  rebinding that waits for a button, the game resumed with its fire on the left button).
- Hover chooses only when the mouse moves. A pointer resting on an item never takes back what the pad or the wheel chose.
- The pointer sleeps until the mouse moves 3 units or is clicked, and again at the first press of a key or a pad. Asleep it
  does nothing and is not shown.
- Clicking an item of another list moves the game's focus first; the confirm waits for it (12 frames at most).

## 3. The capture, and why the pointer vanished

In play the mouse turns the camera, so the window captures it: `GLFW_CURSOR_DISABLED` or SDL's relative mode. The games
captured it at the first click anywhere, menus included, and let it go only when the window lost the focus. The rule is the
same code on every system, so this was not Linux's alone.

What the systems do (GLFW 3.4's source read for Wayland; X11 and Windows from its documented behaviour, not measured here):

| | Free | Captured |
|---|---|---|
| X11 | the server moves and draws the cursor | a grab, the cursor hidden and warped to the middle (raw motion with XInput 2) |
| Wayland | the compositor does | the pointer locked by the compositor (`pointer-constraints`), motion by `relative-pointer`; a client can neither warp nor read the cursor outside |
| Windows | the system does | `ClipCursor`, hidden, raw input |

The one thing that works alike on all of them is the simplest: **do not capture in a menu.** A cursor of our own drawn by
moving it with relative motion would need the capture, its own speed and acceleration (never the desktop's), and would trap
the player's mouse in a pause menu, where they are likely to want the desktop.

The renderer does not matter to the capture at all. It would matter to a cursor drawn in the frame: that is one to three frames
late (more with V-Sync, frame generation or a slow PC), which is what makes a pointer feel heavy. So:

## 4. The cursor

The window library's custom cursor (`glfwCreateCursor`, `SDL_CreateColorCursor`) with our picture: the system moves and draws
it, with no lag, over OpenGL, Vulkan, Direct3D 12 and Metal alike. `cursor_image` draws a big arrow with a dark outline in two
colour sets a game gives (nothing under it, an item under it); `cursor_size` takes about a sixteenth of the window, between 32
and 64: past 64 some drivers leave the hardware cursor. If the library refuses the picture the system's arrow stays, and
everything still works.

Over the menu: shown while awake, hidden while asleep. On leaving the menu the mouse goes back to the game (captured) if the
game had it before or if it was clicked in the menu; otherwise the first click in the window takes it, as before.

## 5. What a game writes

1. Once a host frame: is a menu open? `set_active`, `set_mapping`, `sample`; the wheel's callback to `wheel`; a key or pad newly
   pressed to `other_input`; the cursor's look from `cursor_shown` and the menu's `over_item`.
2. While a menu is open, the mouse's clicks and wheel are kept from the bindings, except during a rebinding.
3. At the start of the menu's drawing `Menu::clear`, then `add` beside each item drawn.
4. Before the menu's update: `take`, `Menu::step`, and the answer applied.

rac1's is `src/game/enhance/menu_pointer.cpp` (its docs/menu-mouse.md).

5. The option **Mouse in Menus** (On by default; asked by a tester, 2026-12-21): `set_enabled` with the player's choice once a host
   frame, before `set_active`, and everything above decided by `Pointer::active()`, not by the menu being open. Off, the menus
   are the pad's and the keyboard's, no pointer shows, and the capture and the mouse's bindings do as they did before this
   module. A game with `rac::input` keeps it in `Bindings::menu_mouse` (`menu_mouse` in controls.txt).

## 6. The other games

- **RAC1**: the first one.
- **RAC2**: its menus still run as recompiled code, so there is no drawing code of ours to register from yet: the bridge has to
  read the widgets' boxes from the game's memory, or wait for their ports. To be looked at first. Host on SDL3:
  `SDL_GetMouseState`, `SDL_SetWindowRelativeMouseMode`, `SDL_CreateColorCursor`. Its own pages (controls, graphics) are host
  code and can register at once.
- **RAC3, Deadlocked**: recompiled menu code too. RAC3's lists are read from its GUI's list widget (its first row shown, its
  cursor, its cells); its options are being restyled, so the hooks go in after that work. Deadlocked after it: the same family.
- Split screen and net play keep their own pages, already for the mouse in RAC1.

Tests: `tests/ui` (no window, no device).
