#pragma once
// rac/math/fpu.h: the EE's float instructions (COP1) for the shared maths, on a thread in the EE's float mode (rac/ps2/ps2_fpu.h's
// enter_ee_rounding: toward zero, no denormals). There an add, a subtract or a multiply of two floats is the PS2's, but for an operand
// with exponent 255, a number on the PS2 and an infinity or a NaN here: the result has exponent 255 then, and is worked out again in
// doubles by the PS2's rule. Divisions round to nearest (decision 11).
#include <rac/math/vu.h>
#include <rac/ps2/ps2_fpu.h>

#include <cfloat>
#include <cmath>
#include <cstdint>

namespace RAC_PS2_NS::math::fpu {

using vu::bits;
using vu::flt;

inline bool beyond(float f) { return (bits(f) & 0x7f800000u) == 0x7f800000u; }
inline double in(float f) {
    const uint32_t u = bits(f);
    if ((u & 0x7f800000u) == 0) return (u >> 31) != 0 ? -0.0 : 0.0;
    if (!beyond(f)) return static_cast<double>(f);
    const double v = std::ldexp(1.0 + static_cast<double>(u & 0x7fffffu) / 8388608.0, 128);
    return (u >> 31) != 0 ? -v : v;
}
inline float out(double r) {
    if (std::fabs(r) > static_cast<double>(FLT_MAX)) return std::signbit(r) ? -FLT_MAX : FLT_MAX;
    return vu::clamp(static_cast<float>(r));
}
namespace detail {
[[gnu::noinline, gnu::cold]] inline float add_beyond(float a, float b) { return out(in(a) + in(b)); }
[[gnu::noinline, gnu::cold]] inline float sub_beyond(float a, float b) { return out(in(a) - in(b)); }
[[gnu::noinline, gnu::cold]] inline float mul_beyond(float a, float b) { return out(in(a) * in(b)); }
}  // namespace detail

inline float add(float a, float b) {
    const float r = a + b;
    return beyond(r) ? detail::add_beyond(a, b) : r;
}
inline float sub(float a, float b) {
    const float r = a - b;
    return beyond(r) ? detail::sub_beyond(a, b) : r;
}
inline float mul(float a, float b) {
    const float r = a * b;
    return beyond(r) ? detail::mul_beyond(a, b) : r;
}
inline float madd(float acc, float a, float b) { return add(acc, mul(a, b)); }  // (MADD.S: the product rounded first)
inline float div(float a, float b) {
    const double x = in(a), y = in(b);
    if (y == 0.0) return std::signbit(a) != std::signbit(b) ? -FLT_MAX : FLT_MAX;
    return out(ps2fpu::div_nearest(x, y));
}
inline float sqrt(float a) { return out(ps2fpu::sqrt_nearest(std::fabs(in(a)))); }  // of |a|
inline float neg(float a) { return flt(bits(a) ^ 0x80000000u); }
inline float abs(float a) { return flt(bits(a) & 0x7fffffffu); }
// (of two zeros the first, as the generated code and its interpreter have it; the console's takes +0 for the larger)
inline float max(float a, float b) { return a < b ? b : a; }
inline float min(float a, float b) { return b < a ? b : a; }
inline float clamp(float v, float lo, float hi) { return min(max(v, lo), hi); }
inline int32_t to_int(float f) { return vu::ftoi0(f); }  // CVT.W.S: toward zero, saturated
inline float from_int(int32_t v) { return static_cast<float>(v); }

}  // namespace RAC_PS2_NS::math::fpu
