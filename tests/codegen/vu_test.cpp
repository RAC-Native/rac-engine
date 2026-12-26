// tests/codegen/vu_test.cpp: vu2cpp.py's C++ against the VU interpreter, on the micro programs vu_programs.py makes up. Each form of a
// program stops here and there (issue_limit, and wherever a fast one does): the interpreter, run as many instructions, must have the same
// registers, flags, memory and XGKICKs there, and at the end.
#include "vu_test.h"

#include <rac/ps2/ps2_fpu.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include <algorithm>

namespace RAC_PS2_NS {
namespace {
constexpr std::size_t kMicro = 2048;

struct Side {
    VUState s;
    VuMicroRun run;
    std::vector<std::uint32_t> kicks;  // each packet's address, and what the memory held there
    void start(const VUState& from, const std::uint64_t* micro, VuNativeStep native) {
        s = from;
        kicks.clear();
        s.xgkick_hook = [this](std::uint32_t at) {
            kicks.push_back(at);
            for (int i = 0; i < 4; ++i) {
                std::uint32_t w;
                std::memcpy(&w, &s.mem[((at & 0x3ff) * 16) + 4 * static_cast<std::size_t>(i)], 4);
                kicks.push_back(w);
            }
        };
        run = VuMicroRun();
        run.start(s, micro, kMicro, 0, native);
        run.set_pc_mask(kMicro - 1);
    }
};

void fill(std::mt19937_64& rnd, VUState& s) {
    s = VUState{};
    std::uniform_real_distribution<float> number(-100.0f, 100.0f);
    const std::uint32_t edge[] = {0, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x7f7fffffu, 0xff800000u, 0x7fc00000u, 1u, 0x00800000u, 0x5f000000u, 0x1f000000u};
    const auto lane = [&] {
        const std::uint64_t k = rnd() % 12;
        std::uint32_t u;
        const float f = number(rnd);
        std::memcpy(&u, &f, 4);
        return k == 0 ? edge[rnd() % 11] : k == 1 ? static_cast<std::uint32_t>(rnd()) : u;
    };
    for (std::size_t r = 1; r < 32; ++r)
        for (auto& u : s.vf[r].u) u = lane();
    s.vf[0].f[3] = 1.0f;
    for (auto& u : s.acc.u) u = lane();
    for (std::size_t i = 1; i < 16; ++i) s.vi[i] = static_cast<std::int16_t>(rnd() % 3 == 0 ? rnd() % 4 : rnd());
    s.q = 0.5f, s.i = 2.0f, s.r = 1.25f, s.p = 0.75f, s.xtop = 0x155;
    for (std::size_t at = 0; at < s.mem.size(); at += 4) {
        const std::uint32_t u = lane();
        std::memcpy(&s.mem[at], &u, 4);
    }
}

std::string difference(const Side& got, const Side& want) {
    char t[96] = "";
    const auto word = [&](const char* what, std::size_t i, std::uint32_t g, std::uint32_t w) {
        if (t[0] == 0 && g != w) std::snprintf(t, sizeof t, "%s%zu: %08x, the interpreter's %08x", what, i, g, w);
    };
    const auto bits = [](float f) { std::uint32_t u; std::memcpy(&u, &f, 4); return u; };
    const VUState &g = got.s, &w = want.s;
    word("pc ", 0, got.run.pc(), want.run.pc());
    for (std::size_t r = 0; r < 32; ++r)
        for (std::size_t l = 0; l < 4; ++l) word("vf (4 x register + lane) ", 4 * r + l, g.vf[r].u[l], w.vf[r].u[l]);
    for (std::size_t l = 0; l < 4; ++l) word("acc ", l, g.acc.u[l], w.acc.u[l]);
    for (std::size_t i = 0; i < 16; ++i) word("vi ", i, static_cast<std::uint16_t>(g.vi[i]), static_cast<std::uint16_t>(w.vi[i]));
    word("q ", 0, bits(g.q), bits(w.q)), word("i ", 0, bits(g.i), bits(w.i)), word("r ", 0, bits(g.r), bits(w.r)), word("p ", 0, bits(g.p), bits(w.p));
    word("mac ", 0, g.macflag, w.macflag), word("status ", 0, g.statusflag, w.statusflag), word("clip ", 0, g.clipflag, w.clipflag);
    word("kicks ", 0, static_cast<std::uint32_t>(got.kicks.size()), static_cast<std::uint32_t>(want.kicks.size()));
    for (std::size_t i = 0; t[0] == 0 && i < got.kicks.size(); ++i) word("kick word ", i, got.kicks[i], want.kicks[i]);
    if (t[0] == 0 && g.mem != w.mem) std::snprintf(t, sizeof t, "the data memory");
    return t;
}

int run() {
    std::mt19937_64 rnd(11);
    int bad = 0;
    std::vector<std::uint64_t> micro(kMicro);
    const auto from = std::make_unique<VUState>();
    const auto port = std::make_unique<Side>(), interp = std::make_unique<Side>();
    for (std::size_t n = 0; n < kVuProgramCount; ++n) {
        const VuProgram& p = kVuPrograms[n];
        std::fill(micro.begin(), micro.end(), 0);
        std::copy(p.words, p.words + p.count, micro.begin());
        const struct { const char* name; VuNativeStep step; } forms[] = {{"exact", p.exact}, {"fast", p.fast}, {"fast, VU0's", p.fast_vu0}};
        for (const auto& form : forms)
            for (int round = 0; round < 12; ++round) {
                fill(rnd, *from);
                port->start(*from, micro.data(), form.step);
                interp->start(*from, micro.data(), nullptr);
                std::string d;
                std::uint64_t stop = 0;
                bool more = true;
                while (more && d.empty() && port->run.pipe().issued < 100000) {
                    if (port->run.pipe().issued >= stop) stop += !kVuStops || round % 3 == 0 ? 1000000 : 1 + rnd() % 60;  // (some without a stop)
                    port->run.limit_issue(stop);
                    more = port->run.step();
                    while (interp->run.pipe().issued < port->run.pipe().issued && interp->run.step()) {}
                    if (interp->run.pipe().issued != port->run.pipe().issued) d = "the interpreter ended before";
                    else if (kVuStops) d = difference(*port, *interp);
                }
                if (d.empty() && interp->run.running()) d = "the interpreter goes on";
                port->run.finish(), interp->run.finish();
                if (d.empty()) d = difference(*port, *interp);
                if (d.empty()) continue;
                ++bad;
                std::printf("program %zu, %s, round %d, after %llu instructions (pc %03x): %s\n", n, form.name, round,
                            static_cast<unsigned long long>(port->run.pipe().issued), port->run.pc(), d.c_str());
                break;
            }
    }
    std::printf("vu2cpp: %zu programs, %d forms differ\n", kVuProgramCount, bad);
    return bad != 0;
}
}  // namespace
}  // namespace RAC_PS2_NS

int main() {
    using namespace RAC_PS2_NS;
    ps2fpu::enter_ee_rounding();
    return run();
}
