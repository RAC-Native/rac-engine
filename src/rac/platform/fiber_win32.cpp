// rac/platform/fiber_win32.cpp — the fibers of platform.h on Windows (RAC_KNOB_FIBERS 1): Win32 fibers. The host fiber is the
// thread's own, made a fiber at its first switch (or the fiber it already runs: the coroutine's, when the fibers live on it).
// Each fiber starts with the FPU state of the thread that created it, as fiber_posix.cpp's does, and keeps its own across
// switches (FIBER_FLAG_FLOAT_SWITCH). From rac2-native-game polish 9883cd7's src/platform/platform_win32.cpp (MIT,
// Copyright (c) 2026 rac2-native contributors: THIRD_PARTY_NOTICES.md), the same code apart from names.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <rac/platform/platform.h>

#include <xmmintrin.h>

#include <cfenv>
#include <cstdlib>

namespace rac::platform {

struct Fiber {
    void* handle = nullptr;
    void (*entry)(void*) = nullptr;
    void* arg = nullptr;
    std::fenv_t env{};
    unsigned int mxcsr = 0;
};

namespace {
Fiber g_host;

void WINAPI fiber_start(void* p) {
    auto* f = static_cast<Fiber*>(p);
    std::fesetenv(&f->env);
    _mm_setcsr(f->mxcsr);
    f->entry(f->arg);
    std::abort();  // (an entry must not return)
}
}  // namespace

Fiber* fiber_host() { return &g_host; }

Fiber* fiber_create(std::size_t bytes, void (*entry)(void*), void* arg) {
    auto* f = new Fiber;
    f->entry = entry;
    f->arg = arg;
    std::fegetenv(&f->env);
    f->mxcsr = _mm_getcsr();
    // (the reserve is address space only; Windows commits the stack as it grows, a guard page below it)
    f->handle = CreateFiberEx(0, bytes, FIBER_FLAG_FLOAT_SWITCH, fiber_start, f);
    if (f->handle == nullptr) {
        delete f;
        return nullptr;
    }
    return f;
}

void fiber_destroy(Fiber* f) {
    if (f == nullptr || f == &g_host) return;
    DeleteFiber(f->handle);
    delete f;
}

void fiber_switch(Fiber* from, Fiber* to) {
    if (from == to) return;
    if (from == &g_host && g_host.handle == nullptr)
        g_host.handle = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
    SwitchToFiber(to->handle);
}

}  // namespace rac::platform
