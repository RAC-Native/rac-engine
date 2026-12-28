// tests/jobs: the work cut and done (rac/jobs/job_pool.h): each piece once, the same whatever the threads, in the caller's float rounding,
// an error in one told to the caller, two callers at once.
#include <rac/jobs/job_pool.h>

#include <algorithm>
#include <atomic>
#include <cfenv>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace jobs = rac::jobs;

namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))

// whether [0, n) in pieces of `grain` came each item once, each piece where it should start and end
bool each_once(std::size_t n, std::size_t grain) {
    const auto times = std::make_unique<std::atomic<int>[]>(n + 1);
    std::atomic<std::size_t> pieces{0};
    std::atomic<bool> right{true};
    const std::size_t g = grain == 0 ? 1 : grain;
    jobs::parallel_for(n, grain, [&](std::size_t b, std::size_t e) {
        if (b % g != 0 || e != std::min(n, b + g) || b >= e) right = false;
        ++pieces;
        for (std::size_t i = b; i < e; ++i) ++times[i];
    });
    for (std::size_t i = 0; i < n; ++i) right = right && times[i] == 1;
    return right && pieces == jobs::chunks(n, g);
}
volatile float g_one = 1.0f, g_three = 3.0f;
}  // namespace

int main() {
    const char* asked = std::getenv("RAC9_JOBS");
    CHECK(jobs::threads() >= 1 && (asked == nullptr || jobs::threads() == std::atoi(asked)));
    for (const std::size_t n : {0u, 1u, 2u, 7u, 64u, 1000u, 100003u})
        for (const std::size_t grain : {0u, 1u, 3u, 64u, 5000u, 200000u}) CHECK(each_once(n, grain));
    for (int i = 0; i < 20000; ++i)  // (many small ones: a worker late from the one before does nothing of the next)
        if (!each_once(static_cast<std::size_t>(i % 9), 1)) {
            CHECK(!"a small one");
            break;
        }

    // the game's thread rounds toward zero: so do they, and back to theirs after
    const float near = g_one / g_three;
    for (const int mode : {FE_TOWARDZERO, FE_TONEAREST, FE_TOWARDZERO}) {
        std::fesetround(mode);
        const float want = g_one / g_three;
        std::atomic<int> other{0};
        jobs::parallel_for(200, 1, [&](std::size_t, std::size_t) {
            if (g_one / g_three != want) ++other;
            std::this_thread::yield();
        });
        CHECK(other == 0 && (want == near) == (mode == FE_TONEAREST));
    }
    std::fesetround(FE_TONEAREST);

    // an error in a piece reaches the caller, and the pool goes on
    for (int i = 0; i < 50; ++i) {
        std::string what;
        try {
            jobs::parallel_for(40, 1, [](std::size_t b, std::size_t) {
                if (b == 17) throw std::runtime_error("the 17th");
            });
        } catch (const std::exception& e) {
            what = e.what();
        }
        CHECK(what == "the 17th" && each_once(100, 7));
    }

    // two threads at once (the game's and the drawing's)
    std::atomic<int> wrong{0};
    std::vector<std::thread> callers;
    for (int t = 0; t < 2; ++t)
        callers.emplace_back([&] {
            for (int i = 0; i < 500; ++i) wrong += !each_once(300, 5);
        });
    for (std::thread& t : callers) t.join();
    CHECK(wrong == 0);
    std::printf("jobs (%d threads): %s\n", jobs::threads(), g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
