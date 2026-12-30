#pragma once
// rac/net/protocol.h - rac::net's packets and its rules of compatibility (docs/online.md section 9).
//
// Two kinds of version, kept apart:
//   - the protocol's (kProtocolMajor.kProtocolMinor): the packet layer itself. Peers of another major refuse each other with
//     a REFUSE that names both versions (the player is told to update); a higher minor only adds what an older peer skips.
//   - the capabilities: what a game and the engine's features offer, each an id and a version, exchanged at the handshake
//     (Hello). Both sides compute the same agreed set (negotiate); a capability marked required that the other side lacks
//     refuses the connection with its id. A game says "same simulation build" with a required capability that names its
//     build ("sim:<hash>"), and "this mode needs that message" with the capability the message belongs to.
//
// Message types (endpoint.h) are numbers: 0 .. kFirstGameMessageType - 1 are the engine's, the rest the game's. A message's
// length travels with it, so a type the receiver does not know is skipped and counted, never fatal: new messages never break
// an older peer. A message whose meaning changes gets a new type (or a new capability version), never a new layout under an
// old type.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "address.h"
#include "wire.h"

namespace rac::net {

inline constexpr uint16_t kProtocolMajor = 1;
inline constexpr uint16_t kProtocolMinor = 1;  // 1: ACCEPT ends with the host's key and proof (online.md 9.27)

inline constexpr uint32_t kMagic = 0x4e434152;  // "RACN", little-endian
inline constexpr size_t kMaxPacketSize = 1200;  // below the IPv6 minimum MTU (1280) less the headers
// A connection request, its confirmation and a discovery query are padded to these sizes, and every answer to a packet
// that has no connection yet is smaller than the query: the endpoint cannot be used to amplify a spoofed sender's traffic.
inline constexpr size_t kMinConnectSize = 1000;
inline constexpr size_t kMinDiscoverSize = 600;
inline constexpr size_t kMaxMessageSize = 1024;  // a message's payload (larger: the block channel, online.md section 9.6)
inline constexpr uint32_t kFirstGameMessageType = 256;

// The engine's message types (below kFirstGameMessageType), each behind a capability the Endpoint adds to its Hello:
inline constexpr uint32_t kEngineBlockPart = 1;   // a piece of a block (endpoint.h, send_block): capability engine.block
inline constexpr const char* kCapabilityBlock = "engine.block";
// DATA's cumulative reliable acknowledgement (endpoint.cpp, docs/online.md 9.19): with it agreed, a DATA packet may carry
// flag bit 1 and, after the ack fields, the next reliable id its sender expects: every id before it arrived
inline constexpr const char* kCapabilityCumulativeAck = "engine.cumulative_ack";
inline constexpr size_t kMaxBlockSize = 16u << 20;  // 16 MiB (16,578 pieces: within the reliable queue)
// 2 .. 15: Session's (session.h), delivered by the Endpoint only on a connection that agreed engine.session
inline constexpr uint32_t kFirstSessionMessageType = 2;
inline constexpr uint32_t kLastSessionMessageType = 15;
inline bool is_session_message_type(uint32_t t) { return t >= kFirstSessionMessageType && t <= kLastSessionMessageType; }
// 16 .. 31: the session's services (lockstep.h: 16 .. 19), carried by Session like a game's messages, delivered by the
// Endpoint only on a connection that agreed engine.lockstep
inline constexpr uint32_t kFirstServiceMessageType = 16;
inline constexpr uint32_t kLastServiceMessageType = 31;
inline constexpr const char* kCapabilityLockstep = "engine.lockstep";
// this machine plays ticks faster than they pass when it is behind, so a host may go on without it for a moment (LockstepConfig::
// wait_us, online.md 9.35). A game offers it, never required: the host waits for a machine without it as before
inline constexpr const char* kCapabilityCatchUp = "engine.catch_up";
// 16 .. 23 are Lockstep's (engine.lockstep); 24 .. 27 Progress's (progress.h: engine.progress, online.md 9.21)
inline constexpr uint32_t kLastLockstepMessageType = 23;
inline constexpr uint32_t kFirstProgressMessageType = 24;
inline constexpr uint32_t kLastProgressMessageType = 27;
inline constexpr const char* kCapabilityProgress = "engine.progress";
// 28 .. 30 Presence's (presence.h: engine.presence, the session's directory of who is where, online.md 9.21 item 4)
inline constexpr uint32_t kFirstPresenceMessageType = 28;
inline constexpr uint32_t kLastPresenceMessageType = 30;
inline constexpr const char* kCapabilityPresence = "engine.presence";
// 31 StartGate's (start_gate.h: engine.start_gate, the members waited for after a lobby's start, online.md 9.28)
inline constexpr uint32_t kStartGateMessageType = 31;
inline constexpr const char* kCapabilityStartGate = "engine.start_gate";
// 32 .. 35 Chat's (chat.h: engine.chat, the members' text chat)
inline constexpr uint32_t kFirstChatMessageType = 32;
inline constexpr uint32_t kLastChatMessageType = 35;
inline constexpr const char* kCapabilityChat = "engine.chat";
// 36 .. 39 ScreenShare's (screen_share.h: engine.screen, a member's screen shown to the others)
inline constexpr uint32_t kFirstScreenMessageType = 36;
inline constexpr uint32_t kLastScreenMessageType = 39;
inline constexpr const char* kCapabilityScreen = "engine.screen";
// drop-in (docs/online.md 9.20): a host admits a JOIN while the game runs only when the joiner and every member agreed it
// (Session: the new member's kStart; Lockstep: message 22, a slot added at a tick)
inline constexpr const char* kCapabilityDropIn = "engine.drop_in";
// packed state pages (state_sync.h, state_pages_block_packed): a host packs a joiner's pages only when the joiner agreed it;
// raw pages to any other, so mixed versions still join
inline constexpr const char* kCapabilityStatePack = "engine.state_pack";

inline constexpr size_t kMaxBuildSize = 64;
inline constexpr size_t kMaxCapabilities = 64;
inline constexpr size_t kMaxCapabilityIdSize = 32;
inline constexpr size_t kMaxInfoSize = 256;
inline constexpr size_t kMaxDetailSize = 128;

enum class PacketKind : uint8_t {
    kConnect = 1,     // client: its version, nonce and Hello, padded
    kChallenge = 2,   // server: the nonce and a cookie (no state kept on the server until it comes back)
    kConfirm = 3,     // client: the nonce, the cookie and the Hello again, padded
    kAccept = 4,      // server: the nonce, the connection's id, its own Hello, its key and the proof
    kRefuse = 5,      // server: why not (Reason), its version, a detail
    kData = 6,        // either side, connected: acks and messages
    kDisconnect = 7,  // either side: the connection's id and why
    kDiscover = 8,    // anyone, on a LAN's broadcast address: which servers of this game are here
    kAnnounce = 9,    // server: its version, game, build, players, and the game's info blob
};

enum class Reason : uint8_t {
    kNone = 0,
    kVersion = 1,       // the protocol's majors differ
    kGame = 2,          // another game
    kCapability = 3,    // a required capability is missing (the detail names it)
    kFull = 4,          // no room for another peer
    kNotListening = 5,  // the endpoint does not accept connections
    kTimeout = 6,       // nothing heard for the timeout
    kLocalClose = 7,    // this side closed it
    kRemoteClose = 8,   // the other side closed it
    kRejected = 9,      // the game's accept hook said no
    // why a peer closed, carried in its DISCONNECT (an older peer reads any of these as kRemoteClose)
    kKicked = 10,         // the session's host removed this member
    kSessionFull = 11,    // the session had no room for this machine's players
    kSessionRunning = 12, // the session's game had started (no joining it)
    kSessionClosed = 13,  // the host left: the session is over
    kLeftBehind = 14,     // the host's game went on without this machine for too long (LockstepConfig::most_behind)
};
// a close reason a DISCONNECT may carry (anything else is read as kRemoteClose)
inline bool is_close_reason(Reason r) { return r == Reason::kRemoteClose || (r >= Reason::kKicked && r <= Reason::kLeftBehind); }
const char* reason_name(Reason r);

struct Capability {
    std::string id;        // e.g. "engine.lockstep", "game.modes", "sim:3f9a..."
    uint16_t version = 1;  // the highest this side speaks; the agreed one is the lower of the two
    bool required = false;
};

struct Hello {
    uint32_t game_id = 0;  // the description's RAC_GAME_ID, or a mod's own number
    std::string build;     // informational (shown, logged): what build this is
    std::vector<Capability> capabilities;
};

struct Negotiation {
    Reason reason = Reason::kNone;  // kNone: agreed
    std::string detail;             // for kCapability, the missing id
    std::vector<Capability> agreed; // sorted by id; version the lower, required if either side requires it
    bool ok() const { return reason == Reason::kNone; }
    // the agreed version of id, 0 when it is not agreed
    uint16_t version_of(const std::string& id) const;
};
// The same result on both sides whichever is local (the order of a and b does not matter).
Negotiation negotiate(const Hello& a, const Hello& b);

void write_hello(Writer& w, const Hello& h);
bool read_hello(Reader& r, Hello& h);

// The SYN cookie of the handshake: SipHash-2-4 of the sender's address, its nonce and the time bucket, keyed by the
// endpoint's secret (random at its creation).
uint64_t siphash24(const uint8_t key[16], const void* data, size_t size);
uint64_t handshake_cookie(const uint8_t key[16], const Address& from, uint64_t nonce, uint64_t bucket);

}  // namespace rac::net
