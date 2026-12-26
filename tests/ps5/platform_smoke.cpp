// tests/ps5/platform_smoke.cpp: what the games ask of rac::platform, tried on the console before a game is: the reserved
// memory and its zeros, the coroutine and the fibers with their float modes, threads, files, clocks. A line for each check,
// then "PASS" or "FAIL <n>". No game data.
#include <rac/platform/platform.h>

#include <unistd.h>
#include <xmmintrin.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace pf = rac::platform;

namespace {
int g_failed = 0;
void check(const char* what, bool ok) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

constexpr unsigned kTowardZero = 0x6000;  // (MXCSR's rounding, the EE's)
constexpr std::size_t kStack = 1u << 20;
#if defined(RAC_SMOKE_MORE)  // (blocks of 64 MB: a title has about 400 MB of this memory, a payload more)
constexpr std::size_t kMore = RAC_SMOKE_MORE;
#else
constexpr std::size_t kMore = 8;
#endif

int g_steps = 0;
unsigned g_co_csr = 0;
void co_entry() {
    g_co_csr = _mm_getcsr();
    ++g_steps;
    pf::coroutine_yield();
    ++g_steps;
}

pf::Fiber* g_host = nullptr;
pf::Fiber* g_a = nullptr;
pf::Fiber* g_b = nullptr;
std::string g_order;
void fiber_a(void*) {
    for (;;) {
        g_order += 'a';
        pf::fiber_switch(g_a, g_b);
    }
}
void fiber_b(void*) {
    for (;;) {
        g_order += 'b';
        pf::fiber_switch(g_b, g_host);
    }
}

bool all(const unsigned char* p, std::size_t from, std::size_t to, unsigned char v) {
    for (std::size_t i = from; i < to; ++i)
        if (p[i] != v) return false;
    return true;
}

void memory() {
    const long page = sysconf(_SC_PAGESIZE);
    std::printf("      page size %ld, processors %d\n", page, pf::cpu_count());
    constexpr std::size_t kBytes = 64u << 20;  // (the EE session's block)
    auto* p = static_cast<unsigned char*>(pf::memory_reserve(kBytes));
    check("64 MB reserved", p != nullptr);
    if (p == nullptr) return;
    check("reserved memory is zeros", pf::memory_commit(p, kBytes) && all(p, 0, kBytes, 0));
    std::memset(p, 0xa5, kBytes);
    const std::size_t half = kBytes / 2;
    pf::memory_discard(p, half, kBytes);
    check("discarded memory is zeros again", all(p, half, kBytes, 0));
    check("the memory before it is kept", all(p, 0, half, 0xa5));
    pf::memory_release(p, kBytes);
    // (more of it, 64 MB at a time, touched, all given back: 512 MB at most, a game's need and well under where the console's
    // system is said to step in, about 870 MB on a PS5 Pro)
    std::vector<void*> more;
    while (more.size() < kMore) {
        void* m = pf::memory_reserve(kBytes);
        if (m == nullptr) break;
        for (std::size_t i = 0; i < kBytes; i += 4096) static_cast<unsigned char*>(m)[i] = 1;
        more.push_back(m);
        std::printf("      %zu MB held\n", more.size() * 64);
        std::fflush(stdout);
    }
    check("more memory held", more.size() == kMore);
    for (void* m : more) pf::memory_release(m, kBytes);
}

void switches() {
    const unsigned was = _mm_getcsr();
    check("the coroutine's stack", pf::coroutine_create(kStack));
    _mm_setcsr(was | kTowardZero);
    pf::coroutine_start(co_entry);
    pf::coroutine_resume();
    check("the coroutine runs and yields", g_steps == 1);
    check("it has the caller's float mode", (g_co_csr & kTowardZero) == kTowardZero);
    pf::coroutine_resume();
    check("it continues and ends", g_steps == 2);
    _mm_setcsr(was);

    g_host = pf::fiber_host();
    g_a = pf::fiber_create(kStack, fiber_a, nullptr);
    g_b = pf::fiber_create(kStack, fiber_b, nullptr);
    check("two fibers", g_a != nullptr && g_b != nullptr);
    if (g_a == nullptr || g_b == nullptr) return;
    for (int i = 0; i < 1000; ++i) pf::fiber_switch(g_host, g_a);
    bool ordered = g_order.size() == 2000;
    for (std::size_t i = 0; ordered && i < g_order.size(); ++i) ordered = g_order[i] == (i % 2 == 0 ? 'a' : 'b');
    check("they run in turn, 1000 times", ordered);
    pf::fiber_destroy(g_a);
    pf::fiber_destroy(g_b);
}

void threads() {
    std::uint64_t id = 0;
    double ms = 0;
    std::thread t([&] {
        pf::set_thread_name("a name longer than fifteen");
        id = pf::thread_id();
        volatile double x = 1;
        for (int i = 0; i < 20000000; ++i) x = x * 1.0000001;
        ms = pf::thread_cpu_ms();
    });
    t.join();
    check("a thread with an id of its own", id != 0 && id != pf::thread_id());
    check("a thread's CPU time", ms > 0);
    std::printf("      20 million products in %.1f ms\n", ms);
    const auto t0 = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const double slept = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("      a sleep of 50 ms took %.2f ms\n", slept);
    check("the steady clock and sleep", slept >= 49.0 && slept < 500.0);
}

void files() {
    std::error_code ec;
    const auto dir = pf::config_dir();
    std::filesystem::create_directories(dir, ec);
    std::printf("      the settings' folder: %s\n", dir.c_str());
    check("the settings' folder made", std::filesystem::is_directory(dir, ec));
    const auto file = dir / "smoke.txt";
    check("a file written", pf::write_file_replace(file, std::string("first")));
    check("and replaced by a rename", pf::write_file_replace(file, std::string("the second")));
    std::string back;
    std::getline(std::ifstream(file), back);
    check("read back", back == "the second");
    if (std::FILE* f = pf::open_file(file, "rb"); f != nullptr) {
        char b[7] = {};
        check("read at an offset", pf::read_at(f, 4, b, 6) == 6 && std::strcmp(b, "second") == 0);
        std::fclose(f);
    } else {
        check("read at an offset", false);
    }
    const std::byte* data = nullptr;
    std::size_t size = 0;
    const bool mapped = pf::map_file(file, &data, &size);
    check("mapped", mapped && size == 10 && std::memcmp(data, "the second", 10) == 0);
    if (mapped) pf::unmap_file(data, size);
    std::filesystem::remove(file, ec);
}
}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::printf("rac::platform\n");
    switches();
    threads();
    files();
    memory();
    if (g_failed == 0) std::printf("PASS\n");
    else std::printf("FAIL %d\n", g_failed);
    std::fflush(stdout);
    return g_failed == 0 ? 0 : 1;
}
