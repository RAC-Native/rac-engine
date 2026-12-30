#pragma once
// rac/net/lockstep.h - input synchronisation on a started Session (docs/online.md section 9.11; model 1 of section 5).
//
// Every machine runs the whole simulation; only the players' inputs travel. Each tick, every player's input record (a fixed
// size the game chooses: its pad record, section 4 item 2) is known on every machine before that tick is simulated, so a
// deterministic sim gives the same state everywhere.
//
//   - Inputs are delayed: what a machine submits now is for tick() + delay, which hides the round trip (ticks below the delay
//     are all-zero inputs, known to all).
//   - The host is the authority on the input stream: guests send their players' inputs to the host, the host completes each
//     tick (every member's inputs) and sends the complete ticks to every guest. A guest simulates only what the host sent; a
//     member who leaves gets zero inputs from the tick the host chose, so nobody stalls for good and everybody agrees.
//   - Inputs travel unreliable and redundant (every tick not yet acknowledged, in each message), acknowledged by tick.
//   - Desync detection: the game reports a hash of its state every checksum_interval ticks; the host compares them and every
//     machine is told of a mismatch (the tick and the member).
//
//   cfg: the session's Hello must carry the capability kCapabilityLockstep (protocol.h), required, before the session starts.
//   Lockstep ls(session, {input_size, delay});
//   each frame: ls.update(now);
//               if (ls.needs_input()) ls.submit(local inputs, by local index);
//               while (ls.advance(inputs)) { sim.step(inputs); if (ls.checksum_due(t)) ls.report_checksum(t, sim.hash()); }
#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "session.h"

namespace rac::net {

// What the host gives to the stream for the players of a machine it no longer waits for (LockstepConfig::wait_us, online.md
// 9.35). A Lockstep's records are opaque to it, so this is the game's: the pad record's is PadLateRecords (pad_late.h). Called on
// the host alone, for the guests' slots, each slot's records in the order of their ticks.
class LateRecords {
public:
    virtual ~LateRecords() = default;
    // the slot has a player of another machine from now on (at the start too)
    virtual void reset(size_t slot) = 0;
    // the player's own record of the tick being completed: it goes into the stream as this leaves it
    virtual void in_time(size_t slot, uint8_t* record) = 0;
    // the player's own record of a tick that was completed without it: it never goes into the stream, it only tells what the
    // player has done since
    virtual void too_late(size_t slot, const uint8_t* record) = 0;
    // the tick being completed has no record of the player: this one goes into the stream
    virtual void stand_in(size_t slot, uint8_t* record) = 0;
};

struct LockstepConfig {
    size_t input_size = 0;            // bytes per player per tick, 1 .. 255
    uint32_t delay = 3;               // ticks between a submit and the tick it is for
    uint32_t checksum_interval = 60;  // ticks between state hashes (0: none)
    uint32_t lead = 0;                // ticks of input that may be submitted ahead of tick() (0: delay); rollback's is more
    bool forward_early = true;        // host: also send each player's records as they come, before their tick is complete
    uint64_t tick_us = 16'667;        // the sim's tick (the shared clock's unit: clock_ticks)
    // drop-in (online.md 9.20; the session's SessionConfig::drop_in): the slots are at least `capacity` from the start (the
    // session's max_players), the same on every machine, so a member joining later fills free slots and every tick's records
    // keep their size. 0: the slots of the players at the start, as before (no drop-in)
    size_t capacity = 0;
    // the host, when a member joins: no tick from the join's tick T is completed until release() (the game hands the new
    // member its state at T meanwhile: the first form of 9.20). false: the stream goes on (the game catches the newcomer up)
    bool hold_on_join = true;
    // a room (online.md 9.21, free mode's F2): a lockstep over some of the session's members, several in one session (each
    // machine in one). 0: the session's own stream, every member (as before). Its messages carry the room's number (type
    // 23), so the rooms of one session never mix; between guests they pass through the session's host. Needs `capacity`
    // (the session's slots: a player keeps its slot in every room, the others' records are zeros).
    uint8_t room = 0;
    uint8_t room_host = kHostMember;     // the member that completes the room's ticks (its first)
    std::vector<uint8_t> room_members{};  // the members at the room's start, its host among them
    bool room_join = false;              // this machine enters the room running: it waits for the room host's slot event
    // the guests' lead follows the network (online.md 9.31): the host raises a guest's, a tick at a time up to this many, while
    // the stream keeps waiting for that guest's inputs, and lowers it again when they come early for long. The lead is only
    // when a machine's inputs are given: the stream and the simulation do not know of it. 0: always `lead`
    uint32_t max_lead = 0;
    // advance() sends what was submitted before it at once (online.md 9.31), for a game that submits and then advances in its
    // frame; false: at the next updates, as before (rollback's, which advances inside its update)
    bool send_at_once = false;
    // Opt in on both machines. The game negotiates a fresh nonzero link
    // generation before admission, even for a recycled slot in the same room.
    bool generations = false;
    // the host goes on without a guest that is late (online.md 9.35): when the host's simulation has waited this long for a
    // guest's records (half and then a quarter of it when that keeps happening), `late` gives them, for that tick and for each
    // one after it until the guest is back in step. Only for a guest the game named with may_go_on_without(). Every machine still
    // plays the same stream, the host's: the guest, when it hears the host again, has the ticks it missed to play (behind()).
    // A guest whose round trip is longer than its lead can never be in step: it is not waited for at all, and `late` makes its
    // records from the newest that came.
    // 0, or no `late`: the host waits for everybody, as before
    uint64_t wait_us = 0;
    LateRecords* late = nullptr;  // (it outlives the Lockstep)
    // (with wait_us) nothing is kept for ever: a guest that is this many ticks behind the host, or has not acknowledged that
    // many, leaves the stream as if its machine had left. In the session's own stream the host also removes it from the session
    // (Reason::kLeftBehind; it may join again). A room's host tells its game (poll_left_behind)
    uint32_t most_behind = 600;
};

// a member's slots joined the stream at `tick` (drop-in): its records are zeros before it, its own from it, on every machine
struct SlotEvent {
    uint32_t tick = 0;
    uint8_t member = kNoMember;
    std::vector<uint8_t> slots;
};

struct LockstepStats {
    uint64_t stalls = 0;           // advance() calls that had to wait for inputs
    uint64_t messages_sent = 0;
    uint64_t messages_received = 0;
    uint64_t checksums_refused = 0;  // a host's: guests' reports for a tick out of reach, or a second one for the same tick
    uint64_t gone_on = 0;            // a host's: the times it went on without a guest (wait_us), and the ticks it completed so
    uint64_t stood_in = 0;           // (a tick counted once for each guest missing from it)
    uint64_t left_behind = 0;        // a host's: the guests that left because they were too far behind (most_behind)
};

class Lockstep {
public:
    // on a session that has started (its table is final). A dedicated host (no local player) only completes and relays the
    // guests' ticks, and compares their hashes among themselves.
    Lockstep(Session& session, LockstepConfig config);
    bool valid() const { return error_.empty(); }
    const std::string& error() const { return error_; }

    uint32_t tick() const { return tick_; }              // the next tick advance() gives
    uint32_t lead() const { return lead_; }              // ticks of input given ahead of tick() now (max_lead: it changes)
    uint32_t input_tick() const { return input_tick_; }  // the tick the next submit() is for
    bool needs_input() const { return !awaiting_ && !local_slots_.empty() && input_tick_ <= tick_ + lead_; }
    size_t slot_count() const { return slots_; }         // inputs are slot_count() * input_size bytes, by slot

    // this machine's players' inputs for input_tick(): local_count() records of input_size, by local index
    // (once a tick; with max_lead, while needs_input(): a lead that grew asks for one more)
    bool submit(const void* inputs);
    size_t local_count() const { return local_slots_.size(); }
    const std::vector<uint8_t>& local_slots() const { return local_slots_; }  // this machine's slots, by local index

    // every player's inputs for tick(), then the next tick; false when they are not all known yet
    bool advance(std::vector<uint8_t>& inputs);
    // a record known here for a tick not yet complete (the host's own and its guests'; on a guest, what the host forwarded
    // early): rollback's better prediction. Never a confirmation: advance() alone gives those.
    const uint8_t* early(uint32_t tick, size_t slot) const;

    bool checksum_due(uint32_t tick) const { return config_.checksum_interval && tick % config_.checksum_interval == 0; }
    void report_checksum(uint32_t tick, uint64_t hash);
    // a mismatch the host found: the tick and the member whose hash differed from the host's
    bool poll_desync(uint32_t& tick, uint8_t& member);

    // drop-in (online.md 9.20). Every machine (the new member too) gets one event per join: from its tick T the member's
    // slots carry its records. The host then holds the stream at T (hold_on_join): holding() once its own sim reached T,
    // until release(), after the game handed the new member its state at T. A machine that joined running is waiting()
    // until its event (no input, no tick) and then starts at T.
    bool poll_slot_event(SlotEvent& out);
    bool waiting() const { return awaiting_; }
    bool holding() const { return host_ && hold_from_ != kNoHold && tick_ == hold_from_; }
    void release();
    // out of sync (online.md 9.29): the host stops the stream at T, the first tick not complete, and every machine is told
    // (poll_resync). Each simulates up to T; there the host holds (holding()), its game gives the others its state as a
    // drop-in's (state_sync.h), and release() lets the stream go on from the same state everywhere. Reports of ticks before
    // T are dropped from then on. false: not the host, no player here (a dedicated host has no state), or already holding
    bool resync();
    bool poll_resync(uint32_t& tick);
    // the host: the members to give the state to at the last resync's tick (in the stream before it and still here: a
    // newcomer joining at that very tick gets its own)
    std::vector<uint8_t> resync_members() const;
    // a room's host (room != 0): a member enters the room running (as a drop-in: its slots from the first tick not complete,
    // held there with hold_on_join until release(), the game handing it the room's state); a member leaves the room (zeros
    // from its first missing tick, as a member leaving the session). The moving member makes a new Lockstep for the room it
    // enters (room_join) and drops the old one. false: not the room's host, or nothing to do
    bool admit(uint8_t member);
    void bind_generation(uint8_t member, uint64_t generation);
    uint64_t generation(uint8_t member) const;
    // Generation-bound streams can also evict from room zero without
    // ending the session. The caller decides when to release the hold.
    bool dismiss(uint8_t member);
    uint8_t room() const { return config_.room; }
    // going on without a guest that is late (LockstepConfig::wait_us). The host: may the stream go on without `member`? Its
    // machine must be able to play ticks faster than they pass, or it would stay behind: the game knows by a capability of the
    // handshake (kCapabilityCatchUp). false until told, so an older build is waited for as before
    void may_go_on_without(uint8_t member, bool yes);
    // the host: every tick before `tick` waits for everybody, as before (a level's load and the moments after it: each machine
    // takes its own time there, and nobody is late). After a join or a resync the Lockstep does it itself, for a second
    void wait_for_all(uint32_t tick) { all_before_ = std::max(all_before_, tick); }
    // the host: the stream goes on without it now: nothing is heard of it, or it is catching up. Not one that plays along from
    // far away, though its records are late too
    bool gone_on_without(uint8_t member) const;
    // a room's host: a member taken out of the room because it was too far behind (LockstepConfig::most_behind). The game tells
    // that machine, which gets nothing more of this stream: it may enter again (admit)
    bool poll_left_behind(uint8_t& member);
    // a guest the host went on without: the ticks it has to play now, as fast as it can and undrawn but for the last, to be in
    // step again (0: it is). Until then what its player does is felt at once, and seen when it gets there. Counted to where the
    // host is, as far as this machine knows: advance() may have none to give for a moment
    uint32_t behind() const { return catching_up_ && !session_.ended() ? std::max(complete_upto_, host_at_) - tick_ : 0; }

    // The session's clock, in ticks since the start (fractional): the host's, which it sends ten times a second; a guest's
    // is the host's plus half the round trip, smoothed. Every machine aims to simulate tick N at clock N (Rollback::steps).
    double clock_ticks(uint64_t now_us) const;
    bool clock_synced() const { return host_ || clock_samples_ > 0; }

    // the session's update; its events that are not lockstep's come out of poll()
    void update(uint64_t now_us);
    bool poll(SessionEvent& out);

    const LockstepStats& stats() const { return stats_; }

private:
    std::map<uint8_t, uint64_t> generations_;
    static constexpr uint32_t kNoHold = 0xffffffffu;
    struct Remote {         // the host's view of a guest
        uint8_t member;
        uint32_t from = 0;                    // ticks before it: zero inputs (a member that joined running: its tick T)
        std::vector<uint8_t> slots;            // its slots, by local index
        std::map<uint32_t, std::vector<uint8_t>> inputs;  // by tick: its players' records
        uint32_t next_needed;                 // the first tick of its inputs not yet here
        uint32_t acked;                       // the first complete tick it does not have
        uint32_t next_checksum = 0;           // the first tick it has not reported a hash for (they come in order, once each)
        // its lead (max_lead; pace_remotes)
        uint32_t lead = 0;
        uint64_t late_since = 0;              // the stream waits for its inputs from this time (0: it does not)
        uint64_t late_at = 0;                 // the last time counted
        uint32_t late = 0;                    // the times it did in this window, and the windows with one (bit 0: the last)
        uint32_t late_windows = 0;
        uint64_t window_from = 0, quiet_from = 0;
        uint64_t quiet_for = 0;               // how long a quiet spell lowers the lead: longer each time that was too soon
        uint64_t lowered_at = 0;
        bool gone = false;
        uint32_t gone_from = 0;               // ticks from here: zero inputs
        // (wait_us; go_on_without) kInStep: its records come in time, or are waited for a moment. kWithout: nothing is heard of
        // it, or it is catching up. kFar: it plays each tick as it gets it, but its round trip is longer than its lead: never
        // waited for. kWaitedFor: once, for one that does not catch up by itself
        enum class Pace : uint8_t { kInStep, kWithout, kFar, kWaitedFor };
        Pace pace = Pace::kInStep;
        bool heard = false;                   // one of its records came, `newest` the last of them, at heard_at
        uint32_t newest = 0;
        uint64_t heard_at = 0;
        uint32_t backlog = 0;                 // the ticks it had got and not played when it sent that one
        uint64_t back_at = 0;                 // kWithout: since when it gains nothing (0: not known), and how late it was then
        int32_t back_late = 0;
        uint64_t level_at = 0;                // since when it has played all there is, its records late all the same, and how late
        int32_t level_late = 0;
        uint64_t tried_at = 0;                // the last short wait to put it in step, and how long until the next one
        uint64_t try_every = 0;
        uint64_t waited_from = 0;             // kWaitedFor: since when, and for how long at most
        uint64_t waited_most = 0;
        uint64_t slow_at = 0;                 // the last time it was waited for because it did not catch up
        uint32_t in_time = 0;                 // kFar: its records that came in time, in a row
        uint64_t gone_at = 0;                 // the last time the stream went on without it, and how many before it, close together
        uint32_t gone_before = 0;
        // (weigh_waits: what it costs the others)
        uint64_t lacks_from = 0;              // the host's simulation waits for its record since then (0: it does not)
        uint64_t weighed_at = 0, waited = 0;  // this window's start, and the time waited in it
        uint32_t backlogs = 0, backlogs_n = 0;  // the sum of its backlogs in it, and how many
        uint32_t heavy = 0;                   // the windows in a row in which it cost too much
        // (trip_us: a member the session measures no round trip to, in a room hosted by a guest)
        uint64_t trip = 0;                    // how long a new tick takes to be acknowledged, smoothed, less a tick
        uint32_t trip_tick = 0;               // the ticks before this one were sent; when it was the last of them
        uint64_t trip_from = 0;               // (0: that is acknowledged, or not to be measured)
        // (send_many: more ticks to send than a message holds)
        uint32_t sent_upto = 0;               // the first tick never sent to it, or not since everything was sent again
        uint64_t message_at = 0;              // its last message
        uint64_t acked_at = 0;                // the last time `acked` moved, or everything was sent again
        uint64_t more_at = 0, first_at = 0;   // the last time it got more messages than one, and the ticks from `acked`
        uint32_t more = 0;                    // how many it may still get
    };
    void on_message(const SessionEvent& e);
    uint8_t host_member() const { return config_.room == 0 ? kHostMember : config_.room_host; }
    bool send_(uint8_t to, Channel channel, uint32_t type, const void* data, size_t size);  // (a room's: wrapped)
    bool send_all(Channel channel, uint32_t type, const void* data, size_t size);
    void host_complete(bool needed = false);
    void go_on_without();
    bool waits_for(Remote& rm);
    void gone_without(Remote& rm);
    void wait_once(Remote& rm, int32_t late);
    void weigh_waits();
    void leave_behind(Remote& rm);
    void drop_left_behind();
    bool named(uint8_t member) const { return std::find(may_go_on_.begin(), may_go_on_.end(), member) != may_go_on_.end(); }
    uint32_t lead_of(const Remote& rm) const { return rm.lead != 0 ? rm.lead : config_.lead; }
    uint64_t trip_us(const Remote& rm) const;
    bool in_reach(const Remote& rm) const;
    bool goes_on() const { return host_ && config_.wait_us != 0 && config_.late != nullptr; }
    void send_inputs();
    void send_ticks(Remote& rm, uint32_t first, uint32_t count);
    void send_many(Remote& rm, uint32_t room);
    uint64_t send_signature() const;
    void trim();
    void pace_remotes(bool waiting);

    Session& session_;
    LockstepConfig config_;
    std::string error_;
    bool host_;
    size_t slots_ = 0;
    std::vector<uint8_t> local_slots_;
    uint32_t tick_ = 0;
    uint32_t input_tick_ = 0;
    uint32_t lead_ = 0;
    std::map<uint32_t, std::vector<uint8_t>> complete_;  // ticks whose every input is known
    uint32_t complete_upto_ = 0;                         // the first tick not complete here
    std::map<uint32_t, std::vector<uint8_t>> own_;       // this machine's submitted records (a guest's: until acked)
    struct Early {
        uint64_t mask = 0;                                // the slots known
        std::vector<uint8_t> records;                     // slot_count() records
    };
    std::map<uint32_t, Early> early_;                    // a guest's: records the host forwarded early, by tick
    std::vector<int> slot_remote_;                       // the host's: by slot, the index in remotes_ (-1: local)
    uint64_t start_us_ = 0, last_clock_sent_ = 0, now_ = 0;
    uint64_t last_sent_sig_ = 0, last_sent_us_ = 0;  // (the input messages' last send: send_inputs, kResendEveryUs)
    bool sent_once_ = false;
    bool started_ = false;
    double clock_offset_ = 0;                            // a guest's: the host's clock minus its own, in ticks
    uint64_t clock_samples_ = 0;
    void send_early();
    uint32_t host_acked_ = 0;                            // a guest: the first tick of its inputs the host lacks
    bool catching_up_ = false;                           // a guest: the host completed ticks without it (behind), and the
    uint32_t host_at_ = 0;                               // first one it had not completed when it last said so
    std::vector<Remote> remotes_;                        // the host's
    std::map<uint32_t, uint64_t> host_hashes_;
    std::map<uint32_t, std::map<uint8_t, uint64_t>> guest_hashes_;  // tick -> member -> its hash
    std::deque<std::pair<uint32_t, uint8_t>> desyncs_;
    void member_joined(uint8_t member);
    void resync_from(uint32_t tick);
    std::vector<uint8_t> slot_added_body(uint32_t tick, uint8_t member, const std::vector<uint8_t>& slots) const;
    bool awaiting_ = false;                              // joined running: until the host's slot event for this machine
    uint32_t hold_from_ = kNoHold;                       // the host's: no tick completed from here until release()
    uint32_t all_before_ = 0;                            // the host's: no tick before it is completed without a guest (wait_for_all)
    uint64_t waits_from_ = 0;                            // the host's: its simulation waits for tick_ since then (0: it does not)
    std::vector<uint8_t> may_go_on_;                     // the host's: the members named with may_go_on_without()
    std::deque<uint8_t> left_behind_;                    // a room's host: poll_left_behind()
    uint32_t resync_tick_ = 0;                           // the last resync's tick: older hashes are not compared
    std::deque<uint32_t> resyncs_;
    struct Joiner {                                      // the host's: a newcomer told its tick until its inputs come
        uint8_t member;
        uint32_t tick;
        std::vector<uint8_t> slots;
        uint64_t last_sent;
    };
    std::vector<Joiner> joiners_;
    std::vector<std::pair<uint32_t, uint8_t>> slot_seen_;  // (tick, member) events given (the host repeats a newcomer's)
    std::deque<SlotEvent> slot_events_;
    std::deque<SessionEvent> events_;
    LockstepStats stats_;
};

}  // namespace rac::net
