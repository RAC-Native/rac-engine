# The game chat

The players of a session beside the game, each a tile with their screen in it, as the consoles' own chats have them. It is one thing
for all games: `rac/ui/game_chat.h` (`rac::ui::mp::GameChat`) decides, each game draws it in its own style. RAC1 is the first.

It has no drawing, no text, no input device and no network of its own. It works a `net::ScreenShare` ([screen-share.md](screen-share.md)),
and leaves the written chat to `ChatPane` ([mp-ui.md](mp-ui.md)). Nothing of it reaches a simulation, and the game's picture is always
drawn as large as ever: it is made smaller once finished.

## What the player has

- **Beside** (the default): while a screen is watched, or a menu is open, a strip at the right, the bottom or the left has a tile per
  player, and the game's picture gets smaller and keeps its shape.
- **Over**: the game stays as large. The screens watched are windows over it, moved and sized one by one.
- **Hidden**: nothing but the game. The tiles come with the menu.
- **Large**: one player's screen takes the game's place and the game goes in this player's own tile, still played.
- How good they share and how good they watch, for all and for one player ([screen-share.md](screen-share.md), "Quality").
- Whoever shares is said once. Their screen opens by itself only if the player chose so (`watch_all`, off by default: in an open room it
  could be anybody's). A screen the player closed stays closed until it is shared anew.

Sharing itself is never remembered: each session starts with nothing shared.

## For a game

One `GameChat` for each window, used on the thread that holds the session's lock when it calls `update()`.

| When | Call |
|---|---|
| start | `set_settings(line)`: one line of the game's settings file; `windows().set_layout(..)` |
| each frame | `update(people, share, now)`: `share` null without a session. What the player chose since the last one is done here |
| | `lay(width, height, window_rows, aspect, feed)`: the canvas the game draws on, the window's height in pixels, the game's shape |
| | `take_news(name)`: a player has begun to share. `settings_changed()`: write `settings()` |
| a multiplayer page of the game's | `accompany(true)` while it is open: the tiles stay beside it |
| a written line | `say(member, text, now)`: on its author's tile for six seconds |
| the menu | `open(true)`, `move(dx, dy)`, `press(step)`; from a mouse `focus(item)`, `act(item)` |

`press()` and `act()` give back what is the game's to do: `kText` (open the written chat's editor), `kPlace` (move that window with the pad;
close the menu meanwhile, its tiles would hide it) and `kRemove` (ask, then send the player away).

`bar()` lists this player's own choices and `choices(member)` a tile's, in the order `move()` goes through them. A menu may show them
any way it likes, and call `act()` for each. An item is only listed while it can be used.

`view()` is all there is to draw, on the canvas given to `lay()`:

- `game`: the game's picture. When it is not the whole canvas, `rac/screen/place_vk.h` or `place_gl.h` puts it there, after the
  picture for the others was taken and before anything is drawn over it.
- `page`: the room for the menus, all that the strip leaves whatever its shape. Beside a column on a 16:9 screen a 4:3 menu keeps its size.
- `strip`, and `shown` (0 to 1) while it slides in or out; `over`: it is drawn over the game.
- `tiles`: `box`, and `picture` inside it for the screen, with who they are, what they share and how, their last words. A `box` with no
  width is not shown. `game`: the game's picture is in this one. `watched` without a picture in the feed: it is on its way.
- `windows`: the screens watched are in `windows()` now, the last one on top; `false` while a menu is open, when they are in the strip.
- `focus`: what the menu is on.

A game that draws on another thread gives it a copy of `view()` with each frame. The mouse of the game's own menus must be mapped
through `page` or `game`, wherever they are drawn.
