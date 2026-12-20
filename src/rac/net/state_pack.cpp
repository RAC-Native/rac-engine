// rac::net's codec for the state's pages (state_pack.h).
#include "state_pack.h"

#include <cstring>

namespace rac::net {

namespace {
constexpr size_t kMinMatch = 4;
constexpr size_t kMaxOffset = 65535;
constexpr int kHashBits = 13;

uint32_t read32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
uint32_t hash4(uint32_t v) { return (v * 2654435761u) >> (32 - kHashBits); }

void put_length(std::vector<uint8_t>& out, size_t extra) {  // (the part of a length past its nibble's 15)
    while (extra >= 255) {
        out.push_back(255);
        extra -= 255;
    }
    out.push_back(static_cast<uint8_t>(extra));
}

void put_sequence(std::vector<uint8_t>& out, const uint8_t* lit, size_t nlit, size_t offset, size_t match) {
    const size_t ml = match != 0 ? match - kMinMatch : 0;
    out.push_back(static_cast<uint8_t>((nlit < 15 ? nlit : 15) << 4 | (match != 0 ? (ml < 15 ? ml : 15) : 0)));
    if (nlit >= 15) put_length(out, nlit - 15);
    out.insert(out.end(), lit, lit + nlit);
    if (match == 0) return;
    out.push_back(static_cast<uint8_t>(offset));
    out.push_back(static_cast<uint8_t>(offset >> 8));
    if (ml >= 15) put_length(out, ml - 15);
}

// a length's extra bytes read at in[at..size): added to `len`; false past the end
bool get_length(const uint8_t* in, size_t size, size_t& at, size_t& len) {
    for (;;) {
        if (at >= size) return false;
        const uint8_t b = in[at++];
        len += b;
        if (b != 255) return true;
    }
}
}  // namespace

void state_pack(const uint8_t* in, size_t n, std::vector<uint8_t>& out) {
    std::vector<uint32_t> table(size_t{1} << kHashBits, 0);  // (each hash's last position + 1, 0 none)
    size_t i = 0, lit = 0;
    // (a match needs kMinMatch bytes, and the last sequence is literals: the search stops kMinMatch before the end)
    while (n >= kMinMatch && i + kMinMatch <= n) {
        const uint32_t v = read32(in + i);
        const uint32_t h = hash4(v);
        const size_t cand = table[h];
        table[h] = static_cast<uint32_t>(i + 1);
        if (cand != 0 && i - (cand - 1) <= kMaxOffset && read32(in + cand - 1) == v) {
            const size_t from = cand - 1;
            size_t len = kMinMatch;
            while (i + len < n && in[from + len] == in[i + len]) ++len;
            put_sequence(out, in + lit, i - lit, i - from, len);
            // (the positions inside the match hashed too, a few: repeats of a word find themselves)
            for (size_t k = i + 1; k + kMinMatch <= n && k < i + len; k += (len > 64 ? 16 : 1))
                table[hash4(read32(in + k))] = static_cast<uint32_t>(k + 1);
            i += len;
            lit = i;
            continue;
        }
        ++i;
    }
    put_sequence(out, in + lit, n - lit, 0, 0);
}

bool state_unpack(const uint8_t* in, size_t size, uint8_t* out, size_t want) {
    size_t at = 0, o = 0;
    while (at < size) {
        const uint8_t token = in[at++];
        size_t nlit = token >> 4;
        if (nlit == 15 && !get_length(in, size, at, nlit)) return false;
        if (nlit > size - at || nlit > want - o) return false;
        std::memcpy(out + o, in + at, nlit);
        at += nlit;
        o += nlit;
        if (at == size) return (token & 15) == 0 && o == want;  // (the last sequence: literals only)
        if (size - at < 2) return false;
        const size_t offset = static_cast<size_t>(in[at]) | static_cast<size_t>(in[at + 1]) << 8;
        at += 2;
        size_t len = token & 15;
        if (len == 15 && !get_length(in, size, at, len)) return false;
        len += kMinMatch;
        if (offset == 0 || offset > o || len > want - o) return false;
        const uint8_t* from = out + o - offset;
        for (size_t k = 0; k < len; ++k) out[o + k] = from[k];  // (byte by byte: a match may overlap what it writes)
        o += len;
    }
    return o == want && size != 0;
}

}  // namespace rac::net
