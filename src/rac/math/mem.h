#pragma once
// rac/math/mem.h: the games' fills and copies of EE memory, by EE address (docs/shared-math.md). The originals' loops test their count at
// the end: a count of 0 still does one step, but in mem_copy from RAC2 on.
#include <rac/ps2/ee_memory.h>

#include <cstdint>

namespace RAC_PS2_NS::math {

namespace detail {
struct Quad {
    uint64_t lo, hi;
};
inline Quad load_quad(uint32_t a) { return Quad{ee_read<uint64_t>(a & ~15u), ee_read<uint64_t>((a & ~15u) + 8)}; }
inline void store_quad(uint32_t a, const Quad& q) { ee_write<uint64_t>(a & ~15u, q.lo), ee_write<uint64_t>((a & ~15u) + 8, q.hi); }
template <class T>
inline void copy_each(uint32_t dst, uint32_t src, uint32_t end) {
    do {
        ee_write<T>(dst, ee_read<T>(src));
        dst += sizeof(T), src += sizeof(T);
    } while (dst != end);
}
}  // namespace detail

inline void mem_fill32(uint32_t dst, uint32_t value, int32_t n) {
    do ee_write<uint32_t>(dst, value), dst += 4, n -= 4;
    while (n > 0);
}
inline void mem_clear128(uint32_t dst, int32_t n) {
    do detail::store_quad(dst, {0, 0}), dst += 16, n -= 16;
    while (n > 0);
}
inline void mem_copy128(uint32_t dst, uint32_t src, int32_t n) {
    do detail::store_quad(dst, detail::load_quad(src)), dst += 16, src += 16, n -= 16;
    while (n > 0);
}
inline void mem_copy128_down(uint32_t dst, uint32_t src, int32_t n) {  // (from the end: a block moved up over itself)
    dst += static_cast<uint32_t>(n), src += static_cast<uint32_t>(n);
    do dst -= 16, src -= 16, detail::store_quad(dst, detail::load_quad(src)), n -= 16;
    while (n > 0);
}
inline void mem_or128(uint32_t dst, uint32_t a, uint32_t b, int32_t n) {
    do {
        const detail::Quad p = detail::load_quad(a), q = detail::load_quad(b);
        detail::store_quad(dst, {p.lo | q.lo, p.hi | q.hi});
        dst += 16, a += 16, b += 16, n -= 16;
    } while (n > 0);
}
// n bytes by the widest unit the addresses and the end allow: 16, 4 or 1 (RAC1's with n 0 runs away: not called so)
inline void mem_copy_do_while(uint32_t dst, uint32_t src, int32_t n) {
    const uint32_t end = dst + static_cast<uint32_t>(n), all = dst | src | end;
    if ((all & 15u) == 0) {
        do detail::store_quad(dst, detail::load_quad(src)), dst += 16, src += 16;
        while (dst != end);
    } else if ((all & 3u) == 0) {
        detail::copy_each<uint32_t>(dst, src, end);
    } else {
        detail::copy_each<uint8_t>(dst, src, end);
    }
}
inline void mem_copy(uint32_t dst, uint32_t src, int32_t n) {
    if (n != 0) mem_copy_do_while(dst, src, n);
}
// n bytes of zeros; the originals (RAC3's, Deadlocked's) want an even address and write by the widest unit it allows
inline void mem_zero(uint32_t dst, int32_t n) {
    for (; n >= 8 && (dst & 7u) == 0; dst += 8, n -= 8) ee_write<uint64_t>(dst, 0);
    for (; n > 0; ++dst, --n) ee_write<uint8_t>(dst, 0);
}
inline int32_t mem_equal64(uint32_t a, uint32_t b, int32_t n) {  // Deadlocked's: n bytes, 8 at a time
    do {
        if (ee_read<uint64_t>(a) != ee_read<uint64_t>(b)) return 0;
        a += 8, b += 8, n -= 8;
    } while (n > 0);
    return 1;
}
inline int32_t bytes_sum(uint32_t p, int32_t n) {  // two at a time, at least two
    int32_t s = 0;
    do s += ee_read<uint8_t>(p) + ee_read<uint8_t>(p + 1), p += 2, n -= 2;
    while (n > 0);
    return s;
}

}  // namespace RAC_PS2_NS::math
