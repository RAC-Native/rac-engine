// rac::net's pad record (pad_record.h; docs/online-n0.md, docs/online.md 9.23).
#include "pad_record.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace rac::net {

namespace {

void put16(uint8_t* p, int16_t v) {
    const uint16_t u = static_cast<uint16_t>(v);
    p[0] = static_cast<uint8_t>(u);
    p[1] = static_cast<uint8_t>(u >> 8);
}
int16_t get16(const uint8_t* p) { return static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8))); }

}  // namespace

int16_t pad_record_quantise(float rad) { return static_cast<int16_t>(std::clamp(std::lround(rad * 4096.0f), -32768L, 32767L)); }
float pad_record_unquantise(int16_t q) { return static_cast<float>(q) / 4096.0f; }

void pad_record_encode(const PadRecord& r, uint8_t out[kPadRecordSize]) {
    out[0] = r.buttons[0];
    out[1] = r.buttons[1];
    for (int i = 0; i < 4; ++i) out[2 + i] = r.sticks[i];
    out[6] = r.flags;
    for (int i = 0; i < 4; ++i) put16(out + 7 + 2 * i, r.look[i]);
}

PadRecord pad_record_decode(const uint8_t in[kPadRecordSize]) {
    PadRecord r;
    r.buttons[0] = in[0];
    r.buttons[1] = in[1];
    for (int i = 0; i < 4; ++i) r.sticks[i] = in[2 + i];
    r.flags = in[6];
    for (int i = 0; i < 4; ++i) r.look[i] = get16(in + 7 + 2 * i);
    return r;
}

void pad_record_from_packet(PadRecord& r, const uint8_t packet[6]) {
    r.buttons[0] = static_cast<uint8_t>(~packet[0]);
    r.buttons[1] = static_cast<uint8_t>(~packet[1]);
    for (int i = 0; i < 4; ++i) r.sticks[i] = static_cast<uint8_t>(packet[2 + i] ^ 0x7f);
}

void pad_record_to_packet(const PadRecord& r, uint8_t packet[6]) {
    packet[0] = static_cast<uint8_t>(~r.buttons[0]);
    packet[1] = static_cast<uint8_t>(~r.buttons[1]);
    for (int i = 0; i < 4; ++i) packet[2 + i] = static_cast<uint8_t>(r.sticks[i] ^ 0x7f);
}

void PadRecordMerge::add(const uint8_t in[kPadRecordSize]) {
    r_[0] |= in[0];
    r_[1] |= in[1];
    r_[6] |= in[6];
    for (int i = 0; i < 4; ++i) {
        if (std::abs(static_cast<int8_t>(in[2 + i])) > std::abs(static_cast<int8_t>(r_[2 + i]))) r_[2 + i] = in[2 + i];
        look_[i] += get16(in + 7 + 2 * i);
    }
}

void PadRecordMerge::finish(uint8_t out[kPadRecordSize]) const {
    for (size_t i = 0; i < 7; ++i) out[i] = r_[i];
    for (int i = 0; i < 4; ++i) put16(out + 7 + 2 * i, static_cast<int16_t>(std::clamp<int32_t>(look_[i], -32768, 32767)));
}

}  // namespace rac::net
