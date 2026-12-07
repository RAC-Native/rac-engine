#pragma once
// rac/platform/ctx_switch.h — the coroutine's context switch on POSIX systems with RAC_KNOB_COROUTINE 1 (platform_posix.cpp;
// Windows uses a fiber): a hand-written
// switch on x86-64 and AArch64 (coroutine_x86_64.S, coroutine_aarch64.S), ucontext elsewhere. Host code.
//
// Why by hand: ucontext (getcontext / makecontext / swapcontext) is deprecated on macOS and absent from
// Android's C library (bionic has the ucontext_t type, not the functions). Each context keeps its own float
// environment, as ucontext does: MXCSR and the x87 control word on x86-64, FPCR on AArch64 (the EE's rounding
// toward zero and flush-to-zero, docs/decisions.md 11, carried into the coroutine at its start).
//
// RAC_CTX_ASM: the hand-written switch is compiled. RAC_CTX_UCONTEXT: the ucontext switch is compiled (the
// fallback for other architectures; on Linux also the comparison path, <PREFIX>COROUTINE=ucontext). The CMake
// variable RAC_PLATFORM_FORCE_UCONTEXT=ON (RAC_CTX_FORCE_UCONTEXT) compiles only ucontext.
//
// From rac1-native-game native/1.0 c49b96ba's src/platform/ctx_switch.h (stage A1), there adapted from rac2-native-game's src/platform/ctx_switch.h (commit 2af0c6b; MIT, Copyright (c) 2026
// rac2-native contributors: THIRD_PARTY_NOTICES.md), itself derived from rac1-native-game.
#if (defined(__aarch64__) || defined(__arm64__) || defined(__x86_64__)) && !defined(_WIN32) && !defined(RAC_CTX_FORCE_UCONTEXT)
#define RAC_CTX_ASM 1
#endif
#if !defined(RAC_CTX_ASM) || (!defined(__ANDROID__) && !defined(__APPLE__))
#define RAC_CTX_UCONTEXT 1
#endif

#if defined(RAC_CTX_ASM)
#include <cstdint>
#include <cstring>
#if defined(__x86_64__)
#include <xmmintrin.h>
#endif

extern "C" void rac_ctx_switch(void** save_sp, void* load_sp);
extern "C" void rac_ctx_trampoline();

namespace rac::platform {

// A new context's first frame below `top` (16-byte aligned), as rac_ctx_switch leaves one: the first switch to
// it "returns" into the trampoline, which calls `fn` (never returning). Its float modes are the calling thread's
// (as getcontext copies them).
inline void* ctx_new_frame(std::uintptr_t top, void (*fn)()) {
#if defined(__x86_64__)
    auto* f = reinterpret_cast<std::uint64_t*>(top - 80);  // (after the return, rsp = top - 16: the call aligned as the ABI wants)
    std::memset(f, 0, 80);
    std::uint16_t fcw = 0;
    __asm__ volatile("fnstcw %0" : "=m"(fcw));
    f[0] = _mm_getcsr() | static_cast<std::uint64_t>(fcw) << 32;  // MXCSR, the x87 control word
    f[5] = reinterpret_cast<std::uint64_t>(fn);                    // rbx
    f[7] = reinterpret_cast<std::uint64_t>(&rac_ctx_trampoline);  // the return address
    return f;
#else
    auto* f = reinterpret_cast<std::uint64_t*>(top - 176);
    std::memset(f, 0, 176);
    f[0] = reinterpret_cast<std::uint64_t>(fn);                     // x19
    f[11] = reinterpret_cast<std::uint64_t>(&rac_ctx_trampoline);  // x30
    std::uint64_t fpcr = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    f[20] = fpcr;
    return f;
#endif
}

}  // namespace rac::platform
#endif
