// rac/platform/fiber_posix.cpp — the fibers of platform.h on POSIX (RAC_KNOB_FIBERS 1): the hand-written switch on AArch64 and
// x86-64 (ctx_switch.h, coroutine_*.S), ucontext elsewhere. From rac2-native-game polish 9883cd7's src/platform/fiber_posix.cpp
// (MIT, Copyright (c) 2026 rac2-native contributors: THIRD_PARTY_NOTICES.md), the same code apart from names.
#include <rac/platform/platform.h>
#include <rac/platform/ctx_switch.h>

#include <sys/mman.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#if !defined(RAC_CTX_ASM)
#include <ucontext.h>
#endif

namespace rac::platform {

namespace {
constexpr std::size_t kGuard = 1u << 16;
#if !defined(MAP_NORESERVE)
#define MAP_NORESERVE 0
#endif
}  // namespace

struct Fiber {
    void* stack = nullptr;
    std::size_t bytes = 0;
    void (*entry)(void*) = nullptr;
    void* arg = nullptr;
#if defined(RAC_CTX_ASM)
    void* sp = nullptr;
#else
    ucontext_t uc{};
#endif
};

namespace {
Fiber g_host;
Fiber* g_starting = nullptr;  // (the fiber whose entry runs next: the trampoline's argument)

[[noreturn]] void fiber_main() {
    Fiber* f = g_starting;
    f->entry(f->arg);
    std::abort();  // (an entry must not return)
}
}  // namespace

Fiber* fiber_host() { return &g_host; }

Fiber* fiber_create(std::size_t bytes, void (*entry)(void*), void* arg) {
    void* p = mmap(nullptr, bytes + kGuard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    mprotect(p, kGuard, PROT_NONE);
    auto* f = new Fiber;
    f->stack = p;
    f->bytes = bytes;
    f->entry = entry;
    f->arg = arg;
#if defined(RAC_CTX_ASM)
    const auto top = (reinterpret_cast<std::uintptr_t>(p) + kGuard + bytes) & ~static_cast<std::uintptr_t>(15);
    f->sp = ctx_new_frame(top, &fiber_main);
#else
    getcontext(&f->uc);
    f->uc.uc_stack.ss_sp = static_cast<char*>(p) + kGuard;
    f->uc.uc_stack.ss_size = bytes;
    f->uc.uc_link = nullptr;
    makecontext(&f->uc, reinterpret_cast<void (*)()>(&fiber_main), 0);
#endif
    return f;
}

void fiber_destroy(Fiber* f) {
    if (f == nullptr || f == &g_host) return;
    munmap(f->stack, f->bytes + kGuard);
    delete f;
}

void fiber_switch(Fiber* from, Fiber* to) {
    if (from == to) return;
    g_starting = to;  // (read only by a fiber's first run)
#if defined(RAC_CTX_ASM)
    rac_ctx_switch(&from->sp, to->sp);
#else
    swapcontext(&from->uc, &to->uc);
#endif
}

}  // namespace rac::platform
