# src/rac/net: online and LAN play's transport and sessions (docs/online.md section 9), namespace rac::net. Opt-in: a game
# that leaves RAC_GAME_MODULES unset does not get it (RAC_ENGINE_OPT_IN); it names `net` to have it. New code, no game's:
#   rac/net/wire.h        the bytes: little-endian numbers, LEB128 varints, a bounds-checked Reader (header-only)
#   rac/net/address.h     IPv4 / IPv6 / loopback addresses
#   rac/net/protocol.h    the protocol's version, packet kinds, refusal reasons, Hello and capability negotiation, the cookie
#   rac/net/transport.h   UdpTransport (POSIX, Winsock), LoopbackNetwork (a simulated network for tests)
#   rac/net/endpoint.h    Endpoint: handshake, unreliable / sequenced / reliable channels, blocks, LAN discovery
#   rac/net/session.h     Session: host and guests, the player table, the lobby, the start, messages between members
# No knob, no environment variable, no dependency but the OS (ws2_32 on Windows).
rac_engine_add_module(net SOURCES protocol.cpp loopback.cpp udp.cpp endpoint.cpp session.cpp)
if(WIN32)
    target_link_libraries(rac_net PRIVATE ws2_32)
endif()
