// The dispatcher and the port's frontier (see dispatch.h, port_stubs.h).
#include <rac/ps2/dispatch.h>
#include <rac/ps2/dispatch_replace.h>

#include <rac/ps2/ee_callback.h>
#include <rac/ps2/ee_thread.h>
#include <rac/ps2/port_stubs.h>

#include <cstdio>
#include <unordered_map>

namespace RAC_PS2_NS {

namespace {
// the hardware layer's calls back into the game (an RPC's end function, an interrupt handler): through the dispatcher
[[maybe_unused]] const bool k_runner = [] {
    ee_set_call_runner([](uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
        dispatch_tr(fn, a0, a1, a2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    });
    return true;
}();
}  // namespace

namespace {
std::unordered_map<int, std::unordered_map<uint32_t, PortedFn>>& registries() {
    static std::unordered_map<int, std::unordered_map<uint32_t, PortedFn>> r;
    return r;
}
PortedFn ported_find(uint32_t addr);
// the functions by overlay (kAnyOverlay: the core's), then by address
struct TrEntry {
    TrFn fn;
    uint32_t xmask;
};
std::unordered_map<int, std::unordered_map<uint32_t, TrEntry>>& tr_registries() {
    static std::unordered_map<int, std::unordered_map<uint32_t, TrEntry>> r;
    return r;
}
// (kNoOverlay until something is asked: kDispatchGame is the game's, another unit's)
constexpr int kNoOverlay = -0x7fffffff;
int g_overlay = kNoOverlay;
inline int overlay() {
    if (g_overlay == kNoOverlay) g_overlay = kDispatchGame.boot_overlay;
    return g_overlay;
}
// level 1's address as the overlay in memory has it
inline uint32_t here(uint32_t addr) { return kDispatchGame.address_here != nullptr ? kDispatchGame.address_here(addr) : addr; }

// the function at `addr` in the overlay in memory, else the core's (nullptr: none)
const TrEntry* tr_find(uint32_t addr) {
    auto& all = tr_registries();
    for (int o : {overlay(), kAnyOverlay}) {
        const auto t = all.find(o);
        if (t == all.end()) continue;
        if (const auto it = t->second.find(addr); it != t->second.end()) return &it->second;
    }
    return nullptr;
}
// the call, the registers it does not hand back restored in the exchange (its own calls may have used it)
eer::TrRet tr_call(const TrEntry& e, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                   uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    eer::Q128 saved[32];
    for (int r = 0; r < 32; ++r) saved[r] = eer::g_xr[r];
    const eer::TrRet ret = e.fn(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    for (int r = 0; r < 32; ++r)
        if ((e.xmask >> r & 1u) == 0) eer::g_xr[r] = saved[r];
    return ret;
}
PortedFn ported_find(uint32_t addr) {
    auto& all = registries();
    for (int o : {overlay(), kAnyOverlay}) {
        const auto t = all.find(o);
        if (t == all.end()) continue;
        if (const auto it = t->second.find(addr); it != t->second.end()) return it->second;
    }
    return nullptr;
}
}  // namespace

void dispatch_register(uint32_t addr, PortedFn fn, int overlay) { registries()[overlay][addr] = fn; }

void dispatch_register_tr(uint32_t addr, TrFn fn, int overlay, uint32_t xmask) { tr_registries()[overlay][addr] = TrEntry{fn, xmask}; }

TrFn dispatch_replace_tr(uint32_t addr, int overlay, TrFn replacement) {
    auto& all = tr_registries();
    auto table = all.find(overlay);
    if (table == all.end()) return nullptr;
    auto entry = table->second.find(addr);
    if (entry == table->second.end()) return nullptr;
    const TrFn original = entry->second.fn;
    entry->second.fn = replacement;
    return original;
}

uint32_t dispatch_xmask(uint32_t addr) {
    const TrEntry* e = tr_find(addr);
    return e == nullptr ? 0u : e->xmask;
}

void dispatch_set_overlay(int o) {
    if (o != overlay()) {
        const char* front = kDispatchGame.front_name(o);
        std::fprintf(stderr, "[dispatch] the code in memory: %s %d\n", front != nullptr ? front : "level", o);
    }
    g_overlay = o;
    if (kDispatchGame.overlay_changed != nullptr) kDispatchGame.overlay_changed(o);
}

int dispatch_overlay() { return overlay(); }

namespace {
// the hooks by address, and those of one image alone: a level's code is at its own addresses, so one address can be another point in
// another level (Deadlocked's level 13's moby list is level 1's sky, 0x54d268). An image's own is found first
std::unordered_map<uint32_t, HookFn>& hooks() {
    static std::unordered_map<uint32_t, HookFn> h;
    return h;
}
std::unordered_map<uint64_t, HookFn>& image_hooks() {
    static std::unordered_map<uint64_t, HookFn> h;
    return h;
}
uint64_t hook_key(int o, uint32_t addr) { return static_cast<uint64_t>(static_cast<uint32_t>(o)) << 32 | addr; }
}  // namespace

// orig: (none) the host's function at a hook point
void dispatch_set_hook(uint32_t addr, HookFn fn, int o) {
    if (o == kAnyOverlay) {
        if (fn != nullptr) hooks()[addr] = fn;
        else hooks().erase(addr);
    } else if (fn != nullptr) {
        image_hooks()[hook_key(o, addr)] = fn;
    } else {
        image_hooks().erase(hook_key(o, addr));
    }
}

// orig: (none) the host's function at a hook point, nullptr when none
HookFn dispatch_hook_of(uint32_t addr, int o) {
    if (const auto& m = image_hooks(); o != kAnyOverlay && !m.empty())
        if (const auto it = m.find(hook_key(o, addr)); it != m.end()) return it->second;
    const auto& h = hooks();
    const auto it = h.find(addr);
    return it == h.end() ? nullptr : it->second;
}

// orig: (helper) a call at a hook point (the generators' hooks.txt)
eer::TrRet dispatch_hook(uint32_t addr, TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                         uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    if (const HookFn fn = dispatch_hook_of(addr, overlay()); fn != nullptr)
        return fn(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
}

// orig: (helper) a hook point called from hand-written code
eer::TrRet dispatch_hook_call(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                              uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    const TrEntry* e = tr_find(here(addr));  // (the hook's key is level 1's address; the function there, this level's copy)
    if (e == nullptr) {
        TODO_PORT(addr, "a hook point with no generated function");
        return eer::TrRet{0, 0.0f};
    }
    eer::Q128 saved[32];
    for (int r = 0; r < 32; ++r) saved[r] = eer::g_xr[r];
    const eer::TrRet ret = dispatch_hook(addr, e->fn, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    for (int r = 0; r < 32; ++r)
        if ((e->xmask >> r & 1u) == 0) eer::g_xr[r] = saved[r];
    return ret;
}

TrCallObserver g_tr_call_observer = nullptr;

// orig: (helper) a jalr of the original, from generated code
eer::TrRet dispatch_tr(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                       uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    if (const TrEntry* e = tr_find(addr)) {
        if (g_tr_call_observer == nullptr) return tr_call(*e, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
        g_tr_call_observer(addr, a0, false);
        const eer::TrRet r = tr_call(*e, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
        if (g_tr_call_observer != nullptr) g_tr_call_observer(addr, a0, true);  // (the call itself can take it away: a pause ends the Modern aim)
        return r;
    }
    if (const PortedFn p = ported_find(addr)) {  // (a port of no arguments: it hands no register back)
        eer::Q128 saved[32];
        for (int r = 0; r < 32; ++r) saved[r] = eer::g_xr[r];
        p();
        for (int r = 0; r < 32; ++r) eer::g_xr[r] = saved[r];
        return {0, 0.0f};
    }
    TODO_PORT(addr, kDispatchGame.front_name(overlay()) != nullptr ? "an indirect call" : "an indirect call in a level");
    return {0, 0.0f};
}

// orig: (helper) a jalr of the original
void dispatch_call(uint32_t addr) {
    if (const PortedFn p = ported_find(addr)) {
        p();
        return;
    }
    if (const TrEntry* e = tr_find(addr)) {
        tr_call(*e, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    TODO_PORT(addr, "an indirect call");
}

// orig: (helper) a jalr whose effects the code after it needs
void dispatch_call_ported(uint32_t addr) {
    if (const PortedFn p = ported_find(addr)) {
        p();
        return;
    }
    if (const TrEntry* e = tr_find(addr)) {
        tr_call(*e, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    port_frontier(addr, "an indirect call (its port is needed to go on)", __func__);
}

// orig: (helper) the port's frontier: the game stops at a call that decides what follows and is not ported
void port_frontier(uint32_t addr, const char* name, const char* caller) {
    PortStubHelper(addr, name, caller);
    if (!ee_thread_inside()) throw PortFrontier{addr};
    for (;;) ee_thread_vsync(EeVsyncFrame::Held);
}

}  // namespace RAC_PS2_NS
