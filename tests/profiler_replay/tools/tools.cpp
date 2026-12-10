// tests/profiler_replay/tools/tools.cpp: L5's tools (RAC_KNOB_PROFILER_TOOLS 1) on a real clock: a "drawing" thread with vsyncs, the sampler
// (RACT_SAMPLE_PROF) and the stall dump (RACT_STALL_DUMP with RACT_STALL_TEST). run.sh builds it and checks both.
#include <rac/profiler/host_profiler.h>
#include <rac/profiler/stall_dump.h>
#include <thread>
#include <cstdlib>
#include <chrono>
static volatile double sink;
int main() {
    rac::stall::start([] { return rac::prof::vsyncs_total(); });
    std::thread g([] {
        rac::prof::thread_name("drawing");
        for (std::uint64_t v = 1;; ++v) {
            for (int i = 0; i < 200000; ++i) sink = sink + i * 0.5;
            rac::prof::vsync_mark();
            rac::stall::test_point(v); if (v == 60) std::exit(0);
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    });
    g.join();
}
#include <rac/platform/platform.h>
#include <atomic>
namespace rac::platform {
std::uint64_t thread_id() { static std::atomic<std::uint64_t> n{1}; thread_local std::uint64_t t = n++; return t; }
double thread_cpu_ms() { return 0; }
bool process_memory(ProcessMemory*) { return false; }
double process_cpu_ms() { return 0; }
int cpu_count() { return 1; }
bool process_threads(std::vector<ThreadTime>* o) { o->clear(); return false; }
bool gpu_client_info(GpuClientInfo* o) { o->ok = false; return false; }
}
