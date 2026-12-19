#pragma once
// rac/net/pad_record.h - one player's input for one tick: the N0 pad record (docs/online-n0.md, docs/online.md 9.23).
//
// Lockstep (9.11) carries an opaque record per slot per tick; every game of the engine fills it the same way, so the
// record is the engine's. 15 bytes, little-endian, an idle pad all zeros:
//   [0..1]  the PS2 pad packet's two button bytes, inverted (pressed bits: the packet's are active-low)
//   [2..5]  the four stick bytes XOR 0x7f (a stick's signed distance from its centre 0x7f: idle is 0)
//   [6]     flags: kPadRecordNext / kPadRecordPrev (the PC's next / previous item), kPadRecordPresent (a player that is
//           in the game: a slot whose machine left gets zeros from the tick it chose, so its player leaves on every machine)
//   [7..14] four int16: look x, look y, aim x, aim y, each radians x 4096 rounded and clamped (the PC's direct mouse look)
// Made from rac1's net_play (make_record / apply_records, 2026-12-11) byte for byte, so RAC3 and Deadlocked fill the
// same record. Header plus pad_record.cpp; no allocation.
#include <cstddef>
#include <cstdint>

namespace rac::net {

inline constexpr size_t kPadRecordSize = 15;
inline constexpr uint8_t kPadRecordNext = 0x01;
inline constexpr uint8_t kPadRecordPrev = 0x02;
inline constexpr uint8_t kPadRecordPresent = 0x80;

struct PadRecord {
    uint8_t buttons[2] = {};  // pressed bits
    uint8_t sticks[4] = {};   // stick byte ^ 0x7f; as int8 the signed distance from the centre
    uint8_t flags = 0;
    int16_t look[4] = {};     // look x, look y, aim x, aim y (pad_record_quantise)
};

int16_t pad_record_quantise(float rad);    // clamp(lround(rad * 4096), -32768, 32767)
float pad_record_unquantise(int16_t q);    // q / 4096

void pad_record_encode(const PadRecord& r, uint8_t out[kPadRecordSize]);
PadRecord pad_record_decode(const uint8_t in[kPadRecordSize]);

// the PS2 pad packet (two active-low button bytes, four sticks 0..255 centred at 0x7f) <-> a record's buttons and sticks
void pad_record_from_packet(PadRecord& r, const uint8_t packet[6]);
void pad_record_to_packet(const PadRecord& r, uint8_t packet[6]);

inline bool pad_record_present(const uint8_t in[kPadRecordSize]) { return (in[6] & kPadRecordPresent) != 0; }

// several records played as one pad (rac1's co-pilot: everyone drives player 1 together): buttons and flags OR'd, each
// stick axis the one pushed furthest (a later record only when strictly further), look and aim summed and clamped
class PadRecordMerge {
public:
    void add(const uint8_t in[kPadRecordSize]);
    void finish(uint8_t out[kPadRecordSize]) const;

private:
    uint8_t r_[kPadRecordSize] = {};
    int32_t look_[4] = {};
};

}  // namespace rac::net
