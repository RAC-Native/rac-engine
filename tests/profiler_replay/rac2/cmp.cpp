// tests/profiler_replay/rac2/cmp.cpp - the same events through rac2's own profiler (rac2::prof, from rac2-native-game's tree,
// read only) and the engine's with rac2's zones.def (rac::prof): each frame's stage times, GPU lanes and vsyncs compared,
// then the summaries (each lane's work and waits, the frame times). docs/profiler-lanes.md, L4's proof before rac2 switches.
// Built by run.sh with fake_clock.h force-included into both profilers.
#include <rac/profiler/host_profiler.h>
#include <rac/platform/platform.h>

#include "profiler/host_profiler.h"  // (rac2's)
#include "platform/platform.h"

#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace {
std::int64_t g_ns = 1'000'000'000;
thread_local double t_cpu_ms = 0;
std::atomic<std::uint64_t> g_next_tid{4000};
thread_local std::uint64_t t_tid = 0;
uint32_t g_rng = 777;
uint32_t rnd(uint32_t n) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return (g_rng >> 8) % n;
}
void tick(uint32_t us) {
    g_ns += static_cast<std::int64_t>(us) * 1000;
    t_cpu_ms += us * 0.0009;
}
class Lane {
public:
    explicit Lane(std::function<void()> init) : th_([this] { loop(); }) { run(std::move(init)); }
    ~Lane() {
        run(nullptr);
        th_.join();
    }
    void run(std::function<void()> f) {
        std::unique_lock<std::mutex> lk(m_);
        job_ = std::move(f);
        has_ = true;
        cv_.notify_all();
        cv_.wait(lk, [this] { return !has_; });
    }

private:
    void loop() {
        bool first = true;
        for (;;) {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [this] { return has_; });
            std::function<void()> f = std::move(job_);
            const bool stop = !f && !first;
            first = false;
            if (f) f();
            has_ = false;
            cv_.notify_all();
            if (stop) return;
        }
    }
    std::mutex m_;
    std::condition_variable cv_;
    std::function<void()> job_;
    bool has_ = false;
    std::thread th_;
};

// a zone in both profilers (rac2's stage ids are the engine's first ones, in the same order)
struct Both {
    int z;
    explicit Both(int st) : z(rac::prof::begin(static_cast<rac::prof::Stage>(st))) { rac2::prof::detail::zone_begin(static_cast<rac2::prof::Stage>(st)); }
    ~Both() {
        rac2::prof::detail::zone_end();
        rac::prof::end(z);
    }
};
std::vector<int> g_stages[rac2::prof::kLaneCount];
void zones(int lane, int depth) {
    const std::vector<int>& st = g_stages[lane];
    const int n = 1 + static_cast<int>(rnd(3));
    for (int i = 0; i < n; ++i) {
        Both b(st[rnd(static_cast<uint32_t>(st.size()))]);
        tick(30 + rnd(800));
        if (depth < 2 && rnd(3) == 0) zones(lane, depth + 1);
        tick(10 + rnd(200));
    }
    tick(rnd(60));
}
}  // namespace

namespace rac_replay {
std::int64_t now_ns() { return g_ns; }
}

#define FAKE_PLATFORM(NS)                                                                                                         \
    namespace NS {                                                                                                                \
    std::uint64_t thread_id() {                                                                                                   \
        if (t_tid == 0) t_tid = g_next_tid++;                                                                                     \
        return t_tid;                                                                                                             \
    }                                                                                                                             \
    double thread_cpu_ms() { return t_cpu_ms; }                                                                                   \
    bool process_memory(ProcessMemory* out) {                                                                                     \
        out->resident = 512ull << 20;                                                                                             \
        return true;                                                                                                              \
    }                                                                                                                             \
    double process_cpu_ms() { return static_cast<double>(g_ns) * 1.5e-6; }                                                       \
    int cpu_count() { return 16; }                                                                                                \
    bool process_threads(std::vector<ThreadTime>* out) {                                                                          \
        out->clear();                                                                                                             \
        return true;                                                                                                              \
    }                                                                                                                             \
    bool gpu_client_info(GpuClientInfo* out) {                                                                                    \
        out->ok = false;                                                                                                          \
        return false;                                                                                                             \
    }                                                                                                                             \
    }
FAKE_PLATFORM(rac::platform)
#if RAC2_PLATFORM_ALIAS  // (rac2's native/1.0: its rac2::platform is the engine's, `namespace platform = ::rac::platform`)
namespace rac::platform {
void set_thread_name(const char*) {}
}
#else
FAKE_PLATFORM(rac2::platform)
namespace rac2::platform {
void set_thread_name(const char*) {}
}
#endif
namespace rac2::prof {
void sample_thread_named(const char*) {}
}

int main(int argc, char** argv) {
    const int frames = argc > 1 ? std::atoi(argv[1]) : 600;
    for (int i = 0; i < rac2::prof::kStageCount; ++i) g_stages[rac2::prof::stage_info(i).lane].push_back(i);
    int bad = 0, checked = 0;
    auto check = [&](bool ok, const char* what, unsigned long long f, double a, double b) {
        ++checked;
        if (!ok && ++bad <= 8) std::fprintf(stderr, "frame %llu %s: rac2 %.6f, engine %.6f\n", f, what, a, b);
    };
    for (int i = 0; i < rac2::prof::kStageCount; ++i)  // (the stages the same, in the same order)
        check(std::string(rac2::prof::stage_info(i).name) == rac::prof::stage_info(i).name && rac2::prof::stage_info(i).lane == rac::prof::stage_lane(i) &&
                  rac2::prof::stage_info(i).wait == rac::prof::stage_info(i).wait,
              rac2::prof::stage_info(i).name, 0, i, i);
    auto info = [](auto* r, void*) {
        r->gpu_name = "fake GPU";
        r->gpu_driver = "fake driver";
        r->mtl_mem = true;
        r->mtl_allocated = 64ull << 20;
    };
    rac2::prof::set_gpu_info([](rac2::prof::Resources* r, void* u) { decltype(info){}(r, u); }, nullptr);
    rac::prof::set_gpu_info([](rac::prof::Resources* r, void* u) { decltype(info){}(r, u); }, nullptr);
    rac2::prof::gpu_unavailable("no timestamps here");
    rac::prof::gpu_unavailable("no timestamps here");
    rac2::prof::set_pinned(true);
    rac::prof::set_pinned(true);
    rac2::prof::thread_name("window (main)");
    rac::prof::thread_name("window (main)");
    std::vector<Lane*> lanes(rac2::prof::kLaneCount, nullptr);
    for (int l = 1; l < rac2::prof::kLaneCount; ++l)
        lanes[static_cast<size_t>(l)] = new Lane([l] {
            rac::prof::lane_attach(static_cast<rac::prof::Lane>(l));
            rac2::prof::thread_name(rac2::prof::lane_name(l));
            rac::prof::thread_name(rac::prof::lane_name(l));
        });
    for (int f = 0; f < frames; ++f) {
        rac2::prof::frame_mark();
        rac::prof::frame_mark();
        if (f > 1) {
            const rac2::prof::FrameRec& a = rac2::prof::history_at(rac2::prof::history_size() - 1);
            const rac::prof::FrameRec& b = rac::prof::history_at(rac::prof::history_size() - 1);
            check(std::abs(a.period - b.period) < 1e-6, "period", a.index, a.period, b.period);
            for (int i = 0; i < rac2::prof::kStageCount; ++i) check(std::abs(a.stage[i] - b.cpu[i]) < 1e-5, rac2::prof::stage_info(i).name, a.index, a.stage[i], b.cpu[i]);
            for (int g = 0; g < rac2::prof::kGpuLaneCount; ++g) {
                check(std::abs(a.gpu[g] - b.gpu_lane[g]) < 1e-5, rac2::prof::gpu_lane_name(g), a.index, a.gpu[g], b.gpu_lane[g]);
                check(a.gpu_n[g] == b.gpu_lane_n[g], "command buffers", a.index, a.gpu_n[g], b.gpu_lane_n[g]);
            }
            check(a.vsyncs == b.steps, "vsyncs", a.index, a.vsyncs, b.steps);
        }
        tick(20);
        zones(rac2::prof::kLaneMain, 0);
        lanes[rac2::prof::kLaneGame]->run([] {
            zones(rac2::prof::kLaneGame, 0);
            for (int v = static_cast<int>(rnd(3)); v > 0; --v) {
                rac2::prof::vsync_mark();
                rac::prof::vsync_mark();
                tick(5);
            }
        });
        for (int l = 2; l < rac2::prof::kLaneCount; ++l) lanes[static_cast<size_t>(l)]->run([l] { zones(l, 0); });
        lanes[rac2::prof::kLaneDraw]->run([] {
            for (int k = static_cast<int>(rnd(4)); k > 0; --k) {
                const int g = static_cast<int>(rnd(rac2::prof::kGpuLaneCount));
                const double b = static_cast<double>(g_ns) * 1e-6 - 3.0 + rnd(1000) * 1e-3, d = rnd(4000) * 1e-3;
                rac2::prof::gpu_time(static_cast<rac2::prof::GpuLane>(g), b, b + d, b - 0.5);
                rac::prof::gpu_time(static_cast<rac::prof::GpuLane>(g), b, b + d, b - 0.5);
            }
        });
        zones(rac2::prof::kLaneMain, 0);
        tick(200 + rnd(3000));
    }
    const rac2::prof::Summary a = rac2::prof::summarize(500);
    const rac::prof::Summary b = rac::prof::summarize(500);
    check(a.frames == b.frames, "summary frames", 0, a.frames, b.frames);
    check(std::abs(a.fps - b.fps) < 1e-6 && std::abs(a.period_p99 - b.period_p99) < 1e-6 && std::abs(a.low1_fps - b.low1_fps) < 1e-6, "fps / p99 / 1% low", 0, a.fps, b.fps);
    for (int l = 0; l < rac2::prof::kLaneCount; ++l) {
        check(std::abs(a.busy[l] - b.lane_busy[l]) < 1e-5, "lane work", 0, a.busy[l], b.lane_busy[l]);
        check(std::abs(a.waits[l] - b.lane_wait[l]) < 1e-5, "lane waits", 0, a.waits[l], b.lane_wait[l]);
    }
    for (int g = 0; g < rac2::prof::kGpuLaneCount; ++g) check(std::abs(a.gpu[g] - b.gpu_lane[g]) < 1e-5, "GPU lane", 0, a.gpu[g], b.gpu_lane[g]);
    check(a.bottleneck == b.lane_bound, "the busiest", 0, a.bottleneck, b.lane_bound);
    {  // (RAC_PROF_GPU_INFO, RAC_PROF_RENAME: rac2's set_gpu_info and name_gs_lane)
        std::FILE* null = std::fopen("/dev/null", "w");
        rac2::prof::dump(null, 60);
        rac::prof::dump(null, 60, false);
        std::fclose(null);
        const rac2::prof::Resources& ra = rac2::prof::resources();
        const rac::prof::Resources& rb = rac::prof::resources();
        check(ra.gpu_name == rb.gpu_name && rb.gpu_name == "fake GPU" && ra.gpu_driver == rb.gpu_driver && ra.mtl_mem == rb.mtl_mem &&
                  ra.mtl_allocated == rb.mtl_allocated,
              "set_gpu_info's resources", 0, 0, 0);
        check(ra.gpu_note == rb.gpu_note && rb.gpu_note == "no timestamps here", "the GPU note", 0, 0, 0);
        rac2::prof::name_gs_lane("MRP reader", "MRP reader");
        rac::prof::rename_lane(rac::prof::kLaneGs, "MRP reader");
        rac::prof::rename_stage(rac::prof::kGsReplica, "MRP reader");
        check(std::string(rac2::prof::lane_name(rac2::prof::kLaneGs)) == rac::prof::lane_name(rac::prof::kLaneGs) &&
                  std::string(rac2::prof::stage_info(rac2::prof::kGsReplica).name) == rac::prof::stage_info(rac::prof::kGsReplica).name,
              "name_gs_lane / rename_lane + rename_stage", 0, 0, 0);
    }
    std::printf("rac2 against the engine: %d checks, %d differ; the busiest %d / %d\n", checked, bad, a.bottleneck, b.lane_bound);
    for (Lane* l : lanes) delete l;
    return bad == 0 ? 0 : 1;
}
