// tests/platform: the stacks a game's frame runs on (rac/platform/platform.h): the coroutine, resumed by one thread or (RAC_KNOB_COROUTINE
// 1) by several, and the fibers. What each keeps across a switch: its locals, its float rounding, an exception in flight.
#include "check.h"

#include <rac/platform/platform.h>

#include <cfenv>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace platform = rac::platform;

namespace {

std::string g_said;
volatile float g_one = 1.0f, g_three = 3.0f;  // (divided at run time, in the rounding of the moment)
float third() { return g_one / g_three; }

// a frame that needs a deep stack, its parts checked on the way back up
int deep(int n) {
    volatile char block[4096];
    for (std::size_t i = 0; i < sizeof block; i += 512) block[i] = static_cast<char>(n);
    if (n % 64 == 0) platform::coroutine_yield();
    const int below = n == 0 ? 0 : deep(n - 1);
    int bad = below;
    for (std::size_t i = 0; i < sizeof block; i += 512) bad += block[i] != static_cast<char>(n);
    return bad;
}

void coroutine() {
    CHECK(platform::coroutine_create(std::size_t{8} << 20));
    CHECK(platform::coroutine_create(std::size_t{8} << 20));  // (there already)
    platform::coroutine_start([] {
        g_said += "a";
        platform::coroutine_yield();
        g_said += "c";
        platform::coroutine_yield();
        g_said += "e";
    });
    platform::coroutine_resume(), g_said += "b";
    platform::coroutine_resume(), g_said += "d";
    platform::coroutine_resume(), g_said += "f";
    CHECK(g_said == "abcdef");
    // started again after it ended, many times (each level load)
    for (int i = 0; i < 1000; ++i) {
        platform::coroutine_start([] { platform::coroutine_yield(), g_said = "again"; });
        g_said.clear();
        platform::coroutine_resume();
        CHECK(g_said.empty());
        platform::coroutine_resume();
        CHECK(g_said == "again");
    }
    static int bad = -1;
    platform::coroutine_start([] { bad = deep(1000); });  // (4 MB of it)
    for (int i = 0; i < 17; ++i) platform::coroutine_resume();
    CHECK(bad == 0);
    // an exception thrown and caught on it, a yield while it is handled
    static std::string caught;
    platform::coroutine_start([] {
        try {
            throw std::runtime_error("on the coroutine");
        } catch (const std::exception& e) {
            platform::coroutine_yield();
            caught = e.what();
        }
    });
    platform::coroutine_resume();
    try {
        throw std::runtime_error("on the host");
    } catch (const std::exception& e) {
        CHECK(std::string(e.what()) == "on the host");
    }
    platform::coroutine_resume();
    CHECK(caught == "on the coroutine");
}

// the coroutine has the rounding of the thread that starts it (the EE's, toward zero), kept while the host goes back to its own
void rounding() {
    static float inside[2];
    const float near = third();
    std::fesetround(FE_TOWARDZERO);
    const float down = third();
    CHECK(near != down);
    platform::coroutine_start([] {
        inside[0] = third();
        platform::coroutine_yield();
        inside[1] = third();
    });
    platform::coroutine_resume();
    CHECK(third() == down);
    platform::coroutine_resume();
    CHECK(inside[0] == down && inside[1] == down);
    std::fesetround(FE_TONEAREST);
    CHECK(third() == near);
}

#if COROUTINE == 1
void several_threads() {
    static std::vector<int> steps;
    platform::coroutine_start([] {
        for (int i = 0; i < 100; ++i) steps.push_back(i), platform::coroutine_yield();
    });
    for (int i = 0; i < 101; ++i) {
        if (i % 2 == 0) platform::coroutine_resume();
        else std::thread([] { platform::coroutine_resume(); }).join();
    }
    CHECK(steps.size() == 100 && steps.back() == 99);
}
#endif

struct Ring {
    std::vector<platform::Fiber*> all;
    std::string said;
    int laps = 0;
};
struct Seat {
    Ring* ring;
    std::size_t at;
};
void fibers() {
    static Ring ring;
    static Seat seats[3];
    const auto entry = [](void* p) {
        const Seat s = *static_cast<Seat*>(p);
        for (;;) {
            s.ring->said += static_cast<char>('a' + s.at);
            const bool last = s.at + 1 == s.ring->all.size();
            platform::fiber_switch(s.ring->all[s.at], last ? platform::fiber_host() : s.ring->all[s.at + 1]);
        }
    };
    for (std::size_t i = 0; i < 3; ++i) {
        seats[i] = {&ring, i};
        ring.all.push_back(platform::fiber_create(256 * 1024, entry, &seats[i]));
        CHECK(ring.all.back() != nullptr);
    }
    for (int i = 0; i < 3; ++i) platform::fiber_switch(platform::fiber_host(), ring.all[0]);
    CHECK(ring.said == "abcabcabc");
    platform::fiber_switch(platform::fiber_host(), platform::fiber_host());  // (to itself: nothing)
    for (platform::Fiber* f : ring.all) platform::fiber_destroy(f);
    platform::fiber_destroy(nullptr), platform::fiber_destroy(platform::fiber_host());
    // made and destroyed over and over (a game's threads end with their level), some never run
    for (int i = 0; i < 500; ++i) {
        ring.all = {platform::fiber_create(64 * 1024, entry, &seats[0])};
        if (ring.all[0] == nullptr) return CHECK(!"a fiber's stack");
        if (i % 2 == 0) platform::fiber_switch(platform::fiber_host(), ring.all[0]);
        platform::fiber_destroy(ring.all[0]);
    }
}

}  // namespace

int main() {
    coroutine();
    rounding();
#if COROUTINE == 1
    several_threads();
#endif
    fibers();
    return finished("coroutine");
}
