#pragma once
// rac/net/pad_late.h - the pad records a host gives for a player it goes on without (LockstepConfig::wait_us, docs/online.md 9.35).
//
// What the player's machine did not send in time is guessed from its newest record, and never so that a press counts twice:
//   - the sticks stay where they were for kHoldTicks (0.25 s), then the pad is let go and the hero stands still;
//   - so do the buttons held for long. One pressed less than kTapTicks before is a tap: it is let go when a tap would end;
//   - a button let go that way while the player still held it stays up until the player lets go of it too: no second press;
//   - a press the player made in a tick already given without it is given at the next one, once, if it is not older than
//     kLateTicks: else a tap shorter than the gap would never have happened. The next / previous item and the mouse's movement
//     are carried in the same way;
//   - the flags' bits 2..6, a game's own, are 0 in a record made here. A value that came too late (one the record before it had
//     not) is given at the next one, once, however old it is; of more than kOwn waiting the oldest are lost.
// A player whose round trip is longer than the lead is always late, by about the same: every record of theirs comes through
// too_late(), one a tick on average, some ticks none and some two. Up to kJitterTicks without one nothing is let go, so what they
// hold stays held.
// Of a player who is never late the records go through unchanged.
#include <vector>

#include "lockstep.h"
#include "pad_record.h"

namespace rac::net {

// one player's
class PadLate {
public:
    static constexpr uint32_t kHoldTicks = 15, kTapTicks = 12, kLateTicks = 15, kJitterTicks = 4;
    static constexpr size_t kOwn = 4;

    void in_time(uint8_t rec[kPadRecordSize]);
    void too_late(const uint8_t rec[kPadRecordSize]);
    void stand_in(uint8_t out[kPadRecordSize]);

private:
    void newest(const PadRecord& r);
    void give(PadRecord& r, uint16_t down);

    PadRecord last_{};               // the player's newest record
    uint8_t held_[16] = {};          // by button: the player's records in a row that have it down (up to 255)
    uint32_t age_ = 0;               // the ticks given since the newest record came
    uint16_t given_ = 0;             // the buttons down in the last record given
    uint16_t shut_ = 0;              // let go here while the player held them
    // of the records that came too late: the presses not given yet and how many records ago each was, the item flags, the looks
    uint16_t owed_ = 0;
    uint8_t owed_for_[16] = {};
    uint8_t owed_flags_ = 0, owed_flags_for_ = 0;
    uint8_t own_[kOwn] = {};         // the game's own values not given yet, the oldest first
    size_t own_n_ = 0;
    int16_t looks_[kLateTicks][4] = {};
    uint32_t looks_at_ = 0, looks_n_ = 0;
};

class PadLateRecords : public LateRecords {
public:
    void reset(size_t slot) override { at(slot) = PadLate(); }
    void in_time(size_t slot, uint8_t* record) override { at(slot).in_time(record); }
    void too_late(size_t slot, const uint8_t* record) override { at(slot).too_late(record); }
    void stand_in(size_t slot, uint8_t* record) override { at(slot).stand_in(record); }

private:
    PadLate& at(size_t slot) {
        if (slot >= slots_.size()) slots_.resize(slot + 1);
        return slots_[slot];
    }
    std::vector<PadLate> slots_;
};

}  // namespace rac::net
