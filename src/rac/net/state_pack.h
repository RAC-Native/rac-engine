#pragma once
// rac/net/state_pack.h - a small LZ codec for the state's pages (state_sync.h's packed blocks; docs/online.md 9.23).
//
// No dependency: the engine builds on hosts without zstd (the Wii U), and the pages are the EE's memory, word-aligned
// and full of zeros and repeats, where a plain LZ77 already gives 3-4 times (zstd -1 about 4). Byte-oriented, as LZ4's
// block format in spirit but its own (nothing reads LZ4 data with it):
//   a sequence: a token byte, the literals' count in its high nibble and the match's length - 4 in its low nibble (15:
//   more bytes follow, each added, 255 meaning another), the literals, then a u16 offset (little-endian, 1 .. 65535)
//   and the match's extra length bytes. The last sequence has literals only: it ends where the input ends.
// The unpacker checks every length against both buffers: a bad or hostile input gives false, never a read or write
// outside them.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac::net {

// `n` bytes of `in` packed, appended to `out`
void state_pack(const uint8_t* in, size_t n, std::vector<uint8_t>& out);
// `size` packed bytes unpacked into exactly `want` bytes at `out`; false when they do not give exactly that
bool state_unpack(const uint8_t* in, size_t size, uint8_t* out, size_t want);

}  // namespace rac::net
