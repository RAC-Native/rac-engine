#pragma once

#include <rac/core/players.h>
#include <cstdint>

namespace rac::net {

// Driven exclusively by ordered events and simulation ticks. The owner of
// the stream authenticates the voter and supplies the admitted player mask.
// Every change of identity (even reusing a slot) invalidates the question.
class Consent {
public:
    enum class Result { idle, waiting, declined, expired, changed, unanimous };

    bool propose(uint64_t serial, uint32_t tick, uint32_t duration, PlayerId author, uint32_t participants) {
        const auto first = bit(author);
        if (serial_ || !serial || !duration || !(participants & first)) return false;
        serial_ = serial;
        started_ = tick;
        duration_ = duration;
        required_ = participants;
        agreed_ = first;
        return true;
    }

    bool answer(uint64_t serial, PlayerId player, bool accept) {
        const auto voter = bit(player);
        if (!serial_ || serial != serial_ || !(required_ & voter)) return false;
        if (accept) agreed_ |= voter;
        else declined_ = true;
        return true;
    }

    // Once after all events for this tick. A rejection takes precedence over
    // the last approval. A terminal result can only be consumed once.
    Result advance(uint32_t tick, uint32_t participants) {
        if (!serial_) return Result::idle;
        Result result = Result::waiting;
        if (participants != required_) result = Result::changed;
        else if (tick - started_ >= duration_) result = Result::expired;
        else if (declined_) result = Result::declined;
        else if (agreed_ == required_) result = Result::unanimous;
        if (result != Result::waiting) *this = {};
        return result;
    }

    uint64_t serial() const { return serial_; }
    uint32_t required() const { return required_; }
    uint32_t agreed() const { return agreed_; }
    static constexpr uint32_t bit(PlayerId p) {
        return index(p) < kPlayersMaskBits ? uint32_t{1} << index(p) : 0;
    }

private:
    uint64_t serial_ = 0;
    uint32_t started_ = 0, duration_ = 0, required_ = 0, agreed_ = 0;
    bool declined_ = false;
};

}  // namespace rac::net
