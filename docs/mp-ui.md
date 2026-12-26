# Multiplayer menus

The view models in [rac/ui/mp.h](../src/rac/ui/mp.h) belong to the optional `rac::net` build.
They use `rac::ui::mp` to keep page selection, scrollback and input separate from the network state.
A game using only the pointer and menu module still needs no network library.

Keep an instance per local menu. Feed it snapshots on the UI thread. Run
[GameLobby](net-game.md) and each session on their normal thread. A draw must never advance a
session, modify game memory, or consume simulation input on another machine.

## Finding and joining a game

* Use `Browser::tab` or `cycle` for Online, LAN and Recent. On the Online tab call
  `GameLobby::look()` while the page is visible. The directory owns refresh timing.
  Pass the returned `DirectoryView`, a copy of the LAN list and the player's saved destinations
  to `refresh`. The game decodes each LAN announcement into a name and a tag. Supply most
  recent destinations first.
* Each tab has its own cursor. Refresh tracks a destination even when a row moves. Read
  `top()` and `index()` after changing the visible count or the filter. Repeated destinations
  appear once per tab. A matching LAN tag adds a ping to an online entry. It never replaces
  the directory identity or the route used to join. A tag is only a display hint.
* Columns are name, mode, map, player count and ping. Filter on mode or available games,
  then sort by an optional column. Available games come first. Use `Block` for each disabled
  row's reason. `State` distinguishes loading, empty, offline and failed lists. Provide Retry
  and Change server on failure. Draw only the selected game's details when space is tight.
* On confirmation, read `current()` again, check the block and copy the route and target.
  Listed games go through `GameLobby::join_listed(id)`, other destinations through the
  existing code or address path. The game handles passwords, confirmation and failures.
  Never join by index after a refresh.

## Host setup, lobby and pause

The game owns mode, visibility, room name, capacity and host pause settings. Follow the
[online flow](online-ui.md) for New Game and Load Game. After joining or hosting, update
`Room` from `LobbyModel::rows()` and the session limit. Use the slot for the player's
colour and member for machine actions. Guests sharing a machine get a couch marker.
Show a confirmation before kicking. Recheck the member on the latest snapshot. Use
`GameLobby::start_room()` for the final readiness check. The pause page can use the same
player rows and the same chat pane.

Chat archiving defaults to off. The host owns the option. When enabled the game must tell
everyone where the chat is stored before anyone sends a message. Show the server in the
room and in a system line for every joining player. Pass the public server name to
`Room::refresh` and clear it when archiving stops. The game reads the archive's state and
configuration. The UI never opens an archive or alters the chat protocol.

## Chat, keyboard and notices

Feed each new `ChatLine` to `ChatPane::append` once. Mark system and server messages
explicitly. Reset the pane on session changes. Pass a monotonic clock in microseconds
for the eight-second fade and the slide of the newest line. The line's `at` must use the
same clock. Supply a width function for the game's rendered text. The pane wraps at UTF-8
boundaries, marks continuation rows and keeps scrollback anchored when new lines arrive.
Call `open(true)` to read, `scroll(+1)` for older lines and `open(false)` when closing.
The game handles commands and sends only confirmed text through the existing chat API.

`Keyboard` shares TextPad's layouts and code/address rules. Pass a byte limit. Use
`move`, `press`, `layer`, `seek` and `erase` for the pad. Send UTF-8 to `insert` for
a physical keyboard. The game can hide the key grid while typing. The caret is a byte
offset between characters. Check `complete()` on confirmation. Cancel discards the
editor. Translate quick phrases in the game and insert them through the same field.
Use `Toasts` for up to three short, independently expiring messages.

The players' tiles and screens beside the game are the [game chat](game-chat.md).

## Drawing and input

Implement `Painter` in the game. Map font, palette, panels, selection, icons, legend
and sound cues to its own art. Keep layout and aspect policy there too. Register the
same rectangles with `rac::ui::Menu` when pointer input is enabled. Both title and
pause call the same view. The title provides its own font and pass. In play, anchor
chat inside the HUD width and let the world continue behind local menus.

## Checks

Build the net tests as described in [tests/net](../tests/net/CMakeLists.txt).
`ctest -R net_mp_ui` exercises the models without a window or server.
