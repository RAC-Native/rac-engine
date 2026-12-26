// vu1=rac3's program_in against a search written here (each registered program's hash), over MPGs, programs registered on the way, two
// VU1s and another thread's MPGs. Built with and without RAC_KNOB_VU1_PROGRAM_MEMO: the same answers.
#include <rac/ps2/vu1.h>

#include "check.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <random>
#include <thread>
#include <vector>
#include <cstdint>
#include <functional>

using namespace t;

namespace {
struct Port {
    uint32_t addr, n;
    uint64_t hash;
    vu1::ProgramFn fn;
    const char* name;
};
std::vector<Port> g_ports;
template <int N>
void port(VUState&, uint32_t, const std::function<void(uint32_t)>&) {}
constexpr vu1::ProgramFn kFns[] = {port<0>, port<1>, port<2>, port<3>, port<4>, port<5>};
constexpr const char* kNames[] = {"p0", "p1", "p2", "p3", "p4", "p5"};
std::vector<std::vector<uint64_t>> g_code;  // (each port's)

void add_port(uint32_t addr, uint32_t n, std::mt19937_64& rng) {
    const size_t i = g_ports.size();
    std::vector<uint64_t> code(n);
    for (uint64_t& w : code) w = rng();
    g_ports.push_back({addr, n, vu1::code_hash(code.data(), n), kFns[i], kNames[i]});
    g_code.push_back(std::move(code));
    vu1::register_program(addr, n, g_ports[i].hash, kFns[i], kNames[i]);
}
void mpg(vu1::Vu1& vu, uint32_t addr, const std::vector<uint64_t>& code) {
    for (size_t at = 0; at < code.size(); at += 256) {
        const size_t n = std::min<size_t>(256, code.size() - at);
        const uint32_t vif = 0x4au << 24 | static_cast<uint32_t>(n & 0xff) << 16 | (addr + static_cast<uint32_t>(at));
        vu1::vif1_command(vu, vif, reinterpret_cast<const uint8_t*>(code.data() + at), {});
    }
}
bool right(const vu1::Vu1& vu) {
    const Port* want = nullptr;
    for (const Port& p : g_ports)
        if (want == nullptr && vu1::code_hash(vu.micro.data() + p.addr, p.n) == p.hash) want = &p;
    const char* name = "none";
    uint64_t hash = 1;
    const vu1::ProgramFn fn = vu1::program_in(vu.micro.data(), &name, &hash);
    if (want == nullptr) return fn == nullptr && std::strcmp(name, "none") == 0 && hash == 1;
    return fn == want->fn && std::strcmp(name, want->name) == 0 && hash == want->hash && vu1::program_in(vu.micro.data()) == want->fn;
}
}  // namespace

int main() {
    std::mt19937_64 rng(5);
    auto a = std::make_unique<vu1::Vu1>(), b = std::make_unique<vu1::Vu1>();
    check(right(*a), "no port registered");
    mpg(*a, 0, std::vector<uint64_t>(300, 1));
    add_port(0, 300, rng);
    add_port(0x7d0, 48, rng);  // (a resident tail: beside another program)
    add_port(0, 120, rng);
    check(right(*a) && right(*b), "none of the ports' code");
    for (int k = 0; k < 4000; ++k) {
        vu1::Vu1& vu = rng() % 2 != 0 ? *a : *b;
        if (k == 1000) add_port(0x100, 64, rng);
        if (k == 2000) add_port(0, 300, rng);
        const size_t i = rng() % g_ports.size();
        if (rng() % 4 == 0) mpg(vu, static_cast<uint32_t>(rng() % 1024), {rng(), rng()});  // (code no port stands for)
        else mpg(vu, g_ports[i].addr, g_code[i]);
        for (int again = 0; again < 3; ++again)
            if (!check(right(*a) && right(*b), "the port of the code in the micro memory")) return done("vu1_program_in");
    }
    // another thread's VU1 written all the while (the replica's, beside a walker's)
    std::atomic<bool> stop{false}, other{true};
    std::thread th([&] {
        std::mt19937_64 r(6);
        auto c = std::make_unique<vu1::Vu1>();
        while (!stop.load()) {
            const size_t i = r() % g_ports.size();
            mpg(*c, g_ports[i].addr, g_code[i]);
            if (!right(*c)) other = false;
        }
    });
    for (int k = 0; k < 4000; ++k) {
        const size_t i = rng() % g_ports.size();
        mpg(*a, g_ports[i].addr, g_code[i]);
        if (!check(right(*a) && right(*b), "beside another thread's MPGs")) break;
    }
    stop = true;
    th.join();
    check(other.load(), "the other thread's answers");
#if defined(RAC_PS2_VU1_PROGRAM_MEMO) && RAC_PS2_VU1_PROGRAM_MEMO
    // kept until the next MPG: the micro memory changed behind vif1_command's back is not looked at (vu1.h's condition), then it is
    mpg(*a, 0, g_code[0]);
    check(right(*a), "a known program");
    const uint64_t w = a->micro[0];
    a->micro[0] ^= 1;
    check(vu1::program_in(a->micro.data()) == g_ports[0].fn, "the answer kept, the memory not hashed again");
    mpg(*b, 0, g_code[1]);
    check(right(*a), "looked up again after an MPG");
    a->micro[0] = w;
    return done("vu1_program_in, the answer kept");
#else
    return done("vu1_program_in");
#endif
}
