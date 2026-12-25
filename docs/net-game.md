# Multiplayer in a game: what the engine has, what a game gives

For whoever brings online play to another game of the series. RAC1 has it all (its `docs/multiplayer-modes.md` and
`docs/multiplayer-menus.md` say how it plays); this page says what of it is the engine's, what the game must give, and what
is still in RAC1's files although it is nobody's in particular. State of 17 December 2026.

## 1. What the engine has (`rac::net`)

| what | where |
|---|---|
| sessions, channels, encryption, relay, hole punching, the port opened on the router, LAN list, codes | `session.h`, `endpoint.h`, `relay.h`, `portmap.h`, `lan.h`, `code.h` ([online.md](online.md)) |
| the same inputs on every machine, checksums, joining a running game, rooms | `lockstep.h` |
| progress shared by events, who is where | `progress.h`, `presence.h` |
| one player's input for a tick; the state in pages, its hash, its transfer | `pad_record.h`, `state_sync.h` |
| which player has which slot, the death countdown | `coop.h` |
| the lobby as a state machine (host, join, rows, start) | `lobby.h` |
| **a game's lobby: open to friends, the lobby before the game, the online list, the start together, joining again** | `game_lobby.h` (new; RAC1 plays on it) |
| the players' text chat | `chat.h` (section 2b) |
| a player's screen shown to the others | `screen_share.h` ([screen-share.md](screen-share.md)) |
| the on-screen keyboard's keys and text | `text_pad.h` |

## 2. The lobby: `GameLobbyHooks`

Make one `GameLobby` with these, call `reset()` once its `name`, `relay` and `drop_in` are set, and `frame()` once per host
frame. The menus read its fields and call its actions. RAC1's are in `src/game/net/net_lobby.cpp`, about 40 lines.

| hook | what it answers or does |
|---|---|
| `config(relay, drop_in)` | the `LobbyConfig`: the game's id, its build, its capabilities. Two of them keep different builds apart: `sim:<id>` (a hash of the simulation's sources, made at each build) and `progress:<game>-<version>` |
| `settings(s)` | the game's own switches in the settings (`enhancements_off`) |
| `on_title`, `level`, `level_name(l)` | where this machine is |
| `server_override` | a server instead of the player's choice (tests); an empty string: no list |
| `log(line)` | a line for the log |
| `play_start(session, settings)`, `play_stop`, `play_active`, `play_pump` | the game's play over the session (section 3) |
| `hold(on)`, `quiet`, `quiet_frames` | the game's frames held with the picture kept; in play, with no load, scene or dialog |
| `go(level)`, `there` | this machine taken to the host's level, from the title too |
| `travelling`, `travel_done`, `host_level` | after a running game refused it for its level; where the host plays (free mode) |
| `hold_host(us)` | how long the host waits for the guests' first requests after a start together |

The settings' bytes are `GameSettings` (driver, drop-in, enhancements off, independent, synced; then the lobby's level,
Start, level now). They are the same for every game, so the modes are too: **Co-op** (heroes, synced), **Shared** (free),
**Separate** (free, independent).

## 2b. The chat: `chat.h`

The members' text chat, the same for every game. It goes through the session's host on the reliable channel, as the game's own
messages and encrypted with them. No server has a part in it and nothing is written to a file: the host keeps the last 20
lines in memory for whoever joins later, and they go with the session.

Chosen over two other ways. Kept on the RAC Native Network server: it would not work on a LAN or by address, and the server
would read what the players write. Every guest to every other: each already speaks to the host only, and the lines could come in
a different order on each machine.

| the engine's | what it does |
|---|---|
| `Chat(session)` | `say(text)`, `lines()`, `on_event(e)`, `update(now)`. The host numbers the lines and names the senders, so nobody writes as another; a text is made safe at both ends; a member who sends too many is cut |
| `ChatBox` | the line being written, the keys kept from the game meanwhile (`keys`), how visible the chat is (`visible`: 8 s, then 1 s fading) |
| `rac::host_input` `kChat`, `kChatRow` | the key, with `Game::chat`: T, in the Controls page and the controls' file |

| what a game gives | RAC1's |
|---|---|
| the capability `engine.chat` (not required) in its `LobbyConfig` | `lobby_config` |
| the session's events and one `update` a frame while it plays | `net_play.cpp` |
| the window's characters, and Enter, Escape, Backspace, Ctrl+V | `page_char`, `page_key` |
| the frame's keys through `ChatBox::keys` before its controls read them | `chat_keys` |
| the drawing, in its own letters, inside the HUD's width | `chat_draw` |

Not there yet: writing with a pad, a side to choose, sounds, the chat in the lobby before the game. The messages may grow without
a new version: a reader leaves what it does not know.

### A copy on the server, for testers: `chat_archive.h`

Testers decide things in the chat during a game, and with no copy they were lost. `ChatArchive` lets the host send the lines it
numbered to a RAC Native Network server that keeps chat logs (its `docs/protocol.md`, "Chat logs"), where whoever runs it reads
them live in a browser and downloads them. The chat above does not change: it still goes through the session, and the copy is
a second, optional path, off unless the host turns it on. It works only where there is a server (not on a LAN alone).

| the engine's | what it does |
|---|---|
| `ChatArchive({game_id, server, key, title, build, mode})` | opens a log at once; `update(chat.lines(), now)` each frame on the host sends the new lines, 50 at most a request, one request at a time; lines wait (2,000 at most) while the server does not answer; a restarted server or a full log gets a new log; a server that keeps none makes it `kOff` |

| what a game gives | |
|---|---|
| the host's choice, off by default, shown to every player in the lobby and as a line in the chat before the first line goes | (to do: the lobby's option, Codex's chat model with a `system` line) |
| a new `ChatArchive` per session (the host's numbers start again), `update` beside `Chat::update` | |

## 3. The play: what a game must be able to do

Not behind one interface yet: in RAC1 these are calls out of `net_play.cpp`. A new game needs each of them whatever form
the interface takes, and can write them before it exists.

| need | RAC1's | for |
|---|---|---|
| the simulation's memory as pages, with the native modules' copies flushed and taken back | `sim_state::flush / import / epoch` | every mode |
| a hash of it without what differs by machine (the settings, the window, the sound driver's) | `state_hash` | every mode |
| the pad and the host's extra inputs read once per game frame, and replaced by the agreed ones | `g_host_pad_packet`, `advanced_host_input` | every mode |
| the clock, the random numbers, the frame rate and the disc reads the same on every machine | `g_host_clock_fixed`, `ee_thread`, `snd989_iop_net_reset` | every mode |
| enhancements that change the simulation: the host's on every machine, put back afterwards | `advanced_net_begin / _end` | every mode |
| several heroes in a level, each with his pad, camera, inventory and menu | `players.cpp` (`players_net`, `_net_packet`, `_net_present`, `_run_as`) | Co-op, rooms |
| what a player brings with him, as bytes | `players_own_part`, `players_set_part` | joining, saving as a guest |
| one hero left alone in the level | `players_go_alone` | leaving a room |
| a level change, from play and from the title | `level_change_request`, `boot_skip_to` | all |
| the campaign's progress as (kind, id, value), seen and applied | `progress_map.cpp` | Shared |
| the Vendor and the pause menu without stopping the world, their changes sent as actions | `free_vendor.cpp`, `room_menu.cpp` | Shared |
| the end of the game for everyone | `credits_start_tr`, the end menu's answer | Shared |

## 4. What is still in RAC1 and is not RAC1's

Read on RAC1 dev a769b538. "Plain" means that the code touches no game memory, or only through a call that would become a hook.

| RAC1's file | lines | state |
|---|---|---|
| `net_lobby.cpp` | 558 | **moved**: `game_lobby.h`; RAC1 keeps its hooks |
| `mp_page.cpp`: the Join list (LAN, online and recent games as one, why it is empty), the Lobby page's rows and words, the keyboard's use, the banners, the saved names and recent games | about 700 of 1,639 | plain; next. The texts (`mp_texts`) are five languages for the same menus: they can move with it |
| `net_play.cpp`: the rooms (who forms one, who joins it, when it ends), the numbered events applied at a tick, the pacing, the link watch, the keepalive thread | about 700 of 2,624 | plain, but written around one big state structure: to take apart first |
| `net_play.cpp`: the start, serving a joining machine, the state given again after a desync, the travel to the host's level | about 900 | the same for every game; needs section 3 as an interface (`NetGame`) |
| `mp_page.cpp`: the old ImGui page | about 250 | tests only; not worth moving |
| `mp_menu.cpp` | 1,081 | RAC1's: it builds pages of RAC1's menu format. The order of the pages is common and is described in RAC1's `multiplayer-menus.md` 11 and 12 |
| `players.cpp`, `progress_map.cpp`, `free_vendor.cpp`, `room_menu.cpp` | 5,942 | RAC1's: another game writes its own against section 3 |

Order: the Join list and the Lobby page's model, then the rooms and events, then `NetGame`. Each step: the engine's tests for
the moved part, then RAC1's same runs with 0 desyncs.

## 5. Proof

`tests/net/test_game_lobby.cpp`: two lobbies with a toy game on the simulated network (start together, nobody waited for in
free mode, a missing guest let go after a minute and joining again, a game opened alone).
