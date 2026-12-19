// rac/net/pad_record.h: the record is rac1's (net_play's make_record / make_record_of_packet / apply_records, 2026-12-11)
// byte for byte. Rac1's code is copied here as the reference; random packets, flags and looks give the same bytes; decode
// undoes encode; the packet round-trips; the co-pilot merge equals rac1's loop (furthest stick, OR'd bits, clamped sums).
#include <rac/net/pad_record.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <random>

#include "check.h"

using namespace rac::net;

namespace {

// --- rac1's, as it was (src/game/net/net_play.cpp at 3ddcf8c) ---
int16_t ref_quantise(float rad) { return static_cast<int16_t>(std::clamp(std::lround(rad * 4096.0f), -32768L, 32767L)); }
void ref_put16(uint8_t* p, int16_t v) {
    const uint16_t u = static_cast<uint16_t>(v);
    p[0] = static_cast<uint8_t>(u);
    p[1] = static_cast<uint8_t>(u >> 8);
}
int16_t ref_get16(const uint8_t* p) { return static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8))); }
void ref_make_record(uint8_t* r, const uint8_t pk[6], bool next, bool prev, bool heroes, const float look[4]) {
    std::memset(r, 0, kPadRecordSize);
    r[0] = static_cast<uint8_t>(~pk[0]);
    r[1] = static_cast<uint8_t>(~pk[1]);
    for (int i = 0; i < 4; ++i) r[2 + i] = static_cast<uint8_t>(pk[2 + i] ^ 0x7f);
    r[6] = static_cast<uint8_t>((next ? 1 : 0) | (prev ? 2 : 0));
    if (heroes) r[6] |= 0x80;
    for (int i = 0; i < 4; ++i) ref_put16(r + 7 + 2 * i, ref_quantise(look[i]));
}
void ref_merge(const uint8_t* all, size_t n, uint8_t out[kPadRecordSize]) {
    uint8_t r[kPadRecordSize] = {};
    int32_t look[4] = {};
    for (size_t s = 0; s < n; ++s) {
        const uint8_t* x = all + s * kPadRecordSize;
        r[0] |= x[0];
        r[1] |= x[1];
        r[6] |= x[6];
        for (int i = 0; i < 4; ++i) {
            if (std::abs(static_cast<int8_t>(x[2 + i])) > std::abs(static_cast<int8_t>(r[2 + i]))) r[2 + i] = x[2 + i];
            look[i] += ref_get16(x + 7 + 2 * i);
        }
    }
    std::memcpy(out, r, 7);
    for (int i = 0; i < 4; ++i) ref_put16(out + 7 + 2 * i, static_cast<int16_t>(std::clamp<int32_t>(look[i], -32768, 32767)));
}

}  // namespace

int main() {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> rad(-10.0f, 10.0f);
    uint8_t idle[kPadRecordSize];
    {
        PadRecord r;
        const uint8_t pk[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
        pad_record_from_packet(r, pk);
        pad_record_encode(r, idle);
        for (uint8_t b : idle) CHECK(b == 0);  // (an idle pad is zeros)
    }
    for (int t = 0; t < 20000; ++t) {
        uint8_t pk[6];
        for (uint8_t& b : pk) b = static_cast<uint8_t>(rng());
        const bool next = rng() & 1, prev = rng() & 1, heroes = rng() & 1;
        float look[4];
        for (float& l : look) l = t % 7 == 0 ? rad(rng) * 1000.0f : rad(rng);  // (some past the clamp)
        uint8_t want[kPadRecordSize], got[kPadRecordSize];
        ref_make_record(want, pk, next, prev, heroes, look);
        PadRecord r;
        pad_record_from_packet(r, pk);
        r.flags = static_cast<uint8_t>((next ? kPadRecordNext : 0) | (prev ? kPadRecordPrev : 0) | (heroes ? kPadRecordPresent : 0));
        for (int i = 0; i < 4; ++i) r.look[i] = pad_record_quantise(look[i]);
        pad_record_encode(r, got);
        CHECK(std::memcmp(want, got, kPadRecordSize) == 0);
        CHECK(pad_record_present(got) == heroes);
        const PadRecord back = pad_record_decode(got);
        uint8_t again[kPadRecordSize];
        pad_record_encode(back, again);
        CHECK(std::memcmp(got, again, kPadRecordSize) == 0);
        uint8_t pk2[6];
        pad_record_to_packet(back, pk2);
        CHECK(std::memcmp(pk, pk2, 6) == 0);
        for (int i = 0; i < 4; ++i) CHECK(pad_record_unquantise(back.look[i]) == static_cast<float>(back.look[i]) / 4096.0f);
    }
    for (int t = 0; t < 5000; ++t) {
        const size_t n = 1 + rng() % 8;
        uint8_t all[8 * kPadRecordSize];
        for (size_t i = 0; i < n * kPadRecordSize; ++i) all[i] = static_cast<uint8_t>(rng());
        uint8_t want[kPadRecordSize], got[kPadRecordSize];
        ref_merge(all, n, want);
        PadRecordMerge m;
        for (size_t s = 0; s < n; ++s) m.add(all + s * kPadRecordSize);
        m.finish(got);
        CHECK(std::memcmp(want, got, kPadRecordSize) == 0);
    }
    return finish("pad_record");
}
