#pragma once
// rac/collision/vu_math.h: VU0's macro-mode arithmetic, lane by lane, as the collision routines use it (rac1's
// game/collision/collide_common.h): every operand and result clamped as the VU does (denormals to a signed zero, infinities and
// NaNs to the largest float), min / max on the lanes' bits, division and square roots with the VU's results for 0.
#include <rac/ps2/ee_memory.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace RAC_PS2_NS::collision::vu {

inline uint32_t bits(float f) { return std::bit_cast<uint32_t>(f); }
inline float flt(uint32_t u) { return std::bit_cast<float>(u); }
inline bool neg(float f) { return (bits(f) & 0x80000000u) != 0; }
// the lane's word as the code tests it after DSLL32: > 0 (not +0)
inline bool positive(float f) { return static_cast<int32_t>(bits(f)) > 0; }
RAC_PS2_HOT_INLINE float clamp(float f) {
    const uint32_t u = bits(f), m = u & 0x7fffffffu;
    if (m >= 0x7f800000u || (m - 1u < 0x007fffffu)) [[unlikely]]
        return flt((u & 0x80000000u) | (m >= 0x7f800000u ? 0x7f7fffffu : 0u));
    return f;
}
// operands from memory or from raw lanes
inline float qadd(float a, float b) { return clamp(clamp(a) + clamp(b)); }
inline float qsub(float a, float b) { return clamp(clamp(a) - clamp(b)); }
inline float qmul(float a, float b) { return clamp(clamp(a) * clamp(b)); }
inline float qmadd(float acc, float a, float b) { return clamp(clamp(acc) + clamp(a) * clamp(b)); }
inline float qmsub(float acc, float a, float b) { return clamp(clamp(acc) - clamp(a) * clamp(b)); }
// operands known to be clamped (a VU result, a small integer's float): the same values, one clamp
inline float cadd(float a, float b) { return clamp(a + b); }
inline float csub(float a, float b) { return clamp(a - b); }
inline float cmul(float a, float b) { return clamp(a * b); }
inline float cmadd(float acc, float a, float b) { return clamp(acc + a * b); }
inline float cmsub(float acc, float a, float b) { return clamp(acc - a * b); }

inline float qdiv(float s, float t) {
    const float a = clamp(s), b = clamp(t);
    if (b == 0.0f) return flt(((bits(s) ^ bits(t)) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    return clamp(a / b);
}
inline float qrsqrt(float s, float t) {
    const float a = clamp(s), b = clamp(t);
    const uint32_t sign = (bits(s) ^ bits(t)) & 0x80000000u;
    if (b == 0.0f) return a != 0.0f ? flt(sign != 0 ? 0xff7fffffu : 0x7f7fffffu) : flt(sign);
    return clamp(a / std::sqrt(std::fabs(b)));
}
inline float qsqrt(float x) { return clamp(std::sqrt(std::fabs(clamp(x)))); }
inline int32_t ftoi0(float f) {
    const uint32_t u = bits(f);
    if ((u & 0x7f800000u) >= 0x4f000000u) return (u & 0x80000000u) != 0 ? INT32_MIN : INT32_MAX;
    return static_cast<int32_t>(f);
}
inline uint32_t max_bits(uint32_t a, uint32_t b) {
    const int32_t x = static_cast<int32_t>(a), y = static_cast<int32_t>(b);
    return static_cast<uint32_t>(x < 0 && y < 0 ? std::min(x, y) : std::max(x, y));
}
inline uint32_t min_bits(uint32_t a, uint32_t b) {
    const int32_t x = static_cast<int32_t>(a), y = static_cast<int32_t>(b);
    return static_cast<uint32_t>(x < 0 && y < 0 ? std::max(x, y) : std::min(x, y));
}
inline float vmax(float a, float b) { return flt(max_bits(bits(a), bits(b))); }
inline float vmin(float a, float b) { return flt(min_bits(bits(a), bits(b))); }
inline float clamp01(float t) { return vmin(vmax(t, 0.0f), 1.0f); }

struct L3 {
    float x, y, z;
};
inline constexpr L3 kZero{0.0f, 0.0f, 0.0f};
inline L3 add3(const L3& a, const L3& b) { return L3{qadd(a.x, b.x), qadd(a.y, b.y), qadd(a.z, b.z)}; }
inline L3 sub3(const L3& a, const L3& b) { return L3{qsub(a.x, b.x), qsub(a.y, b.y), qsub(a.z, b.z)}; }
inline L3 mul3(const L3& a, const L3& b) { return L3{qmul(a.x, b.x), qmul(a.y, b.y), qmul(a.z, b.z)}; }
inline L3 muls(const L3& a, float s) { return L3{qmul(a.x, s), qmul(a.y, s), qmul(a.z, s)}; }
inline L3 madds(const L3& acc, const L3& a, float s) { return L3{qmadd(acc.x, a.x, s), qmadd(acc.y, a.y, s), qmadd(acc.z, a.z, s)}; }
// the outer product as the code makes it: vopmula ACC, a, b ; vopmsub d, b, a
inline L3 opm(const L3& a, const L3& b) {
    return L3{qmsub(qmul(a.y, b.z), b.y, a.z), qmsub(qmul(a.z, b.x), b.z, a.x), qmsub(qmul(a.x, b.y), b.x, a.y)};
}
inline float hsum(const L3& v) { return qmadd(qadd(v.x, v.y), 1.0f, v.z); }    // vadday.x + vmaddz.x
inline float hsum_y(const L3& v) { return qmadd(qadd(v.y, v.x), 1.0f, v.z); }  // vaddax.y + vmaddz.y
inline L3 cadd3(const L3& a, const L3& b) { return L3{cadd(a.x, b.x), cadd(a.y, b.y), cadd(a.z, b.z)}; }
inline L3 csub3(const L3& a, const L3& b) { return L3{csub(a.x, b.x), csub(a.y, b.y), csub(a.z, b.z)}; }
inline L3 cmul3(const L3& a, const L3& b) { return L3{cmul(a.x, b.x), cmul(a.y, b.y), cmul(a.z, b.z)}; }
inline L3 cmuls(const L3& a, float s) { return L3{cmul(a.x, s), cmul(a.y, s), cmul(a.z, s)}; }
inline L3 cmadds(const L3& acc, const L3& a, float s) { return L3{cmadd(acc.x, a.x, s), cmadd(acc.y, a.y, s), cmadd(acc.z, a.z, s)}; }
inline L3 copm(const L3& a, const L3& b) {
    return L3{cmsub(cmul(a.y, b.z), b.y, a.z), cmsub(cmul(a.z, b.x), b.z, a.x), cmsub(cmul(a.x, b.y), b.x, a.y)};
}
inline float chsum(const L3& v) { return cmadd(cadd(v.x, v.y), 1.0f, v.z); }

}  // namespace RAC_PS2_NS::collision::vu
