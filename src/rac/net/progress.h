#pragma once
// rac/net/progress.h - progress shared by events (docs/online.md section 9.21 item 3; free mode's F1).
//
// A campaign's progress only grows (a gold bolt got stays got, a planet open stays open), so it can be shared without anyone
// waiting and without ordering: an event is (kind, id, value), and each kind has a merge rule the game gives (kOr: the bits
// OR'ed, a flag or a set of flags; kMax: the larger, a counter). Merging is commutative, associative and idempotent, so
// every machine that has seen the same events holds the same state, whatever their order or how often one came.
//
//   - A machine records what its game did (record()): merged at once into its own state, and reported to the session's host.
//   - The host merges each report; an event that changed its state is numbered into the campaign's log (log(): the game
//     keeps it in its save) and sent to every member. Each machine's poll() gives the events that changed its own state,
//     for the game to apply (to its save; to the level being played where it has an applier).
//   - A member that comes (at the start or by drop-in) asks the host for its state: the merged state as events, then
//     "synced" with the log's length.
//   - Inside a room (a lockstep), the game applies an event at a tick every member of the room agrees on by carrying it in
//     its own records; this class does not tick.
//
//   cfg: the session's Hello must require the capability kCapabilityProgress (and the same kinds and rules on every machine:
//   the game's own capability, e.g. "progress:rac1-1", says so).
//   Progress p(session, {{Merge::kOr, Merge::kMax, ...}});
//   each frame, with the events the game polls from the session (or from its Lockstep):
//       if (p.on_event(e)) continue;   // progress's own messages
//       p.update(now);  game: p.record(kind, id, value) for what changed;  while (p.poll(ev)) apply(ev);
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "session.h"

namespace rac::net {

enum class Merge : uint8_t {
    kOr = 0,   // value | value: flags, a set of bits
    kMax = 1,  // the larger (unsigned): counters that only grow
};

struct ProgressEvent {
    uint16_t kind = 0;
    uint32_t id = 0;
    uint64_t value = 0;  // poll(): the merged value now; log(): the merged value it made
};

struct ProgressConfig {
    std::vector<Merge> kinds;        // by kind: its rule (at most 65535 kinds)
    size_t max_entries = 1u << 20;   // (kind, id) pairs held: more from a peer is refused (a broken or hostile peer)
};

struct ProgressStats {
    uint64_t recorded = 0;         // record() calls that changed this machine's state
    uint64_t applied = 0;          // events from others that changed it (poll())
    uint64_t refused = 0;          // events refused (an unknown kind, past max_entries, a malformed message)
    uint64_t messages_sent = 0;
    uint64_t messages_received = 0;
};

class Progress {
public:
    Progress(Session& session, ProgressConfig config);
    bool valid() const { return error_.empty(); }
    const std::string& error() const { return error_; }

    // this machine's game did something: merged here at once (true when it changed the state) and reported to the host
    bool record(uint16_t kind, uint32_t id, uint64_t value);
    uint64_t value(uint16_t kind, uint32_t id) const;
    // the merged state, by key (kind << 32 | id)
    const std::map<uint64_t, uint64_t>& state() const { return state_; }
    // a guest: the host's state has come (its snapshot); the host: always
    bool synced() const { return host_ || synced_; }
    // the host's: every event that changed the campaign's state, in order (the game saves it); a guest's: empty
    const std::vector<ProgressEvent>& log() const { return log_; }
    // the length of the host's log when this machine was last told (the host: its own)
    uint32_t log_seen() const { return host_ ? static_cast<uint32_t>(log_.size()) : log_seen_; }

    // a session event: true when it was progress's own (then the game skips it)
    bool on_event(const SessionEvent& e);
    // sends what is queued (the reports, the guest's ask for the state); each frame
    void update(uint64_t now_us);
    // an event from another machine that changed this machine's state
    bool poll(ProgressEvent& out);

    const ProgressStats& stats() const { return stats_; }

private:
    static uint64_t key(uint16_t kind, uint32_t id) { return (static_cast<uint64_t>(kind) << 32) | id; }
    // merged into state_: true when it changed; false also when refused (counted)
    bool merge(const ProgressEvent& ev, bool& refused);
    void send_events(uint8_t to, uint32_t type, const std::vector<ProgressEvent>& events);
    void host_events(uint8_t from, const std::vector<ProgressEvent>& events);

    Session& session_;
    ProgressConfig config_;
    std::string error_;
    bool host_;
    bool synced_ = false;
    bool asked_ = false;
    uint32_t log_seen_ = 0;
    std::map<uint64_t, uint64_t> state_;
    std::vector<ProgressEvent> log_;
    std::vector<ProgressEvent> to_report_;  // a guest's: recorded, not yet sent
    std::deque<ProgressEvent> polled_;
    ProgressStats stats_;
};

}  // namespace rac::net
