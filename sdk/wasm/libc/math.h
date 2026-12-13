/* sdk/wasm/libc (see string.h). What wasm has no instruction for is the host's C library (module "rac1_math"): the same values,
   in the same rounding mode, as a native plugin gets on that machine */
#ifndef RAC1W_MATH_H
#define RAC1W_MATH_H
#define M_PI 3.14159265358979323846
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.78539816339744830962
#define M_SQRT2 1.41421356237309504880
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define HUGE_VALF __builtin_inff()
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
#define RAC1W_MATH(name) __attribute__((import_module("rac1_math"), import_name(#name))) extern
#define RAC1W_MATH1(name) RAC1W_MATH(name##f) float name##f(float x); RAC1W_MATH(name) double name(double x);
#define RAC1W_MATH2(name) RAC1W_MATH(name##f) float name##f(float x, float y); RAC1W_MATH(name) double name(double x, double y);
RAC1W_MATH1(sin) RAC1W_MATH1(cos) RAC1W_MATH1(tan) RAC1W_MATH1(asin) RAC1W_MATH1(acos) RAC1W_MATH1(atan)
RAC1W_MATH1(exp) RAC1W_MATH1(log) RAC1W_MATH1(log2) RAC1W_MATH1(log10) RAC1W_MATH1(round)
RAC1W_MATH2(atan2) RAC1W_MATH2(pow) RAC1W_MATH2(fmod) RAC1W_MATH2(hypot) RAC1W_MATH2(fmax) RAC1W_MATH2(fmin)
static inline float sqrtf(float x) { return __builtin_sqrtf(x); }
static inline double sqrt(double x) { return __builtin_sqrt(x); }
static inline float fabsf(float x) { return __builtin_fabsf(x); }
static inline double fabs(double x) { return __builtin_fabs(x); }
static inline float floorf(float x) { return __builtin_floorf(x); }
static inline double floor(double x) { return __builtin_floor(x); }
static inline float ceilf(float x) { return __builtin_ceilf(x); }
static inline double ceil(double x) { return __builtin_ceil(x); }
static inline float truncf(float x) { return __builtin_truncf(x); }
static inline double trunc(double x) { return __builtin_trunc(x); }
static inline float copysignf(float x, float y) { return __builtin_copysignf(x, y); }
static inline double copysign(double x, double y) { return __builtin_copysign(x, y); }
static inline long lroundf(float x) { return (long)roundf(x); }
static inline long lround(double x) { return (long)round(x); }
static inline void sincosf(float x, float* s, float* c) { *s = sinf(x); *c = cosf(x); }
#endif
