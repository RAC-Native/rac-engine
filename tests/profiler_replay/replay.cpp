// tests/profiler_replay/replay.cpp - feeds rac::prof a fixed sequence of events and lets it write what it writes: the
// dump (stdout), the CSV and the Chrome trace (<PREFIX>PROFILER_DUMP / _CSV / _TRACE, set here). Built by run.sh twice,
// against two engine trees: the outputs compared byte for byte (docs/profiler-lanes.md section 4).
//
// The events: frames of the main thread's zones (nested, the stages chosen by a fixed generator among the game's own), the
// game thread's zones (on a thread of its own, game_thread_attach), the workers' jobs (each worker a thread), counters, the
// GPU's timestamps through a GpuApi of the replay's. Every thread runs only when the main thread hands it a step and waits
// for it: the order of events is the same on every run. The clock (fake_clock.h), the threads' CPU times, ids and the
// process's resources (rac::platform, defined here) are the replay's.
#include <rac/profiler/host_profiler.h>
#include <rac/platform/platform.h>
#include <rac_game_config.h>

#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
std::int64_t g_ns = 1'000'000'000;  // (only the stepping thread moves it: one thread runs at a time)
thread_local double t_cpu_ms = 0;
std::atomic<std::uint64_t> g_next_tid{4000};
thread_local std::uint64_t t_tid = 0;

uint32_t g_rng = 12345;
uint32_t rnd(uint32_t n) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return (g_rng >> 8) % n;
}
// time goes on by `us` microseconds, on the calling thread's CPU too (most of it)
void tick(uint32_t us) {
    g_ns += static_cast<std::int64_t>(us) * 1000;
    t_cpu_ms += us * 0.0009;
}

// a thread that runs the steps it is handed, one at a time, while the hander waits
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
        bool first = true;  // (the first step: the thread's set-up, run as the others; an empty one stops only later)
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

// the GPU: a timestamp is the clock when it is written, plus a lag; every slot read back at once
constexpr int kMaxSlots = 64, kMaxQ = 4096;
std::vector<std::uint64_t> g_ts;
int g_per_slot = 0;
rac::prof::GpuApi g_gpu = {
    "Replay",
    [](int slots, int per_slot) {
        g_per_slot = per_slot;
        g_ts.assign(static_cast<size_t>(slots) * static_cast<size_t>(per_slot), 0);
        return slots <= kMaxSlots && per_slot <= kMaxQ;
    },
    [](int) {},
    [](int slot, int q) { g_ts[static_cast<size_t>(slot * g_per_slot + q)] = static_cast<std::uint64_t>(g_ns + 250'000 + q * 7'000); },
    [](int slot, int n, std::uint64_t* ns) {
        for (int i = 0; i < n; ++i) ns[i] = g_ts[static_cast<size_t>(slot * g_per_slot + i)];
        return true;
    },
    [] { return static_cast<double>(g_ns - 400'000) * 1e-6; },
    [](rac::prof::Resources*) {},
    [](std::vector<rac::prof::GlOwnerRow>*) {},
};

// The zones' forms: the token's (begin / end(z)), and with the lane work's step 1 (RAC_PROF_LANES_STEP) the same events
// through end() and Phases every other time: an engine with them must give what the token's forms give on one without.
void zones(int depth) {  // (the main thread's or the game thread's: nested zones of the game's stages)
    const int n = 1 + static_cast<int>(rnd(3));
    const bool phases = (g_rng & 0x100) != 0;  // (a run of phases: no gap between its zones, on either side)
#if RAC_PROF_LANES_STEP >= 1
    rac::prof::Phases ph;
#endif
    for (int i = 0; i < n; ++i) {
        auto st = static_cast<rac::prof::Stage>(rnd(rac::prof::kStageCount));
#if RAC_PROF_LANES
        if (rac::prof::stage_lane(st) != rac::prof::kLaneMain) st = rac::prof::kEvents;  // (the lanes' stages are their threads')
#endif
#if RAC_PROF_LANES_STEP >= 1
        int z = -1;
        if (phases) ph.to(st);
        else z = rac::prof::begin(st);
#else
        const int z = rac::prof::begin(st);
#endif
        tick(50 + rnd(900));
        if (depth < 3 && rnd(3) == 0) zones(depth + 1);
#if RAC_PROF_EVENTS
        if (rnd(4) == 0) rac::prof::count(static_cast<rac::prof::Counter>(rnd(rac::prof::kCounterCount)), 1 + rnd(5));
#endif
        tick(20 + rnd(300));
#if RAC_PROF_LANES_STEP >= 1
        if (phases) {
            if (i + 1 == n) ph.stop();  // (the others: closed by the next to(), at this same time)
#if RAC_PROF_LANES
        } else if (z >= 0 && (i & 1) != 0) {
            rac::prof::end();
#endif
        } else {
            rac::prof::end(z);
        }
#else
        rac::prof::end(z);
#endif
        const uint32_t gap = rnd(80);
        tick(phases ? 0 : gap);
    }
}
#if RAC_PROF_LANES
// A lane's thread: runs of zones of its own stages (Phases, end() and the token's form in turn), and its account of their
// self times, the frame's, to check the profiler's against. One zone of the sound's lane stays open across the frame_mark:
// it is the frame's where it ends.
std::vector<int> g_lane_stages[rac::prof::kLaneCount];
double g_expect[rac::prof::kLaneCount][2] = {};  // (this frame's: work, waits)
int g_open_audio = -1;
double g_open_audio_t0 = 0;
void lane_zones(int lane) {
    const std::vector<int>& st = g_lane_stages[lane];
    if (st.empty()) return;
    const int n = 1 + static_cast<int>(rnd(3));
    rac::prof::Phases ph;
    const int form = static_cast<int>(rnd(3));
    for (int i = 0; i < n; ++i) {
        const int stage = st[rnd(static_cast<uint32_t>(st.size()))];
        const int64_t t0 = g_ns;
        int z = -1;
        if (form == 0) ph.to(static_cast<rac::prof::Stage>(stage));
        else z = rac::prof::begin(static_cast<rac::prof::Stage>(stage));
        tick(30 + rnd(700));
        int64_t child = 0;
        if (rnd(3) == 0) {  // (a child zone: its time is its own stage's, not the parent's)
            const int c = st[rnd(static_cast<uint32_t>(st.size()))];
            const int64_t c0 = g_ns;
            const int cz = rac::prof::begin(static_cast<rac::prof::Stage>(c));
            tick(10 + rnd(300));
            rac::prof::end(cz);
            child = g_ns - c0;
            g_expect[lane][rac::prof::stage_info(c).wait ? 1 : 0] += static_cast<double>(child) * 1e-6;
        }
        tick(10 + rnd(100));
        if (form == 0) {
            if (i + 1 == n) ph.stop();
        } else if (form == 1) {
            rac::prof::end();
        } else {
            rac::prof::end(z);
        }
        g_expect[lane][rac::prof::stage_info(stage).wait ? 1 : 0] += static_cast<double>(g_ns - t0 - child) * 1e-6;
    }
}
#endif
}  // namespace

namespace rac_replay {
std::int64_t now_ns() { return g_ns; }
}  // namespace rac_replay

namespace rac::platform {
std::uint64_t thread_id() {
    if (t_tid == 0) t_tid = g_next_tid++;
    return t_tid;
}
double thread_cpu_ms() { return t_cpu_ms; }
bool process_memory(ProcessMemory* out) {
    out->resident = 512ull << 20;
    out->resident_peak = 600ull << 20;
    out->virtual_size = 4ull << 30;
    return true;
}
double process_cpu_ms() { return static_cast<double>(g_ns) * 1.5e-6; }
int cpu_count() { return 16; }
bool process_threads(std::vector<ThreadTime>* out) {
    out->clear();
    for (std::uint64_t t = 4000; t < g_next_tid; ++t) out->push_back({t, "t" + std::to_string(t), static_cast<double>(g_ns) * 1e-7 * static_cast<double>(t - 3999)});
    return true;
}
bool gpu_client_info(GpuClientInfo* out) {
    out->ok = false;
    return false;
}
}  // namespace rac::platform

int main(int argc, char** argv) {
    const int frames = argc > 1 ? std::atoi(argv[1]) : 600;
    const std::string dir = argc > 2 ? argv[2] : ".";
    const std::string pre = RAC_GAME_ENV_PREFIX;
    setenv((pre + "PROFILER_DUMP").c_str(), "200", 1);
    setenv((pre + "PROFILER_CSV").c_str(), (dir + "/frames.csv").c_str(), 1);
    setenv((pre + "PROFILER_TRACE").c_str(), (dir + "/trace.json,100,12").c_str(), 1);
#if RAC_PROF_GPU_LANES
    double gpu_expect[rac::prof::kGpuLaneCount] = {};  // (the GPU's lanes: pushed by the game, no GpuApi)
    int gpu_n_expect[rac::prof::kGpuLaneCount] = {}, vsync_expect = 0, steps_set = 0;
#else
    rac::prof::set_gpu_api(&g_gpu);
#endif
    rac::prof::thread_name("main");
    Lane game([] {
        rac::prof::game_thread_attach();
        rac::prof::thread_name("game");
    });
    std::vector<Lane*> workers;
    for (int w = 0; w < rac::prof::kWorkerCount; ++w) workers.push_back(new Lane([w] { rac::prof::thread_name(rac::prof::worker_name(w)); }));
#if RAC_PROF_LANES
    for (int i = 0; i < rac::prof::kStageCount; ++i)
        if (rac::prof::stage_lane(i) > rac::prof::kLaneMain) g_lane_stages[rac::prof::stage_lane(i)].push_back(i);
    std::vector<Lane*> lanes(rac::prof::kLaneCount, nullptr);
    for (int l = 1; l < rac::prof::kLaneCount; ++l)
        lanes[static_cast<size_t>(l)] = new Lane([l] {
            rac::prof::lane_attach(static_cast<rac::prof::Lane>(l));
            rac::prof::thread_name(rac::prof::lane_name(l));
        });
    int checked = 0, bad = 0;
#endif
    for (int f = 0; f < frames; ++f) {
        rac::prof::frame_mark();
#if RAC_PROF_LANES
        if (f > 0 && rac::prof::history_size() > 0) {  // (the frame just ended: each lane's times as the replay counted them)
            const rac::prof::FrameRec& r = rac::prof::history_at(rac::prof::history_size() - 1);
#if RAC_PROF_GPU_LANES
            for (int g = 0; g < rac::prof::kGpuLaneCount; ++g) {
                ++checked;
                if (std::abs(r.gpu_lane[g] - gpu_expect[g]) > 2e-3 || r.gpu_lane_n[g] != gpu_n_expect[g]) {
                    if (++bad <= 5)
                        std::fprintf(stderr, "GPU lane %s frame %llu: %.6f ms in %d (expected %.6f in %d)\n", rac::prof::gpu_lane_name(g),
                                     static_cast<unsigned long long>(r.index), r.gpu_lane[g], r.gpu_lane_n[g], gpu_expect[g], gpu_n_expect[g]);
                }
            }
            ++checked;
            if (r.steps != steps_set + vsync_expect && ++bad <= 5)
                std::fprintf(stderr, "frame %llu: steps %d (expected %d)\n", static_cast<unsigned long long>(r.index), r.steps, steps_set + vsync_expect);
#endif
            for (int l = 1; l < rac::prof::kLaneCount; ++l) {
                ++checked;
                if (std::abs(r.lane_busy[l] - g_expect[l][0]) > 1e-5 || std::abs(r.lane_wait[l] - g_expect[l][1]) > 1e-5) {
                    if (++bad <= 5)
                        std::fprintf(stderr, "lane %s frame %llu: work %.6f (expected %.6f), waits %.6f (expected %.6f)\n", rac::prof::lane_name(l),
                                     static_cast<unsigned long long>(r.index), r.lane_busy[l], g_expect[l][0], r.lane_wait[l], g_expect[l][1]);
                }
            }
        }
        for (auto& e : g_expect) e[0] = e[1] = 0;
#if RAC_PROF_GPU_LANES
        for (int g = 0; g < rac::prof::kGpuLaneCount; ++g) gpu_expect[g] = 0, gpu_n_expect[g] = 0;
        vsync_expect = 0;
        lanes[rac::prof::kLaneGame]->run([&] {  // (the game's vsyncs, and the command buffers read back on the drawing's thread)
            const int v = static_cast<int>(rnd(3));
            for (int k = 0; k < v; ++k) {
                tick(10);
                rac::prof::vsync_mark();
            }
            vsync_expect = v;
        });
        lanes[rac::prof::kLaneDraw]->run([&] {
            for (int k = static_cast<int>(rnd(4)); k > 0; --k) {
                const int g = static_cast<int>(rnd(rac::prof::kGpuLaneCount));
                const double b = static_cast<double>(g_ns) * 1e-6 - 3.0 + rnd(1000) * 1e-3, d = rnd(4000) * 1e-3;
                rac::prof::gpu_time(static_cast<rac::prof::GpuLane>(g), b, b + d, b - 0.5);
                gpu_expect[g] += static_cast<double>(static_cast<int64_t>(std::max(0.0, (b + d) - b) * 1000.0)) * 1e-3;  // (whole microseconds, cut: rac2's)
                ++gpu_n_expect[g];
            }
        });
#endif
        if (g_open_audio >= 0) {  // (the sound's zone left open by the frame before: it ends in this one)
            lanes[rac::prof::kLaneAudio]->run([] {
                rac::prof::end(g_open_audio);
                g_expect[rac::prof::kLaneAudio][0] += static_cast<double>(g_ns - static_cast<int64_t>(g_open_audio_t0)) * 1e-6;
                g_open_audio = -1;
            });
        }
        for (int l = 1; l < rac::prof::kLaneCount; ++l) lanes[static_cast<size_t>(l)]->run([l] { lane_zones(l); });
#endif
        tick(30);
#if RAC_PROF_GPU_LANES
        steps_set = static_cast<int>(rnd(3));
        rac::prof::frame_steps(steps_set);
#else
        rac::prof::frame_steps(static_cast<int>(rnd(3)));
#endif
        zones(0);
        game.run([] { zones(1); });
        for (int w = 0; w < rac::prof::kWorkerCount; ++w)
            if (rnd(2) == 0)
                workers[static_cast<size_t>(w)]->run([w] {
                    rac::prof::Job j(static_cast<rac::prof::Worker>(w), static_cast<int>(rnd(4)));
                    tick(100 + rnd(2000));
#if RAC_PROF_PARTS
                    {
                        rac::prof::PartTimer pt(static_cast<rac::prof::Part>(rnd(rac::prof::kPartCount)));
                        tick(50 + rnd(500));
                    }
#endif
                });
        zones(0);
#if RAC_PROF_FRAME_ACCOUNT
        if (rnd(5) == 0) rac::prof::frame_picture();
        if (rnd(7) == 0) {  // (a turn that is not a frame: its time goes on in this one)
            rac::prof::frame_hold();
            tick(100 + rnd(500));
            rac::prof::frame_mark();
            zones(1);
        }
#endif
#if RAC_PROF_LANES
        if (rnd(4) == 0)
            lanes[rac::prof::kLaneAudio]->run([] {
                g_open_audio_t0 = static_cast<double>(g_ns);
                g_open_audio = rac::prof::begin(rac::prof::kAudioMix);
                tick(100);
            });
#endif
        tick(200 + rnd(4000));
    }
    rac::prof::frame_mark();
#if RAC_PROF_LANES
    std::fprintf(stderr, "lanes: %d frame lanes checked, %d differ\n", checked, bad);
    for (Lane* l : lanes) delete l;
    if (bad != 0) return 1;
#endif
    rac::prof::shutdown();
    for (Lane* l : workers) delete l;
    std::fflush(stdout);
    return 0;
}
