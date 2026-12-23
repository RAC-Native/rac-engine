// rac/io/le_bytes.h - the PS2's little-endian numbers read from bytes, whatever the host's order (a big-endian host, the Wii U,
// reads a file's words through these where a little-endian one copies them as they are)
#pragma once

#include <cstddef>
#include <cstdint>

namespace rac::io {

inline std::uint32_t le32(const void* q) {
    const auto* p = static_cast<const std::uint8_t*>(q);
    return std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
}
inline std::int32_t le32s(const void* p) { return static_cast<std::int32_t>(le32(p)); }
inline std::uint16_t le16(const void* q) {
    const auto* p = static_cast<const std::uint8_t*>(q);
    return static_cast<std::uint16_t>(p[0] | p[1] << 8);
}
// ... and a word written as the PS2's bytes
inline void le_store32(void* q, std::uint32_t v) {
    auto* p = static_cast<std::uint8_t*>(q);
    p[0] = static_cast<std::uint8_t>(v);
    p[1] = static_cast<std::uint8_t>(v >> 8);
    p[2] = static_cast<std::uint8_t>(v >> 16);
    p[3] = static_cast<std::uint8_t>(v >> 24);
}

// a big-endian host (the Wii U): what a little-endian one writes as it lies is turned over to the PS2's order here
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define RAC_IO_HOST_BIG_ENDIAN 1
inline constexpr bool kHostBigEndian = true;
#else
#define RAC_IO_HOST_BIG_ENDIAN 0
inline constexpr bool kHostBigEndian = false;
#endif
// each whole 32-bit word of the n bytes at q reversed: host-order words to the PS2's and back (n's tail, under a word, left)
inline void swap_words32(void* q, std::size_t n) {
    auto* p = static_cast<std::uint8_t*>(q);
    for (std::size_t i = 0; i + 4 <= n; i += 4) {
        std::uint8_t t = p[i];
        p[i] = p[i + 3];
        p[i + 3] = t;
        t = p[i + 1];
        p[i + 1] = p[i + 2];
        p[i + 2] = t;
    }
}

}  // namespace rac::io
