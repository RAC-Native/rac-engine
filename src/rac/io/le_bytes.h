// rac/io/le_bytes.h - the PS2's little-endian numbers read from bytes, whatever the host's order (a big-endian host, the Wii U,
// reads a file's words through these where a little-endian one copies them as they are)
#pragma once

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

}  // namespace rac::io
