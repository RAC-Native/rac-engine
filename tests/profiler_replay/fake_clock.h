// tests/profiler_replay/fake_clock.h - force-included (-include) into rac/profiler/host_profiler.cpp by run.sh: the profiler's
// only clock, std::chrono::steady_clock, becomes the replay's (a counter the replayer advances), so a run of the same events
// gives the same numbers. It needs no seam in the profiler: the old code (a git archive) replays as it is.
#pragma once
#include <chrono>
#include <cstdint>

namespace rac_replay {
std::int64_t now_ns();  // (replay.cpp)
}

namespace std::chrono {
struct rac_replay_steady_clock {
    using duration = std::chrono::nanoseconds;
    using rep = duration::rep;
    using period = duration::period;
    using time_point = std::chrono::time_point<rac_replay_steady_clock, duration>;
    static constexpr bool is_steady = true;
    static time_point now() noexcept { return time_point(duration(rac_replay::now_ns())); }
};
}  // namespace std::chrono
#define steady_clock rac_replay_steady_clock
