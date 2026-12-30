# Online play: the lobby and session UI flow (draft, 2026-12-10)

Status: **the flow for the user and the game threads.** The engine's part, `LobbyModel` and the code format, is built on
`net` (section 7). It covers:
- how a player hosts, joins by code and finds LAN games;
- what the lobby shows;
- what the engine provides so each game draws it with its own menus.

It builds on `rac::net` ([online.md](online.md) 9.9 to 9.16). The user's choices were settled on 2026-12-10: open relays (section 2, Join with code) and the host's pause (section 2,
In the game).

## 1. Where it lives

The session is a UDP socket and a `Session` inside the game process, so **the lobby is in the game**. The launcher
cannot hold it for the game.

- **The engine gives a model, not pictures.** `rac::net::LobbyModel` (new, section 5) is a state machine with its data and
  actions, built on `Session`, `RelayTransport`, `LanBrowser` and `DedicatedHost`. Each game draws it with its own menu code:
  - rac1 and RAC3: their native menus, in the style of the pause menu's pages;
  - first, an ImGui page in the debug tools, to test the flow before any art.
- **The launcher's part (later):**
  - "Join with code" and "Host" shortcuts that start the game with `--join <code>` or `--host`;
  - a `racnative://join/<code>` link that friends can send each other;
  - the LAN list before the game starts, with a small `rac-net-query` helper (the same discovery as `LanBrowser`), so
    the launcher does not reimplement the protocol.

## 2. The screens

The main menu gets **Multiplayer** (single player stays as it is). It offers:
- **Host**
- **Join with code**
- **LAN games**
- **Settings**

### Host
1. **The game's choices**: mode (co-op campaign, arena ...: the game's, carried in the session settings), max players
   (2 .. the game's `kMaxPlayers`), and who can join:
   - **LAN only**: no relay;
   - **Friends with the code** (the default): the relay, plus LAN;
   - **Everyone**: the same, and on the public list of the network the player chose (online.md 9.26).

   Optional: a password (a required capability, so a wrong one is refused in the handshake with its own message).
2. **Opening**: "Opening the game…" while the port is opened and the relay registers (usually under a second). If the
   relay does not answer in 10 s, the screen says "The relay did not answer: friends on your LAN can still join" and keeps
   the lobby open.
3. **The lobby** (below), with the **code** shown large at the top. It has a "copy" button, and a button that shows it as a
   QR code for a phone.

### Join with code
- **A code entry made for a pad.** The code is the relay's 32-bit session number, shown as **7 characters of Crockford
  base32 in two groups, `K7QM-2XA`**. That alphabet has no I, L, O or U, so the characters cannot be confused, and typing is
  case-free. A pad edits one character at a time with up and down.
- **Which relay** (decided 2026-12-10: open, self-hostable relays, a project default). A code is valid only on the relay
  that issued it, so the full code can name that relay: `K7QM-2XA` uses the build's default relay, and
  `K7QM-2XA@relay.example.org` (optionally `:port`) uses any other, such as a community relay or one you host with
  `rac-net-server --relay`. A host on a non-default relay shows and copies the long form; the QR code and the
  `racnative://join/` link always carry it. The default relay is a build setting, and a player can change it in
  Multiplayer > Settings.
- **Versioned.** The 7 characters hold 35 bits: the session's 32 bits and 3 bits of **code format version** (0 now). A later
  format, such as a longer session number or a relay index into a list, takes a new version. A build that reads a version
  it does not know says "This code is for a newer version of the game" instead of trying the wrong relay.
- **Then**: "Finding the game…" (the relay join), "Connecting…" (the handshake), and the lobby. Each failure has its own
  message (section 3).

### LAN games
`LanBrowser`'s list, refreshed every second. One row per server shows:
- its name and mode (the info blob);
- its players, `3 / 4`;
- its ping in ms.

A row is greyed when it cannot be joined:
- **"Another version"**: a different protocol major, or a different `sim:` id;
- **"Full"**;
- **"Playing"**: the game has already started.

Selecting a joinable row joins it directly (no relay). An empty list says "No games on this network" and offers Host.

### The lobby
- **The players**, one row per slot:
  - the player's name;
  - a couch icon for local players who share a machine;
  - ready ✓;
  - ping;
  - a **direct / relayed** icon (from `RelayTransport::direct`: relayed is fine, just slower);
  - on the host, a kick button.
- **The session settings**: the host edits them, and guests see them change live (`Session::set_settings`).
- **Add a local player**: "Press Start on another controller to join". The new pad slot becomes a local player of this
  machine, up to the game's limit ([online-n0.md](online-n0.md): `PadSlot` → `PlayerId`). Built:
  `LobbyModel::set_local_players` (online.md 9.17); hidden when the host's build cannot (`can_change_local_players`).
- **Ready** toggles readiness. **Start** (the host only) is enabled once everyone is ready. On a dedicated server there is no
  host button: a countdown starts when everyone is ready.
- **Leave** asks for confirmation when you are the host, because the lobby closes for everyone.

### In the game
- A player leaving: a banner, "Clank left". Their character stands idle (their inputs are zero from that tick, by the
  rules of 9.11), or leaves, as the game decides.
- **Pause** is a lobby option the host sets, *Host can pause* (decided 2026-12-10). On by default: the host's pause menu
  pauses everyone, as in local split screen, and the other players see "Paused by the host". Off: no one pauses, and the
  pause menu opens over a running game. Anyone else's pause menu never stops the game. The option travels in the lobby's
  settings (section 5), so it can change later, or become per mode, without a protocol change: a reversible choice.
- **Desync**: "Out of sync, back to the lobby" until the resync by state transfer (N5's remaining part) exists. The report
  (tick, member) is written to the log for a bug report.
- **Connection lost**: "Connection to the host lost", then back to the Multiplayer menu. Reconnecting into a running game
  is a later step: it needs a state transfer.

## 3. The messages a player can get

The texts are in the five launcher languages and are keyed by `rac::net::Reason` and the refused capability's id:

| Cause | Message |
|---|---|
| version (protocol major) | "The host runs a different version of the game. Update both to the same release." |
| a missing required capability, `sim:` | "The host's game is not the same build (or not the same mods)." |
| a missing capability, password | "Wrong password." |
| full (`kFull`, or the session's own limit) | "The game is full." |
| running (session) | "The game has already started." |
| relay NOJOIN | "No game with this code (it may have ended)." |
| relay not reachable | "Could not reach the relay. Check the connection, or play on the LAN." |
| timeout | "The host stopped answering." |
| kicked (session) | "The host removed you from the game." |

A closed connection says why (built): the DISCONNECT packet's reason byte also carries the session's reasons, kicked,
full, running, the host closed the game and too far behind it (`Reason::kKicked` to `kLeftBehind`, values 10 to 14). A peer that does not
know them reads them as `kRemoteClose` and shows the generic "The host closed the game"; so no new message was needed
(online.md 9.17).

## 4. What is remembered

- The player's name. The default is the OS user name, which can be changed under Multiplayer > Settings.
- The relay (if not the default).
- The last five codes and LAN hosts joined.

No IP address is ever shown for a relayed game: friends exchange codes, not addresses. A LAN row shows the server's name.
Its address appears only in a details line.

## 5. The engine's model (proposal)

`rac/net/lobby.h`, no rendering:

- **The state**:
  - `kIdle`;
  - `kOpening`, `kHosting` (the host's lobby);
  - `kFinding` (relay join), `kConnecting`;
  - `kLobby` (a guest's);
  - `kStarting` (the countdown), `kRunning`;
  - `kEnded`, carrying a `Reason` and a detail.
- **The actions**:
  - `host(HostOptions)`;
  - `join_code(std::string)`, `join_lan(const LanServer&)`, `join_address(Address)`;
  - `set_ready(bool)`, `set_settings(bytes)`, `start()`, `kick(member)`, `leave()`;
  - `add_local_player(name)` and `remove_local_player(index)`;
  - `browse_lan(bool)`.
- **The data**:
  - `rows()`: name, slot, member, local, ready, ping, direct;
  - `code()`, already formatted;
  - `lan()`: `LanBrowser`'s servers;
  - `settings()`;
  - `revision()`, which changes when anything shown changes, so a menu redraws then.
- **Helpers**: `format_code(uint32_t code, std::string_view relay)` and `parse_code(std::string_view)`, which gives the session, the relay (empty: the default) and the format version, the base32 above.
- **Once the game starts**, it gives the game its `Session` (for `Lockstep` or `Rollback`) and the final player table.

**Test**: two models on the simulated network go host, join by code, ready, start and leave, each state checked. An ImGui page
in rac1's debug tools drives the same model in a window.

## 6. Order

1. `LobbyModel` with its test, and the code format. **Built** (section 7).
2. The ImGui page in rac1's debug tools, to try the flow on two PCs. **Built**: rac1's Online tab (rac1 branch
   `claude/project-thread-hm1caj`, `src/_devtools/dev_net_lobby.h`, `-DRAC1_NET_LOBBY=ON`; its README says how to try it).
3. The games' native menus. Each game's thread does its own, after N0's contracts.
4. The launcher's shortcuts, link handler and LAN list.

## 7. What is built (2026-12-10, branch `net`)

- **Close reasons**: section 3. `Session::rtt_us(member)` and `address_of(member)` feed the lobby's ping column.
- **Codes** (`src/rac/net/code.h`): `format_code` / `parse_code`, 7 Crockford base32 characters (`K7QM-2XA`) holding the
  32-bit session and a 3-bit format version (`kCodeVersion` 0), with an optional `@host[:port]` naming the relay
  (default port 47110). A newer version is refused with its own message ("update the game") instead of being misread.
- **Name resolution**: `UdpTransport::resolve` (IPv4 first), for a relay or host given by name.
- **One socket for the LAN and the relay**: the relay client passes every datagram that is not the relay's own through,
  both ways, with its real address. A host can be found on the LAN and joined by code at the same time.
- **`LobbyModel`** (`src/rac/net/lobby.h`): the states of section 5 (idle, opening, hosting, finding, connecting, lobby,
  running, ended, with why it ended), host / join by code / join by address / join from the LAN list, ready, start, kick,
  leave; the lobby's rows (name, local or not, ready, ping), the code to show, and a settings envelope
  `[version 1][flags: bit 0 host can pause][the game's bytes]`. Once running it hands the session to the game and stops
  updating it. Its hooks (opening a socket, resolving a name, the LAN broadcast) let the test run it on the simulated
  network.
- **Proof**: `net_lobby` (the code format; host, join by code, ready, the settings and the pause option, start, leave; a
  kick and the host closing; a self-hosted relay named in the code; a bad, a newer and an unknown code) and `net_session`
  (a full and a running lobby say so), with the other `tests/net` programs, under GCC with ASan / UBSan and Clang.
- **Local players after joining**: `set_local_players` / `local_players` / `can_change_local_players` (online.md 9.17).
- **rac1's Online tab** (testing, rac1's debug tools): section 6, item 2.
- **rac1 played over it** (testing, rac1 `src/_devtools/dev_net_play.h`, 7c6bb32): after the start, Lockstep with the
  15-byte record of online-n0.md, a state transfer from the host (the pages that differ, `Session::send_block`), the
  desync check every 60 frames; rac1's one hero steered by the host's pad or every pad (the lobby's Driver).
- **Not yet**: the games' menus.

## 8. Typing with a pad (2026-12-14)

`rac::net::TextPad` (`text_pad.h`) is an on-screen keyboard without the drawing: the keys for a code (Crockford's 32 letters, the
dash put in by itself), an address or a name, the cursor, press, erase, shift, paste, and whether the text is worth confirming.
A real keyboard types into the same text, so a game shows the keys only to a player who is using a controller. Each game draws it
with its own letters and frames. Proof: `net_text_pad`.
