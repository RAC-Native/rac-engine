// One interpreter behind a plain function (vu_stalls.cpp): the engine's, or a game's own copy (OWN).
#if defined(OWN)
#include <runtime/vu/vu_interpreter.h>
#else
#include <rac/ps2/vu_interpreter.h>
#endif
#include <cfenv>
#include <cstring>
#include <memory>
// `regs`: vf (32 x 4), acc, vi, q, i, r, p, the three flags; `mem` 16 KB
extern "C" void SIDE(const uint64_t* prog, size_t n, uint32_t* regs, uint8_t* mem) {
    static auto st = std::make_unique<NS::VUState>();
    NS::VUState& s = *st;
    auto copy = [&](bool in) {
        uint32_t* r = regs;
        auto one = [&](void* p, size_t bytes) {
            if (in) std::memcpy(p, r, bytes);
            else std::memcpy(r, p, bytes);
            r += (bytes + 3) / 4;
        };
        one(s.vf.data(), 512), one(&s.acc, 16), one(s.vi.data(), 32), one(&s.q, 4), one(&s.i, 4), one(&s.r, 4), one(&s.p, 4);
        one(&s.macflag, 4), one(&s.statusflag, 4), one(&s.clipflag, 4);
        if (in) std::memcpy(s.mem.data(), mem, 16384);
        else std::memcpy(mem, s.mem.data(), 16384);
    };
    copy(true);
    s.mac_visible = s.status_visible = s.clip_visible = 0;
    const int old = std::fegetround();
    std::fesetround(FE_TOWARDZERO);
    NS::execute_microprogram(s, prog, n, 0);
    std::fesetround(old);
    copy(false);
}
