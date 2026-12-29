#pragma once
// rac/net/presence.h - who is where: the session's presence directory (docs/online.md section 9.21 item 4; free mode).
//
// In free mode the members play apart: each on its own level, alone or in a room (a Lockstep over some members). The menus
// show where everyone is (the lobby's list, "join X on Novalis", the pause menu's player list) and the game decides where
// a member travelling to a level goes (the room already there, or a new one). The directory says it: one entry per
// member, set by that member, kept by the session's host and sent to every member whenever it changes.
//
//   - An entry is the member's room (0: none, alone), its level (the game's number, -1 none: the title, a load), its state
//     (the game's: playing, in a menu, in a scene, loading...) and a few bytes of the game's own (at most kMaxPresenceInfo).
//   - A member sets its own entry (set()): the host's goes in at once; a guest's is sent to the host (reliable) at the next
//     update(), only when it changed (a move is a small message, not a stream).
//   - The host keeps the table; at each update() where it changed (an entry set, a member gone, a member come) it sends the
//     whole table to every member (small: a few bytes per member), numbered (version()). A guest's Presence asks for the
//     table once at its first update (it may be made after the host's last table came), so a newcomer has it at once.
//   - A member that leaves the session is taken out by the host.
//
//   cfg: the session's Hello must require kCapabilityPresence.
//   Presence p(session);
//   each frame, with the session's (or its Lockstep's) events:  if (p.on_event(e)) continue;   p.update(now);
//   on a move: p.set(room, level, state, info);   the menus: p.table(), p.version() (changed when the table did)
#include <cstdint>
#include <string>
#include <vector>

#include "ask_limit.h"
#include "session.h"

namespace rac::net {

inline constexpr size_t kMaxPresenceInfo = 32;

struct PresenceEntry {
    uint8_t member = kNoMember;
    uint8_t room = 0;       // 0: in no room (alone, or the session's own lockstep)
    int32_t level = -1;     // the game's level number; -1 none
    uint8_t state = 0;      // the game's own (playing, menu, scene, loading ...)
    std::vector<uint8_t> info;  // the game's own, at most kMaxPresenceInfo bytes
    bool operator==(const PresenceEntry& o) const {
        return member == o.member && room == o.room && level == o.level && state == o.state && info == o.info;
    }
};

struct PresenceStats {
    uint64_t sets_sent = 0;       // a guest's entries sent to the host
    uint64_t tables_sent = 0;     // the host's tables sent
    uint64_t tables_received = 0;
    uint64_t refused = 0;         // malformed messages, entries from a member for another
};

class Presence {
public:
    explicit Presence(Session& session);
    bool valid() const { return error_.empty(); }
    const std::string& error() const { return error_; }

    // this machine's member's own entry (info: at most kMaxPresenceInfo bytes, more is cut)
    void set(uint8_t room, int32_t level, uint8_t state, const std::vector<uint8_t>& info = {});
    // the directory: one entry per member that set one, by member; a guest's is the host's last table
    const std::vector<PresenceEntry>& table() const { return table_; }
    // a member's entry, nullptr if none
    const PresenceEntry* find(uint8_t member) const;
    // changes whenever the table does (the host's numbering; a guest's: the last table's)
    uint32_t version() const { return version_; }

    // a session event: true when it was presence's own (the game skips it); members leaving and coming are seen, not taken
    bool on_event(const SessionEvent& e);
    // the guest's entry to the host when it changed; the host's table to every member when it changed; each frame
    void update(uint64_t now_us);

    const PresenceStats& stats() const { return stats_; }

private:
    void host_put(const PresenceEntry& e);
    void host_remove(uint8_t member);
    void send_table(uint8_t to);

    Session& session_;
    std::string error_;
    bool host_;
    PresenceEntry own_;
    bool own_set_ = false;
    bool own_dirty_ = false;   // a guest's: to send
    bool table_dirty_ = false;  // the host's: to send
    bool asked_ = false;        // a guest's: the table asked for once (its first update with a member number)
    uint32_t version_ = 0;
    std::vector<PresenceEntry> table_;
    AskLimit asks_;             // the host's
    uint64_t now_ = 0;
    PresenceStats stats_;
};

}  // namespace rac::net
