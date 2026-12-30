# src/rac/net: online and LAN play's transport and sessions (docs/online.md section 9), namespace rac::net. Opt-in
# (RAC_ENGINE_OPT_IN_MODULES): a game that leaves RAC_GAME_MODULES unset lacks it unless it sets RAC_GAME_OPT_IN net;
# a game that lists its modules names `net` to have it. New code, no game's:
#   rac/net/wire.h        the bytes: little-endian numbers, LEB128 varints, a bounds-checked Reader (header-only)
#   rac/net/address.h     IPv4 / IPv6 / loopback addresses
#   rac/net/protocol.h    the protocol's version, packet kinds, refusal reasons, Hello and capability negotiation, the cookie
#   rac/net/transport.h   UdpTransport (POSIX, Winsock), LoopbackNetwork (a simulated network for tests)
#   rac/net/endpoint.h    Endpoint: handshake, unreliable / sequenced / reliable channels, blocks, LAN discovery
#   rac/net/session.h     Session: host and guests, the player table, the lobby, the start, messages between members
#   rac/net/lockstep.h    Lockstep: every player's inputs on every machine before each tick; desync detection
#   rac/net/rollback.h    Rollback: own input at once, the others predicted, a rollback when a confirmation differs
#   rac/net/progress.h    Progress: progress shared by events (free mode), merged by rule, the host's log, a newcomer's state
#   rac/net/presence.h    Presence: the session's directory of who is where (room, level, state), kept by the host
#   rac/net/chat.h        Chat: the members' text chat through the host, the last lines for who joins later; ChatBox: its field and fading
#   rac/net/chat_archive.h ChatArchive: the host keeps a copy of the chat on a network server (optional, for testers)
#   rac/net/screen_share.h ScreenShare: a member's screen shown to those who ask, through the host (docs/screen-share.md);
#                         rac/screen: its picture codec, the windows, the screen read back
#   rac/ui/mp.h           rac::ui::mp: the multiplayer pages' models (browser, room, chat pane, pad keyboard, toasts, Painter),
#                         built here with the net module (src/rac/ui/mp.cpp; docs/mp-ui.md); rac/ui/game_chat.h beside it (docs/game-chat.md)
#   rac/net/start_gate.h  StartGate: after a lobby's start, the game held until every member has loaded
#   rac/net/text_pad.h    TextPad: an on-screen keyboard's keys, cursor and text, for codes, addresses and names
#   rac/net/pad_record.h  the N0 pad record: one player's input for one tick, 15 bytes (online-n0.md)
#   rac/net/pad_late.h    the pad records a host gives for a guest it goes on without (online.md 9.35)
#   rac/net/state_sync.h  a game's state in pages: the desync hash, a joining guest's page transfer
#   rac/net/state_pack.h  the pages' own small LZ codec (no dependency: every host, the Wii U's too)
#   rac/net/coop.h        co-op's players: slot <-> player with a lead slot, the death countdown (header-only)
#   rac/net/relay.h       RelayTransport, RelayServer: a session code and forwarding for players who cannot reach each other
#   rac/net/lan.h         LanBrowser: the LAN server list a join menu shows (round trip, players, info, compatible)
#   rac/net/dedicated.h   DedicatedHost: a host with no player that starts games when everyone is ready (rac-net-server)
#   rac/net/code.h        session codes: "K7QM-2XA", "K7QM-2XA@relay.example.org", versioned
#   rac/net/host_key.h    a host's public key, and its text in a code or on the directory
#   rac/net/lobby.h       LobbyModel: what a game's Multiplayer menus show and do (host, join, LAN list, rows, start)
#   rac/net/game_lobby.h  GameLobby: a game's lobby over LobbyModel: open, join, the online list, the start together; the game's hooks
#   rac/net/directory.h   Directory: the public list of open games on a RAC Native Network server: browse it, be on it
#   rac/net/https.h       HttpClient over the system's own HTTPS (WinHTTP, libcurl opened at run time), on its own thread
#   rac/net/json.h        the little JSON the directory speaks
#   rac/net/crypto.h      the OS's random bytes, X25519, BLAKE2b, XChaCha20-Poly1305 (over Monocypher)
# No knob, no environment variable; the OS (ws2_32, bcrypt, winhttp and crypt32 on Windows; threads and dlopen elsewhere)
# and the vendored Monocypher.
# Monocypher 4.0.2 (third_party/monocypher: BSD-2-Clause or CC0, THIRD_PARTY_NOTICES.md), compiled as C with the game's
# flags like every engine source; only crypto.cpp includes it.
enable_language(C)
rac_engine_add_module(net SOURCES protocol.cpp loopback.cpp udp.cpp crypto.cpp endpoint.cpp session.cpp lockstep.cpp
    relay.cpp lan.cpp dedicated.cpp rollback.cpp code.cpp lobby.cpp progress.cpp presence.cpp
    pad_record.cpp pad_late.cpp start_gate.cpp text_pad.cpp state_sync.cpp state_pack.cpp directory.cpp https.cpp json.cpp host_key.cpp game_lobby.cpp chat.cpp chat_archive.cpp ../ui/mp.cpp ../ui/game_chat.cpp screen_share.cpp ../screen/codec.cpp ../screen/windows.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/monocypher/monocypher.c)
if(WIN32)
    target_link_libraries(rac_net PRIVATE ws2_32 bcrypt winhttp crypt32)
    if(MINGW)  # (std::this_thread::sleep_for of MinGW-w64's libstdc++: nanosleep64)
        target_link_libraries(rac_net PUBLIC winpthread)
    endif()
else()
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads REQUIRED)
    if(CMAKE_SYSTEM_NAME STREQUAL "CafeOS")  # (the Wii U: no dynamic libraries - https.cpp's own path there)
        target_link_libraries(rac_net PUBLIC Threads::Threads)
    else()
        target_link_libraries(rac_net PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    endif()
endif()
