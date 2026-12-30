// rac::net's records of a player the host goes on without (pad_late.h; docs/online.md 9.35).
#include "pad_late.h"

#include <algorithm>

namespace rac::net {

namespace {

constexpr uint8_t kItems = kPadRecordNext | kPadRecordPrev;
constexpr uint8_t kGames = static_cast<uint8_t>(~(kItems | kPadRecordPresent));  // (a game's own)

uint16_t buttons(const PadRecord& r) { return static_cast<uint16_t>(r.buttons[0] | r.buttons[1] << 8); }

}  // namespace

void PadLate::newest(const PadRecord& r) {
    const uint16_t down = buttons(r);
    for (int b = 0; b < 16; ++b) held_[b] = (down >> b & 1) == 0 ? 0 : static_cast<uint8_t>(std::min(held_[b] + 1, 255));
    shut_ &= down;  // (the player let go: the next press counts)
    last_ = r;
    age_ = 0;
}

// `r` with the buttons `down` and what is owed, as the stream gets it
void PadLate::give(PadRecord& r, uint16_t down) {
    const uint16_t again = owed_ & given_;  // (down in the stream: let go at this tick, pressed at the next)
    down = static_cast<uint16_t>(((down & ~shut_) | owed_) & ~again);
    owed_ = again;
    given_ = down;
    r.buttons[0] = static_cast<uint8_t>(down);
    r.buttons[1] = static_cast<uint8_t>(down >> 8);
    r.flags |= owed_flags_;
    owed_flags_ = 0;
    if (own_n_ != 0 && (r.flags & kGames) == 0) {
        r.flags |= own_[0];
        std::copy(own_ + 1, own_ + own_n_, own_);
        --own_n_;
    }
    if (looks_n_ == 0) return;
    for (int i = 0; i < 4; ++i) {
        int32_t sum = r.look[i];
        for (uint32_t k = 0; k < looks_n_; ++k) sum += looks_[k][i];
        r.look[i] = static_cast<int16_t>(std::clamp(sum, -32768, 32767));
    }
    looks_at_ = looks_n_ = 0;
}

void PadLate::in_time(uint8_t rec[kPadRecordSize]) {
    PadRecord r = pad_record_decode(rec);
    newest(r);
    give(r, buttons(r));
    pad_record_encode(r, rec);
}

void PadLate::too_late(const uint8_t rec[kPadRecordSize]) {
    const PadRecord r = pad_record_decode(rec);
    const uint16_t pressed = static_cast<uint16_t>(buttons(r) & ~buttons(last_));
    for (int b = 0; b < 16; ++b) {
        if (pressed >> b & 1) owed_for_[b] = 0;
        else if ((owed_ >> b & 1) != 0 && ++owed_for_[b] >= kLateTicks) owed_ &= static_cast<uint16_t>(~(1u << b));
    }
    owed_ |= pressed;
    if ((r.flags & kItems) != 0) {
        owed_flags_ |= r.flags & kItems;
        owed_flags_for_ = 0;
    } else if (owed_flags_ != 0 && ++owed_flags_for_ >= kLateTicks) {
        owed_flags_ = 0;
    }
    if (const uint8_t own = r.flags & kGames; own != 0 && own != (last_.flags & kGames)) {
        if (own_n_ == kOwn) {
            std::copy(own_ + 1, own_ + own_n_, own_);
            --own_n_;
        }
        own_[own_n_++] = own;
    }
    for (int i = 0; i < 4; ++i) looks_[looks_at_][i] = r.look[i];
    looks_at_ = (looks_at_ + 1) % kLateTicks;
    looks_n_ = std::min(looks_n_ + 1, kLateTicks);
    newest(r);
}

void PadLate::stand_in(uint8_t out[kPadRecordSize]) {
    ++age_;
    PadRecord r;
    r.flags = last_.flags & kPadRecordPresent;
    uint16_t down = 0;
    if (age_ <= kHoldTicks) {
        std::copy(std::begin(last_.sticks), std::end(last_.sticks), std::begin(r.sticks));
        for (int b = 0; b < 16; ++b) {
            const bool held = held_[b] >= kTapTicks || age_ <= kJitterTicks || held_[b] + age_ <= kTapTicks;
            if (held_[b] != 0 && held) down |= static_cast<uint16_t>(1u << b);
        }
    }
    shut_ |= static_cast<uint16_t>(buttons(last_) & ~down & ~owed_);
    give(r, down);
    pad_record_encode(r, out);
}

}  // namespace rac::net
