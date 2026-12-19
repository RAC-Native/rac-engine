// rac/profiler/host_profiler.cpp — the host's frame profiler: see host_profiler.h.
#include <rac/profiler/host_profiler.h>

#include <rac/core/env.h>

// RAC_KNOB_PROFILER_GL (unset: 1): OpenGL's side, its timestamp queries, memory figures and object scan (glad, GLFW's
// loader). 0: none of it, the GPU side only through set_gpu_api (a game drawing with Vulkan or Metal and no GLFW: rac2,
// Deadlocked); without it the frames carry no GPU times
#if !defined(RAC_KNOB_PROFILER_GL)
#define RAC_KNOB_PROFILER_GL 1
#endif
#if RAC_KNOB_PROFILER_GL
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#else
#include <cstdint>
using GLint = int;
using GLuint = unsigned int;
using GLuint64 = std::uint64_t;
#endif

#include <rac/platform/platform.h>
#if defined(__WIIU__)
#include <coreinit/thread.h>
#endif
#if RAC_KNOB_PROFILER_TOOLS
#include <rac/profiler/sample_prof.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>

namespace rac::prof {

namespace {

constexpr uint32_t rgb(uint32_t r, uint32_t g, uint32_t b) { return 0xff000000u | (b << 16) | (g << 8) | r; }  // (ImGui's ABGR)

#if RAC_PROF_RENAME
StageInfo kStages[kStageCount] = {  // (not const: rename_stage)
#else
const StageInfo kStages[kStageCount] = {
#endif
#define RAC_PROF_STAGE(id, name, wait, gpu, game, r, g, b) {name, wait, gpu, rgb(r, g, b), game},
#include <rac/profiler/zones.def>
};
const char* const kWorkerNames[kWorkerCount] = {
#define RAC_PROF_WORKER(id, name) name,
#include <rac/profiler/zones.def>
};
#if RAC_PROF_PARTS
const char* const kPartNames[kPartCount] = {
#define RAC_PROF_PART(id, name) name,
#include <rac/profiler/zones.def>
};
#endif
#if RAC_PROF_LANES
#if RAC_PROF_RENAME
const char* kLaneNames[kLaneCount] = {  // (not const: rename_lane)
#else
const char* const kLaneNames[kLaneCount] = {
#endif
    "main",
#define RAC_PROF_LANE(id, name) name,
#include <rac/profiler/zones.def>
};
struct StageLanes {
    int lane[kStageCount] = {};
    StageLanes() {
#define RAC_PROF_STAGE_LANE(stage, ln) lane[stage] = ln;
#include <rac/profiler/zones.def>
    }
};
const StageLanes kStageLanes;
constexpr int kLaneTrack = 20;  // (a trace's track of lane l: kLaneTrack + l)
#endif
#if RAC_PROF_JOB_TRACKS
constexpr int kJobTrack = 10;  // (a trace's track of the job pool's worker k: kJobTrack + k)
#endif

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct ZoneRec {
    int16_t stage = 0, parent = -1;
    double t0 = 0, t1 = 0;
};
// The GPU's time line cut at each boundary of a GPU-timed zone into segments, each given to the innermost GPU-timed
// zone open over it (-1: none, the GPU's "no stage": idle, or the few commands outside the stages).
struct Seg {  // (consecutive segments share their boundary's timestamp)
    int16_t stage = -1;
    int q0 = -1, q1 = -1;
};

constexpr int kSlots = 32;     // the frames whose GPU results may be in flight (a hidden or uncapped window runs far ahead of the GPU)
constexpr int kQueries = RAC_PROF_QUERIES;  // the timestamps one frame may take (one a GPU stage boundary)
struct Slot {
    bool pending = false;
    uint64_t frame = 0;
    int nq = 0;
    bool done = false;  // (the frame's last segment closed)
    GLuint q[kQueries] = {};
    std::vector<Seg> segs;
    double calib = 0;  // (tracing: the CPU's ms minus the GPU's at the frame's start)
    bool trace = false;
};

struct TraceEv {
    const char* name;
    int track;  // 0 the main thread, 1 the GPU, 2 + w the workers (RAC_PROF_JOB_TRACKS: the job pool's, kJobTrack + lane), 9 the frames
    double ts, dur;
};

constexpr int kHistory = 1200;

struct State {
    bool init = false;
    int dump_every = 0;  // <PREFIX>PROFILER_DUMP
    std::FILE* csv = nullptr;  // <PREFIX>PROFILER_CSV
    // <PREFIX>PROFILER_TRACE=<file>[,<from>[,<frames>]]
    std::string env_trace_path;
    uint64_t env_trace_from = 0;
    int env_trace_frames = 0;
    bool requested = false, pinned = false, frozen = false;
#if RAC_PROF_FRAME_ACCOUNT
    bool hold = false;  // (frame_hold: the next frame_mark is not a frame's end)
#endif
    bool want_prev = false;
    uint64_t frame_index = 0;
    bool rec = false;
    double t_frame0 = 0, main_cpu0 = 0;
#if RAC_PROF_FRAME_ACCOUNT
    int steps = 0, pictures = 0;
#else
    int steps = 0;
#endif
    double cpu[kStageCount] = {};
    std::vector<ZoneRec> zones;
    int stack[64] = {};
    int depth = 0;
    // the game thread's zones (game_thread_attach), their stages' self times; indices from kGameZone0
    double gcpu[kStageCount] = {};
    std::vector<ZoneRec> gzones;
    int gstack[64] = {};
    int gdepth = 0;
    bool gl_ready = false;
    Slot slots[kSlots];
    int cur = -1;
    std::vector<FrameRec> hist;
    int hist_head = 0, hist_n = 0;
    // tracing
    std::string trace_path, trace_msg;
    uint64_t trace_from = 0, trace_to = 0;
    bool tracing = false, trace_frame = false;
    double trace_t0 = 0;
    std::vector<TraceEv> trace;
    // resources
    Resources res;
    double res_t = 0, drm_t = 0;
    std::unordered_map<uint64_t, double> thread_prev;
    double proc_cpu_prev = -1, drm_engine_prev = -1;
    bool gl_ext_checked = false;
    // the GPU's results: read back, dropped (not back after kSlots frames), and their age when read (frames)
    uint64_t gpu_read = 0, gpu_dropped = 0, gpu_age_sum = 0;
#if RAC_PROF_EVENTS
    // (M41) the counters since the last dump, by GPU stage (kStageCount: none open), and the recorded frames they cover
    uint64_t cnt[kStageCount + 1][kCounterCount] = {};
    uint64_t cnt_frames = 0;
#endif
};
State& S() {
    static State s;
    return s;
}

std::mutex g_jobs_mutex;  // (the trace's events from the workers; the thread names)
std::atomic<int64_t> g_wbusy_us[kWorkerCount], g_wcpu_us[kWorkerCount];
#if RAC_PROF_PARTS
std::atomic<int64_t> g_part_ns[kPartCount];
#endif
std::atomic<bool> g_trace_on{false};
std::vector<TraceEv> g_worker_trace;
std::unordered_map<uint64_t, std::string> g_thread_names;
#if RAC_PROF_LANES || RAC_PROF_GPU_LANES || RAC_PROF_VSYNC
// (the lanes', the GPU lanes' and the vsyncs' trace events: only the traced frames', as rac2's; the main thread sets it)
std::atomic<bool> g_trace_window{false};
#endif
#if RAC_PROF_VSYNC
std::atomic<int> g_vsyncs{0};
std::atomic<uint64_t> g_vsync_total{0};
double g_last_vsync = 0;  // (tracing: the last vsync's time; under g_jobs_mutex)
#endif
#if RAC_PROF_GPU_LANES
const char* const kGpuLaneNames[kGpuLaneCount] = {
#define RAC_PROF_GPU_LANE(id, name) name,
#include <rac/profiler/zones.def>
};
constexpr int kGpuLaneTrack = 30, kVsyncTrack = 29;  // (a trace's tracks: GPU lane g, 30 + g; the game's vsyncs)
std::atomic<int64_t> g_gpu_lane_us[kGpuLaneCount];
std::atomic<int> g_gpu_lane_n[kGpuLaneCount];
struct GpuEv {
    int lane;
    double begin, end, submit;
};
std::vector<GpuEv> g_gpu_trace;  // (under g_jobs_mutex)
std::string g_gpu_note;          // (gpu_unavailable; under g_jobs_mutex)
#if RAC_PROF_GPU_INFO
GpuInfoFn g_gpu_info = nullptr;  // (set_gpu_info)
void* g_gpu_info_user = nullptr;
#endif
#elif RAC_PROF_VSYNC
constexpr int kVsyncTrack = 29;
#endif
#if defined(__WIIU__)
// (the Wii U: no thread-local storage, its executables take none - the main thread and the game thread told by their
// OSThread: with the game's update on a thread of its own, a shared flag sent the main thread's zones to the game thread's
// stack. From rac1-native-game port/wiiu 58ad18c)
struct ThreadFlag {
    std::atomic<void*> who{nullptr};
    operator bool() const { return who.load(std::memory_order_relaxed) == OSGetCurrentThread(); }
    ThreadFlag& operator=(bool on) {
        who.store(on ? OSGetCurrentThread() : nullptr, std::memory_order_relaxed);
        return *this;
    }
};
ThreadFlag t_main, t_game;
#else
thread_local bool t_main = false;
thread_local bool t_game = false;
#endif
#if RAC_PROF_LANES
// a lane's thread (lane_attach): its open zones, each with its children's time (its self time = its time minus theirs);
// the stages' self times summed by every lane's thread until the frame_mark that takes them
struct LaneOpen {
    int16_t stage;
    double t0, child;
};
constexpr int kLaneDepth = 32;
thread_local int t_lane = -1;
thread_local LaneOpen t_lstack[kLaneDepth];
thread_local int t_ldepth = 0;
std::atomic<int64_t> g_lane_ns[kStageCount];
#endif
constexpr int kGameZone0 = 1 << 20;  // (a game thread zone's index: kGameZone0 + its place in State::gzones)

std::mutex g_gl_mutex;
std::map<std::pair<int, unsigned>, const char*> g_gl_owner;
const GpuApi* g_api = nullptr;  // (M23, set_gpu_api: Vulkan's timestamps and memory; none: OpenGL's)
bool g_api_ok = false;

// the CSV's first row (the stages' names quoted: some hold commas)
void csv_header(std::FILE* f) {
#if RAC_PROF_FRAME_ACCOUNT
    std::fprintf(f, "frame,period_ms,steps,pictures,main_cpu_ms,cpu_other_ms,gpu_ok,gpu_busy_ms,gpu_span_ms,gpu_other_ms,prepare_total_ms");
#else
    std::fprintf(f, "frame,period_ms,steps,main_cpu_ms,cpu_other_ms,gpu_ok,gpu_busy_ms,gpu_span_ms,gpu_other_ms");
#endif
    for (int i = 0; i < kStageCount; ++i) std::fprintf(f, ",\"cpu: %s\"", kStages[i].name);
    for (int i = 0; i < kStageCount; ++i)
        if (kStages[i].gpu) std::fprintf(f, ",\"gpu: %s\"", kStages[i].name);
    for (int w = 0; w < kWorkerCount; ++w) std::fprintf(f, ",\"busy: %s\",\"cpu: %s\"", kWorkerNames[w], kWorkerNames[w]);
#if RAC_PROF_PARTS
    for (int p = 0; p < kPartCount; ++p) std::fprintf(f, ",\"part: %s\"", kPartNames[p]);
#endif
#if RAC_PROF_LANES
    for (int l = 0; l < kLaneCount; ++l) std::fprintf(f, ",\"lane busy: %s\",\"lane wait: %s\"", kLaneNames[l], kLaneNames[l]);
#endif
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < kGpuLaneCount; ++g) std::fprintf(f, ",\"gpu lane: %s\",\"gpu lane n: %s\"", kGpuLaneNames[g], kGpuLaneNames[g]);
#endif
    std::fprintf(f, "\n");
}

void env_init(State& s) {
    if (s.init) return;
    s.init = true;
    s.hist.resize(kHistory);
    if (const char* d = std::getenv(RAC_ENV("PROFILER_DUMP"))) s.dump_every = std::max(1, std::atoi(d) > 0 ? std::atoi(d) : 120);
    if (const char* c = std::getenv(RAC_ENV("PROFILER_CSV"))) {
        s.csv = std::fopen(c, "w");
        if (s.csv != nullptr) {
            csv_header(s.csv);
        }
    }
    if (const char* t = std::getenv(RAC_ENV("PROFILER_TRACE"))) {
        const char* comma = std::strchr(t, ',');
        s.env_trace_path = comma != nullptr ? std::string(t, comma) : std::string(t);
        unsigned long long from = 120;
        int frames = 300;
        if (comma != nullptr) std::sscanf(comma + 1, "%llu,%d", &from, &frames);
        s.env_trace_from = from;
        s.env_trace_frames = std::max(1, frames);
    }
}

FrameRec* hist_find(State& s, uint64_t index) {
    for (int k = 0; k < std::min(s.hist_n, kSlots + 4); ++k) {
        FrameRec& r = s.hist[static_cast<size_t>((s.hist_head - 1 - k + kHistory) % kHistory)];
        if (r.index == index) return &r;
    }
    return nullptr;
}

#if RAC_PROF_FRAME_ACCOUNT
// the frame's preparation: its stage with the stages its zone holds (a stage's own time leaves out the stages inside it)
double prepare_total(const FrameRec& r) {
    return 0.0
#define RAC_PROF_PREPARE(stage) + r.cpu[stage]
#include <rac/profiler/zones.def>
        ;
}
#endif

void csv_row(std::FILE* f, const FrameRec& r) {
#if RAC_PROF_FRAME_ACCOUNT
    std::fprintf(f, "%llu,%.4f,%d,%d,%.4f,%.4f,%d,%.4f,%.4f,%.4f,%.4f", static_cast<unsigned long long>(r.index), r.period, r.steps, std::max(1, r.pictures), r.main_cpu, r.cpu_other, r.gpu_ok ? 1 : 0, r.gpu_busy, r.gpu_span,
                 r.gpu_other, prepare_total(r));
#else
    std::fprintf(f, "%llu,%.4f,%d,%.4f,%.4f,%d,%.4f,%.4f,%.4f", static_cast<unsigned long long>(r.index), r.period, r.steps, r.main_cpu, r.cpu_other, r.gpu_ok ? 1 : 0, r.gpu_busy, r.gpu_span,
                 r.gpu_other);
#endif
    for (int i = 0; i < kStageCount; ++i) std::fprintf(f, ",%.4f", r.cpu[i]);
    for (int i = 0; i < kStageCount; ++i)
        if (kStages[i].gpu) std::fprintf(f, ",%.4f", r.gpu[i]);
    for (int w = 0; w < kWorkerCount; ++w) std::fprintf(f, ",%.4f,%.4f", r.worker_busy[w], r.worker_cpu[w]);
#if RAC_PROF_PARTS
    for (int p = 0; p < kPartCount; ++p) std::fprintf(f, ",%.4f", r.part[p]);
#endif
#if RAC_PROF_LANES
    for (int l = 0; l < kLaneCount; ++l) std::fprintf(f, ",%.4f,%.4f", r.lane_busy[l], r.lane_wait[l]);
#endif
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < kGpuLaneCount; ++g) std::fprintf(f, ",%.4f,%d", r.gpu_lane[g], r.gpu_lane_n[g]);
#endif
    std::fprintf(f, "\n");
}

// a frame's slot read back when its last timestamp is there (never waited for); false: not yet
bool slot_read(State& s, Slot& sl, bool drop_if_not_ready) {
    if (!sl.pending) return true;
    GLint avail = 0;
    std::vector<GLuint64> ts(static_cast<size_t>(sl.nq), 0);
    if (g_api != nullptr) {  // (Vulkan: the slot's timestamps all at once, when the last is there)
        if (sl.nq > 0 && g_api->read(static_cast<int>(&sl - s.slots), sl.nq, ts.data())) avail = 1;
    }
#if RAC_KNOB_PROFILER_GL
    else if (sl.nq > 0) {
        glGetQueryObjectiv(sl.q[sl.nq - 1], GL_QUERY_RESULT_AVAILABLE, &avail);
    }
#endif
    if (avail == 0 && !drop_if_not_ready) return false;
    sl.pending = false;
    FrameRec* r = hist_find(s, sl.frame);
    if (avail == 0) {  // (dropped: its results never waited for)
        ++s.gpu_dropped;
        if (r != nullptr && s.csv != nullptr) csv_row(s.csv, *r);
        return true;
    }
    ++s.gpu_read;
    s.gpu_age_sum += s.frame_index - sl.frame;
#if RAC_KNOB_PROFILER_GL
    if (g_api == nullptr)
        for (int i = 0; i < sl.nq; ++i) glGetQueryObjectui64v(sl.q[i], GL_QUERY_RESULT, &ts[static_cast<size_t>(i)]);
#endif
    auto ms = [&ts](int a, int b) { return static_cast<double>(static_cast<int64_t>(ts[static_cast<size_t>(b)] - ts[static_cast<size_t>(a)])) * 1e-6; };
    double gpu[kStageCount] = {};
    double busy = 0;
    int first = -1, last = -1;
    for (const Seg& g : sl.segs) {
        if (g.q0 < 0 || g.q1 < 0) continue;
        const double d = std::max(0.0, ms(g.q0, g.q1));
        if (g.stage >= 0) {
            gpu[g.stage] += d;
#if RAC_PROF_EVENTS
            if (g.stage != kGpuSplitGap) busy += d;  // (M41: the GPU idle between a frame's parts is not its work)
#else
            busy += d;
#endif
        }
        if (first < 0) first = g.q0;
        last = g.q1;
        if (sl.trace && d > 0.0005)
            s.trace.push_back({g.stage >= 0 ? kStages[g.stage].name : "(no stage)", 1, static_cast<double>(ts[static_cast<size_t>(g.q0)]) * 1e-6 + sl.calib, d});
    }
    if (r != nullptr) {
        for (int i = 0; i < kStageCount; ++i) r->gpu[i] = gpu[i];
        r->gpu_busy = busy;
        r->gpu_span = first >= 0 ? ms(first, last) : 0.0;
        r->gpu_other = std::max(0.0, r->gpu_span - busy);
        r->gpu_ok = true;
        if (s.csv != nullptr) csv_row(s.csv, *r);
    }
    return true;
}

void trace_write(State& s) {
    s.tracing = false;
    g_trace_on.store(false);
    {
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
        s.trace.insert(s.trace.end(), g_worker_trace.begin(), g_worker_trace.end());
        g_worker_trace.clear();
#if RAC_PROF_GPU_LANES
        // (the GPU's clock against the steady clock: a command buffer cannot start before it was submitted, so the offset is the
        // largest submit - begin, exact for those that found the GPU idle)
        double offset = -1e300;
        for (const GpuEv& g : g_gpu_trace) offset = std::max(offset, g.submit - g.begin);
        for (const GpuEv& g : g_gpu_trace) s.trace.push_back({kGpuLaneNames[g.lane], kGpuLaneTrack + g.lane, g.begin + offset, g.end - g.begin});
        g_gpu_trace.clear();
#endif
#if RAC_PROF_VSYNC
        g_last_vsync = 0;
#endif
    }
    std::FILE* f = std::fopen(s.trace_path.c_str(), "w");
    if (f == nullptr) {
        s.trace_msg = "could not write " + s.trace_path;
        s.trace.clear();
        return;
    }
    std::fprintf(f, "{\"displayTimeUnit\":\"ms\",\"traceEvents\":[\n");
    const char* tracks[] = {"main thread (CPU)", "GPU",
#define RAC_PROF_TRACK(name) name,
#include <rac/profiler/zones.def>
    };
    for (int t = 0; t < static_cast<int>(std::size(tracks)); ++t) std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"%s\"}},\n", t, tracks[t]);
    std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":9,\"name\":\"thread_name\",\"args\":{\"name\":\"host frames\"}},\n");
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < kGpuLaneCount; ++g)
        std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"GPU: %s\"}},\n", kGpuLaneTrack + g, kGpuLaneNames[g]);
#endif
#if RAC_PROF_VSYNC
    std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"game vsyncs\"}},\n", kVsyncTrack);
#endif
#if RAC_PROF_LANES
    for (int l = 1; l < kLaneCount; ++l)
        std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"lane: %s\"}},\n", kLaneTrack + l, kLaneNames[l]);
#endif
#if RAC_PROF_JOB_TRACKS
    std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"game thread\"}},\n", 2 + kWorkerGame);
    for (int k = 0; k < 16; ++k)
        std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"job worker %d\"}},\n", kJobTrack + k, k + 1);
#endif
    bool first = true;
    for (const TraceEv& e : s.trace) {
        std::fprintf(f, "%s{\"ph\":\"X\",\"pid\":1,\"tid\":%d,\"name\":\"%s\",\"ts\":%.3f,\"dur\":%.3f}", first ? "" : ",\n", e.track, e.name, (e.ts - s.trace_t0) * 1000.0,
                     std::max(0.0, e.dur) * 1000.0);
        first = false;
    }
    std::fprintf(f, "\n]}\n");
    std::fclose(f);
    char m[512];
    std::snprintf(m, sizeof m, "wrote %s (%zu events, frames %llu-%llu)", s.trace_path.c_str(), s.trace.size(), static_cast<unsigned long long>(s.trace_from),
                  static_cast<unsigned long long>(s.trace_to - 1));
    s.trace_msg = m;
    std::fprintf(stderr, "[profiler] trace: %s\n", m);
    s.trace.clear();
}

void gl_ext_check(State& s) {
    if (s.gl_ext_checked) return;
    s.gl_ext_checked = true;
    if (g_api != nullptr) return;  // (Vulkan: its own names, GpuApi::resources)
#if RAC_KNOB_PROFILER_GL
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; ++i) {
        const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (e == nullptr) continue;
        if (std::strcmp(e, "GL_NVX_gpu_memory_info") == 0) s.res.nvx = true;
        if (std::strcmp(e, "GL_ATI_meminfo") == 0) s.res.ati = true;
    }
    if (const GLubyte* r = glGetString(GL_RENDERER)) s.res.gl_renderer = reinterpret_cast<const char*>(r);
    if (const GLubyte* v = glGetString(GL_VENDOR)) s.res.gl_vendor = reinterpret_cast<const char*>(v);
#endif
}

void resources_sample(State& s, bool force) {
    const double t = now_ms();
    if (!force && s.res_t != 0 && t - s.res_t < 500.0) return;
    const double dt = s.res_t != 0 ? t - s.res_t : 0.0;
    s.res_t = t;
    Resources& R = s.res;
    R.sampled_at = t * 1e-3;
    R.cpus = platform::cpu_count();
    std::vector<platform::ThreadTime> th;
    if (platform::process_threads(&th)) {
        std::unordered_map<uint64_t, double> now_map;
        std::vector<ThreadRow> rows;
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
        for (const platform::ThreadTime& x : th) {
            now_map[x.tid] = x.cpu_ms;
            ThreadRow row;
            row.tid = x.tid;
            const auto it = g_thread_names.find(x.tid);
            row.ours = it != g_thread_names.end();
            row.name = row.ours ? it->second : (x.name.empty() ? "thread " + std::to_string(x.tid) : x.name);
            const auto pv = s.thread_prev.find(x.tid);
            row.cpu_pct = (pv != s.thread_prev.end() && dt > 0) ? std::max(0.0, x.cpu_ms - pv->second) / dt * 100.0 : 0.0;
            rows.push_back(std::move(row));
        }
        std::sort(rows.begin(), rows.end(), [](const ThreadRow& a, const ThreadRow& b) { return a.cpu_pct > b.cpu_pct; });
        R.threads = std::move(rows);
        s.thread_prev = std::move(now_map);
    }
    const double pc = platform::process_cpu_ms();
    R.process_cpu_pct = (s.proc_cpu_prev >= 0 && dt > 0) ? (pc - s.proc_cpu_prev) / dt * 100.0 : 0.0;
    s.proc_cpu_prev = pc;
    platform::ProcessMemory pm;
    if (platform::process_memory(&pm)) {
        R.rss = pm.resident;
        R.rss_peak = pm.resident_peak;
        R.virt = pm.virtual_size;
    }
    if (s.drm_t == 0 || t - s.drm_t >= 1000.0 || force) {  // (the DRM's file descriptors read once a second)
        platform::GpuClientInfo g;
        R.drm = platform::gpu_client_info(&g);
        if (R.drm) {
            R.drm_driver = g.driver;
            R.drm_vram = g.vram;
            R.drm_gtt = g.gtt;
            R.dev_vram_total = g.vram_total;
            R.dev_vram_used = g.vram_used;
            R.dev_gtt_total = g.gtt_total;
            R.dev_gtt_used = g.gtt_used;
            if (g.engine_ms >= 0 && s.drm_engine_prev >= 0 && s.drm_t != 0) R.gpu_busy_pct = (g.engine_ms - s.drm_engine_prev) / (t - s.drm_t) * 100.0;
            s.drm_engine_prev = g.engine_ms;
        }
        s.drm_t = t;
    }
    gl_ext_check(s);
    if (g_api != nullptr && g_api->resources != nullptr) g_api->resources(&R);
#if RAC_PROF_GPU_INFO
    {
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
        R.gpu_note = g_gpu_note;
    }
    if (g_gpu_info != nullptr) g_gpu_info(&R, g_gpu_info_user);
#endif
#if RAC_KNOB_PROFILER_GL
    if (R.nvx) {
        GLint v = 0;
        glGetIntegerv(0x9047, &v);  // GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX (KiB)
        R.nvx_dedicated = static_cast<uint64_t>(v) * 1024;
        glGetIntegerv(0x9048, &v);  // GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX
        R.nvx_total = static_cast<uint64_t>(v) * 1024;
        glGetIntegerv(0x9049, &v);  // GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX
        R.nvx_available = static_cast<uint64_t>(v) * 1024;
        glGetIntegerv(0x904B, &v);  // GPU_MEMORY_INFO_EVICTED_MEMORY_NVX
        R.nvx_evicted = static_cast<uint64_t>(v) * 1024;
    }
    if (R.ati) {
        GLint v[4] = {};
        glGetIntegerv(0x87FC, v);  // TEXTURE_FREE_MEMORY_ATI: the pool's free KiB first
        R.ati_tex_free = static_cast<uint64_t>(v[0]) * 1024;
        glGetIntegerv(0x87FB, v);  // VBO_FREE_MEMORY_ATI
        R.ati_vbo_free = static_cast<uint64_t>(v[0]) * 1024;
        glGetIntegerv(0x87FD, v);  // RENDERBUFFER_FREE_MEMORY_ATI
        R.ati_rb_free = static_cast<uint64_t>(v[0]) * 1024;
    }
#endif
}

// a boundary of the GPU's segments: one timestamp, the open segment's end and the next one's start (given to `stage`;
// -2: the frame's end). No flush: a flush per boundary made the driver submit (and the GPU drain) dozens of times a frame,
// a run 50 % slower. So a segment's time is the GPU's from its first command to its last, and holds the GPU's idle wait
// for the CPU to record and submit them when the GPU is ahead (CPU-bound frames); GPU-bound, the GPU's queue is never
// empty and the segments are its work
void gpu_boundary(State& s, int stage) {
    if (s.cur < 0) return;
#if !RAC_KNOB_PROFILER_GL
    if (g_api == nullptr) return;  // (no GPU side: no timestamps, the slot never pending)
#endif
    Slot& sl = s.slots[s.cur];
    if (sl.done) return;
    if (sl.nq >= kQueries) {
        sl.done = true;
        return;
    }
    const int q = sl.nq++;
    if (g_api != nullptr) g_api->write(s.cur, q);
#if RAC_KNOB_PROFILER_GL
    else glQueryCounter(sl.q[q], GL_TIMESTAMP);
#endif
    if (!sl.segs.empty() && sl.segs.back().q1 < 0) sl.segs.back().q1 = q;
    if (stage == -2 || sl.nq + 2 >= kQueries) {  // (the frame's end, or no queries left: the rest not timed)
        sl.done = true;
        return;
    }
    Seg g;
    g.stage = static_cast<int16_t>(stage);
    g.q0 = q;
    sl.segs.push_back(g);
}
// the innermost GPU-timed zone open (the stack's top down), -1 none
int gpu_stage_open(const State& s) {
    for (int d = s.depth - 1; d >= 0; --d) {
        const int st = s.zones[static_cast<size_t>(s.stack[d])].stage;
        if (kStages[st].gpu) return st;
    }
    return -1;
}

}  // namespace

namespace detail {
std::atomic<bool> g_on{false};
uint32_t g_zone_gen = 0;

int zone_begin(Stage st) {
    State& s = S();
    if (t_game) {  // (the game thread's own stack; its stages are the CPU's only)
        if (!s.rec || s.gdepth >= 64) return -1;
        ZoneRec z;
        z.stage = static_cast<int16_t>(st);
        z.parent = static_cast<int16_t>(s.gdepth > 0 ? s.gstack[s.gdepth - 1] : -1);
        z.t0 = now_ms();
        const int idx = static_cast<int>(s.gzones.size());
        s.gzones.push_back(z);
        s.gstack[s.gdepth++] = idx;
        return kGameZone0 + idx;
    }
#if RAC_PROF_LANES
    if (t_lane >= 0) {  // (a lane's thread: its own stack, any frame)
        if (t_ldepth >= kLaneDepth) return -1;
        t_lstack[t_ldepth] = {static_cast<int16_t>(st), now_ms(), 0.0};
        return kLaneZone0 + t_ldepth++;
    }
#endif
    if (!t_main || !s.rec || s.depth >= 64) return -1;
    ZoneRec z;
    z.stage = static_cast<int16_t>(st);
    z.parent = static_cast<int16_t>(s.depth > 0 ? s.stack[s.depth - 1] : -1);
    if (kStages[st].gpu && gpu_stage_open(s) != st) gpu_boundary(s, st);
    z.t0 = now_ms();
    const int idx = static_cast<int>(s.zones.size());
    s.zones.push_back(z);
    s.stack[s.depth++] = idx;
    return idx;
}

void zone_end(int idx) {
    State& s = S();
#if RAC_PROF_LANES
    if (idx >= kLaneZone0) {  // (its own place in the stack: a zone left open inside it is closed with it)
        const int d = idx - kLaneZone0;
        if (t_lane < 0 || d >= t_ldepth) return;
        const double t1 = now_ms();
        while (t_ldepth > d) {
            const LaneOpen& z = t_lstack[--t_ldepth];
            const double incl = t1 - z.t0;
            g_lane_ns[z.stage].fetch_add(static_cast<int64_t>(std::max(0.0, incl - z.child) * 1e6), std::memory_order_relaxed);  // (rac2's rounding)
            if (t_ldepth > 0) t_lstack[t_ldepth - 1].child += incl;
            if (g_trace_window.load(std::memory_order_relaxed)) {
                std::lock_guard<std::mutex> lk(g_jobs_mutex);
                g_worker_trace.push_back({kStages[z.stage].name, kLaneTrack + t_lane, z.t0, incl});
            }
        }
        return;
    }
#endif
    if (idx >= kGameZone0) {
        const int gi = idx - kGameZone0;
        if (!t_game || gi >= static_cast<int>(s.gzones.size())) return;
        ZoneRec& z = s.gzones[static_cast<size_t>(gi)];
        z.t1 = now_ms();
        const double incl = z.t1 - z.t0;
        s.gcpu[z.stage] += incl;
        if (z.parent >= 0) s.gcpu[s.gzones[static_cast<size_t>(z.parent)].stage] -= incl;
        for (int d = s.gdepth - 1; d >= 0; --d)
            if (s.gstack[d] == gi) {
                s.gdepth = d;
                break;
            }
        if (s.trace_frame) {
            std::lock_guard<std::mutex> lk(g_jobs_mutex);
            g_worker_trace.push_back({kStages[z.stage].name, 2 + kWorkerGame, z.t0, incl});
        }
        return;
    }
    if (!t_main || idx >= static_cast<int>(s.zones.size())) return;  // (a main thread's zone ended on the game thread: left)  // (a frame_mark inside the zone: it belongs to no frame now)
    ZoneRec& z = s.zones[static_cast<size_t>(idx)];
    z.t1 = now_ms();
    const double incl = z.t1 - z.t0;
    s.cpu[z.stage] += incl;
    if (z.parent >= 0) s.cpu[s.zones[static_cast<size_t>(z.parent)].stage] -= incl;
    const int16_t st = z.stage;
    for (int d = s.depth - 1; d >= 0; --d)  // (its own place in the stack: a zone left open inside it is closed with it)
        if (s.stack[d] == idx) {
            s.depth = d;
            break;
        }
    if (kStages[st].gpu) {
        const int open = gpu_stage_open(s);
        if (open != st) gpu_boundary(s, open);
    }
    if (s.trace_frame) s.trace.push_back({kStages[z.stage].name, 0, z.t0, incl});
}

#if RAC_PROF_LANES
void zone_end_top() {
    const State& s = S();
#if RAC_PROF_LANES
    if (t_lane >= 0) {
        if (t_ldepth > 0) zone_end(kLaneZone0 + t_ldepth - 1);
        return;
    }
#endif
    if (t_game) {
        if (s.gdepth > 0) zone_end(kGameZone0 + s.gstack[s.gdepth - 1]);
    } else if (t_main && s.depth > 0) {
        zone_end(s.stack[s.depth - 1]);
    }
}
#endif

void job_begin(int, double* t0, double* c0) {
    *t0 = now_ms();
    *c0 = platform::thread_cpu_ms();
}

void job_end(int w, double t0, double c0, int lane) {
    const double t1 = now_ms();
    g_wbusy_us[w].fetch_add(static_cast<int64_t>((t1 - t0) * 1000.0), std::memory_order_relaxed);
    g_wcpu_us[w].fetch_add(static_cast<int64_t>((platform::thread_cpu_ms() - c0) * 1000.0), std::memory_order_relaxed);
    if (g_trace_on.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
#if RAC_PROF_JOB_TRACKS
        g_worker_trace.push_back({w == kWorkerJobs ? "job" : kWorkerNames[w], w == kWorkerJobs ? kJobTrack + lane : 2 + w, t0, t1 - t0});
#else
        g_worker_trace.push_back({kWorkerNames[w], 2 + w + lane, t0, t1 - t0});
#endif
    }
}

#if RAC_PROF_PARTS
double part_now() { return now_ms(); }
void part_add(int p, double ms) { g_part_ns[p].fetch_add(static_cast<int64_t>(ms * 1e6), std::memory_order_relaxed); }
#endif
}  // namespace detail

#if RAC_PROF_EVENTS
void count(Counter c, uint64_t n) {
    if (!t_main || !on()) return;
    State& s = S();
    if (!s.rec) return;
    const int st = gpu_stage_open(s);
    s.cnt[st >= 0 ? st : kStageCount][c] += n;
}

void split_gap(bool before) {
    if (!t_main || !on()) return;
    State& s = S();
    if (!s.rec) return;
    count(kCntSplit);
    if (before) gpu_boundary(s, kGpuSplitGap);  // (the old part's last timestamp: its work done; the gap's start)
    else gpu_boundary(s, gpu_stage_open(s));     // (the new part's first: the stage open goes on)
}

bool detail_on() {
    static const bool on_ = [] {
        const char* e = std::getenv(RAC_ENV("PROF_DETAIL"));
        return e != nullptr && std::atoi(e) != 0;
    }();
    return on_;
}
#endif

const StageInfo& stage_info(int s) { return kStages[std::clamp(s, 0, kStageCount - 1)]; }
#if RAC_PROF_RENAME
void rename_stage(Stage st, const char* name) {
    if (st >= 0 && st < kStageCount && name != nullptr) kStages[st].name = name;
}
#endif
const char* worker_name(int w) { return kWorkerNames[std::clamp(w, 0, kWorkerCount - 1)]; }
#if RAC_PROF_PARTS
const char* part_name(int p) { return kPartNames[std::clamp(p, 0, kPartCount - 1)]; }
#endif

void game_thread_attach() { t_game = true; }

#if RAC_PROF_VSYNC
void vsync_mark() {
    g_vsyncs.fetch_add(1, std::memory_order_relaxed);
    g_vsync_total.fetch_add(1, std::memory_order_relaxed);
    if (g_trace_window.load(std::memory_order_relaxed)) {
        const double t = now_ms();
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
        if (g_last_vsync != 0) g_worker_trace.push_back({"vsync", kVsyncTrack, g_last_vsync, t - g_last_vsync});
        g_last_vsync = t;
    }
}
uint64_t vsyncs_total() { return g_vsync_total.load(std::memory_order_relaxed); }
#endif
#if RAC_PROF_GPU_LANES
const char* gpu_lane_name(int g) { return kGpuLaneNames[std::clamp(g, 0, kGpuLaneCount - 1)]; }
void gpu_time(GpuLane g, double begin_ms, double end_ms, double submit_ms) {
    if (!on() || g < 0 || g >= kGpuLaneCount) return;
    g_gpu_lane_us[g].fetch_add(static_cast<int64_t>(std::max(0.0, end_ms - begin_ms) * 1000.0), std::memory_order_relaxed);  // (rac2's rounding)
    g_gpu_lane_n[g].fetch_add(1, std::memory_order_relaxed);
    if (g_trace_window.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
        g_gpu_trace.push_back({g, begin_ms, end_ms, submit_ms});
    }
}
void gpu_unavailable(const char* why) {
    std::lock_guard<std::mutex> lk(g_jobs_mutex);
    g_gpu_note = why != nullptr ? why : "";
}
#if RAC_PROF_GPU_INFO
void set_gpu_info(GpuInfoFn fn, void* user) {
    g_gpu_info = fn;
    g_gpu_info_user = user;
}
#endif
#endif
#if RAC_PROF_LANES
void lane_attach(Lane l) {
    if (l > kLaneMain && l < kLaneCount) t_lane = l;
}
const char* lane_name(int l) { return kLaneNames[std::clamp(l, 0, kLaneCount - 1)]; }
#if RAC_PROF_RENAME
void rename_lane(Lane l, const char* name) {
    if (l >= 0 && l < kLaneCount && name != nullptr) kLaneNames[l] = name;
}
#endif
int stage_lane(int st) { return kStageLanes.lane[std::clamp(st, 0, kStageCount - 1)]; }
#endif

void thread_name(const char* name) {
#if RAC_KNOB_PROFILER_TOOLS
    {
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
        g_thread_names[platform::thread_id()] = name;
    }
    sample_thread_named(name);  // (<prefix>SAMPLE_PROF: sample_prof.h)
#else
    std::lock_guard<std::mutex> lk(g_jobs_mutex);
    g_thread_names[platform::thread_id()] = name;
#endif
}

void request() { S().requested = true; }
void set_pinned(bool on) { S().pinned = on; }
bool pinned() { return S().pinned; }
void set_frozen(bool on) { S().frozen = on; }
bool frozen() { return S().frozen; }
void frame_steps(int steps) { S().steps = steps; }
#if RAC_PROF_FRAME_ACCOUNT
void frame_hold() { S().hold = true; }
void frame_picture() { ++S().pictures; }
#endif

void frame_mark() {
    State& s = S();
    env_init(s);
    if (!t_main) {
        t_main = true;
#if RAC_KNOB_PROFILER_GL
        thread_name("main (game, GL)");
#else
        thread_name("main (game)");  // (no OpenGL side: rac2, Deadlocked)
#endif
    }
#if RAC_PROF_FRAME_ACCOUNT
    if (s.hold) {  // (the turn before was not a frame: the one being recorded goes on)
        s.hold = false;
        return;
    }
#endif
    const double now = now_ms();
    // the frame that ends here
    if (s.rec) {
        if (s.cur >= 0) {
            gpu_boundary(s, -2);
            Slot& sl = s.slots[s.cur];
            sl.pending = sl.nq > 0;
            sl.frame = s.frame_index;
            sl.trace = s.trace_frame;
        }
        FrameRec r;
        r.index = s.frame_index;
        r.period = now - s.t_frame0;
        double sum = 0;
        for (int i = 0; i < kStageCount; ++i) {
            r.cpu[i] = std::max(0.0, s.cpu[i]);
            sum += r.cpu[i];
        }
        r.cpu_other = std::max(0.0, r.period - sum);
        // (the game thread's stages: its update beside the main thread's drawing - counted in the stages, not in the main
        // thread's frame; its busy time in worker_busy[kWorkerGame])
        for (int i = 0; i < kStageCount; ++i) r.cpu[i] += std::max(0.0, s.gcpu[i]);
#if RAC_PROF_LANES
        // (the lanes' threads: their stages' self times since the last frame_mark; each stage's time then its lane's)
        for (int i = 0; i < kStageCount; ++i) r.cpu[i] += static_cast<double>(g_lane_ns[i].exchange(0, std::memory_order_relaxed)) * 1e-6;
        for (int i = 0; i < kStageCount; ++i) (kStages[i].wait ? r.lane_wait : r.lane_busy)[kStageLanes.lane[i]] += r.cpu[i];
#endif
        r.main_cpu = platform::thread_cpu_ms() - s.main_cpu0;
        for (int w = 0; w < kWorkerCount; ++w) {
            r.worker_busy[w] = static_cast<double>(g_wbusy_us[w].exchange(0)) * 1e-3;
            r.worker_cpu[w] = static_cast<double>(g_wcpu_us[w].exchange(0)) * 1e-3;
        }
#if RAC_PROF_PARTS
        for (int p = 0; p < kPartCount; ++p) r.part[p] = static_cast<double>(g_part_ns[p].exchange(0)) * 1e-6;
#endif
#if RAC_PROF_VSYNC
        r.steps = s.steps + g_vsyncs.exchange(0, std::memory_order_relaxed);
#else
        r.steps = s.steps;
#endif
#if RAC_PROF_GPU_LANES
        for (int g = 0; g < kGpuLaneCount; ++g) {
            r.gpu_lane[g] = static_cast<double>(g_gpu_lane_us[g].exchange(0, std::memory_order_relaxed)) * 1e-3;
            r.gpu_lane_n[g] = g_gpu_lane_n[g].exchange(0, std::memory_order_relaxed);
        }
        if (g_api == nullptr && !RAC_KNOB_PROFILER_GL) {  // (the GPU's only account: its lanes)
            r.gpu_busy = 0;
            int n = 0;
            for (int g = 0; g < kGpuLaneCount; ++g) r.gpu_busy += r.gpu_lane[g], n += r.gpu_lane_n[g];
            r.gpu_ok = n > 0;
        }
#endif
#if RAC_PROF_FRAME_ACCOUNT
        r.pictures = s.pictures;
#endif
#if RAC_PROF_EVENTS
        ++s.cnt_frames;
#endif
        if (s.trace_frame) s.trace.push_back({"host frame", 9, s.t_frame0, r.period});
        const bool keep = !s.frozen || s.dump_every > 0;
        if (keep) {
            s.hist[static_cast<size_t>(s.hist_head)] = r;
            s.hist_head = (s.hist_head + 1) % kHistory;
            s.hist_n = std::min(s.hist_n + 1, kHistory);
        }
        if (s.cur < 0 && s.csv != nullptr) csv_row(s.csv, r);
#if RAC_PROF_GPU_LANES
        else if (g_api == nullptr && !RAC_KNOB_PROFILER_GL && s.csv != nullptr) csv_row(s.csv, r);  // (no timestamps to wait for)
#endif
        s.zones.clear();
        s.depth = 0;
        s.gzones.clear();
        s.gdepth = 0;
        std::fill(std::begin(s.gcpu), std::end(s.gcpu), 0.0);
        s.rec = false;
        ++detail::g_zone_gen;
    }
    // <PREFIX>PROFILER_DUMP: the summary every n frames (below, in the new frame's "Profiler" stage)
    const bool dump_due = s.dump_every > 0 && s.frame_index > 0 && s.frame_index % static_cast<uint64_t>(s.dump_every) == 0;
    ++s.frame_index;
#if RAC_PROF_FRAME_ACCOUNT
    s.pictures = 0;
#endif
    // a trace asked for by <PREFIX>PROFILER_TRACE
    if (!s.env_trace_path.empty() && s.frame_index == s.env_trace_from) {
        trace_start(s.env_trace_path.c_str(), s.env_trace_frames);
        s.env_trace_path.clear();
    }
    if (s.tracing) {
        s.trace_frame = s.frame_index >= s.trace_from && s.frame_index < s.trace_to;
#if RAC_PROF_LANES || RAC_PROF_GPU_LANES || RAC_PROF_VSYNC
        g_trace_window.store(s.trace_frame, std::memory_order_relaxed);
#endif
        if (s.frame_index == s.trace_from) {
            s.trace_t0 = now;
            g_trace_on.store(true);
        }
        if (s.frame_index >= s.trace_to + kSlots + 1) trace_write(s);
    }
    // this frame: recorded or not
    const bool want = s.dump_every > 0 || s.csv != nullptr || s.tracing || ((s.pinned || s.requested) && !s.frozen);
    s.requested = false;
    detail::g_on.store(want, std::memory_order_relaxed);
    if (!want) {
        if (s.want_prev)
            for (Slot& sl : s.slots) sl.pending = false;  // (their results left: the next start begins anew)
        s.want_prev = false;
        s.cur = -1;
        for (int w = 0; w < kWorkerCount; ++w) g_wbusy_us[w].store(0), g_wcpu_us[w].store(0);
#if RAC_PROF_PARTS
        for (int p = 0; p < kPartCount; ++p) g_part_ns[p].store(0);
#endif
#if RAC_PROF_LANES
        for (auto& a : g_lane_ns) a.store(0, std::memory_order_relaxed);
#endif
#if RAC_PROF_GPU_LANES
        for (auto& a : g_gpu_lane_us) a.store(0, std::memory_order_relaxed);
        for (auto& a : g_gpu_lane_n) a.store(0, std::memory_order_relaxed);
#endif
#if RAC_PROF_VSYNC
        g_vsyncs.store(0, std::memory_order_relaxed);
#endif
        return;
    }
    if (!s.want_prev) {
#if RAC_PROF_LANES
        for (auto& a : g_lane_ns) a.store(0, std::memory_order_relaxed);  // (summed while off: not this frame's)
#endif
        s.thread_prev.clear();
        s.proc_cpu_prev = -1;
        s.res_t = 0;
    }
    s.want_prev = true;
    if (!s.gl_ready) {
        if (g_api != nullptr) g_api_ok = g_api->alloc(kSlots, kQueries);
#if RAC_KNOB_PROFILER_GL
        else
            for (Slot& sl : s.slots) glGenQueries(kQueries, sl.q);
#endif
        s.gl_ready = true;
    }
    s.rec = true;
    s.t_frame0 = now;
    s.main_cpu0 = platform::thread_cpu_ms();
    std::fill(std::begin(s.cpu), std::end(s.cpu), 0.0);
    s.zones.clear();
    s.depth = 0;
    std::fill(std::begin(s.gcpu), std::end(s.gcpu), 0.0);
    s.gzones.clear();
    s.gdepth = 0;
    ++detail::g_zone_gen;
    // the profiler's own work in a stage of its own: the GPU's results read back (with Mesa's GL thread, a query's
    // result is a sync with it: the driver's back-pressure, met there instead of at the next GL call that syncs), the
    // threads and the memory sampled, the dump
    const int self = detail::zone_begin(kProfiler);
    s.cur = static_cast<int>(s.frame_index % kSlots);
    if (s.gl_ready)  // (the GPU's results of the frames before, those ready, oldest first)
        for (int k = 1; k <= kSlots; ++k) {
            Slot& old = s.slots[(s.cur + k) % kSlots];
            if (old.pending && !slot_read(s, old, false)) break;
        }
    Slot& sl = s.slots[s.cur];
    if (sl.pending) slot_read(s, sl, true);  // (its results not back after kSlots frames: dropped, never waited for)
    sl.nq = 0;
    sl.segs.clear();
    sl.done = g_api != nullptr && !g_api_ok;  // (no timestamps: no GPU timings)
    if (g_api != nullptr && g_api_ok) g_api->slot_reset(s.cur);
    gpu_boundary(s, -1);  // (the frame's first segment: no stage yet)
    if (s.trace_frame) {  // (the GPU's clock against the CPU's: its timestamps placed on the trace's time line)
        if (g_api != nullptr) {
            sl.calib = g_api->now_ms != nullptr ? now_ms() - g_api->now_ms() : 0.0;
        }
#if RAC_KNOB_PROFILER_GL
        else {
            GLint64 g = 0;
            glGetInteger64v(GL_TIMESTAMP, &g);
            sl.calib = now_ms() - static_cast<double>(g) * 1e-6;
        }
#endif
    }
    resources_sample(s, false);
    if (dump_due) dump(stdout, s.dump_every, true);
    detail::zone_end(self);
}

int history_size() { return S().hist_n; }
int history_capacity() { return kHistory; }
const FrameRec& history_at(int i) {
    const State& s = S();
    return s.hist[static_cast<size_t>((s.hist_head - s.hist_n + i + kHistory * 2) % kHistory)];
}

Summary summarize(int frames) {
    Summary m;
    const int n = std::min(frames, history_size());
    if (n <= 0) return m;
    std::vector<double> periods;
    periods.reserve(static_cast<size_t>(n));
    m.period_min = 1e30;
    for (int k = history_size() - n; k < history_size(); ++k) {
        const FrameRec& r = history_at(k);
        periods.push_back(r.period);
        m.period_avg += r.period;
        m.period_min = std::min(m.period_min, r.period);
        m.period_max = std::max(m.period_max, r.period);
        for (int i = 0; i < kStageCount; ++i) {
            m.cpu[i] += r.cpu[i];
            m.cpu_max[i] = std::max(m.cpu_max[i], r.cpu[i]);
            if (kStages[i].wait) m.waits += r.cpu[i];
        }
        m.cpu_other += r.cpu_other;
        m.main_cpu += r.main_cpu;
        m.steps += r.steps;
#if RAC_PROF_FRAME_ACCOUNT
        ++m.steps_hist[std::clamp(r.steps, 0, 3)];
        m.prepare_total += prepare_total(r);
        m.pictures_fps += std::max(1, r.pictures);
#endif
        for (int w = 0; w < kWorkerCount; ++w) {
            m.worker_busy[w] += r.worker_busy[w];
            m.worker_cpu[w] += r.worker_cpu[w];
        }
#if RAC_PROF_PARTS
        for (int p = 0; p < kPartCount; ++p) m.part[p] += r.part[p];
#endif
#if RAC_PROF_LANES
        for (int l = 0; l < kLaneCount; ++l) {
            m.lane_busy[l] += r.lane_busy[l];
            m.lane_wait[l] += r.lane_wait[l];
        }
#endif
#if RAC_PROF_GPU_LANES
        for (int g = 0; g < kGpuLaneCount; ++g) {
            m.gpu_lane[g] += r.gpu_lane[g];
            m.gpu_lane_n[g] += r.gpu_lane_n[g];
        }
#endif
        if (r.gpu_ok) {
            ++m.gpu_frames;
            for (int i = 0; i < kStageCount; ++i) {
                m.gpu[i] += r.gpu[i];
                m.gpu_max[i] = std::max(m.gpu_max[i], r.gpu[i]);
            }
            m.gpu_other += r.gpu_other;
            m.gpu_busy += r.gpu_busy;
            m.gpu_span += r.gpu_span;
        }
    }
    m.frames = n;
    const double inv = 1.0 / n;
    m.period_avg *= inv;
    for (int i = 0; i < kStageCount; ++i) m.cpu[i] *= inv;
    m.cpu_other *= inv;
    m.main_cpu *= inv;
    m.steps *= inv;
#if RAC_PROF_FRAME_ACCOUNT
    m.prepare_total *= inv;
#endif
    m.waits *= inv;
    for (int w = 0; w < kWorkerCount; ++w) {
        m.worker_busy[w] *= inv;
        m.worker_cpu[w] *= inv;
    }
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < kGpuLaneCount; ++g) {
        m.gpu_lane[g] *= inv;
        m.gpu_lane_n[g] *= inv;
    }
#endif
#if RAC_PROF_LANES
    for (int l = 0; l < kLaneCount; ++l) {
        m.lane_busy[l] *= inv;
        m.lane_wait[l] *= inv;
    }
#endif
#if RAC_PROF_PARTS
    for (int p = 0; p < kPartCount; ++p) m.part[p] *= inv;
#endif
    if (m.gpu_frames > 0) {
        const double g = 1.0 / m.gpu_frames;
        for (int i = 0; i < kStageCount; ++i) m.gpu[i] *= g;
        m.gpu_other *= g;
        m.gpu_busy *= g;
        m.gpu_span *= g;
    }
    m.fps = m.period_avg > 0 ? 1000.0 / m.period_avg : 0.0;
#if RAC_PROF_FRAME_ACCOUNT
    m.pictures_fps = m.period_avg > 0 ? 1000.0 * m.pictures_fps * inv / m.period_avg : 0.0;  // (the pictures a frame over the frame's mean time)
#endif
    std::sort(periods.begin(), periods.end());
    m.period_p99 = periods[std::min(periods.size() - 1, periods.size() * 99 / 100)];
    {  // the 1 % lows: the mean of the slowest 1 % of the frames, as frames a second
        const size_t worst = std::max<size_t>(1, periods.size() / 100);
        double sw = 0;
        for (size_t i = periods.size() - worst; i < periods.size(); ++i) sw += periods[i];
        m.low1_fps = sw > 0 ? 1000.0 * static_cast<double>(worst) / sw : 0.0;
    }
    m.main_work = std::max(0.0, m.period_avg - m.waits);
    m.game_code = 0;
    for (int i = 0; i < kStageCount; ++i)
        if (kStages[i].game) m.game_code += m.cpu[i];
    // (the game thread's game code is not the main thread's work)
    m.host_work = m.worker_busy[kWorkerGame] > 0.0 ? m.main_work : std::max(0.0, m.main_work - m.game_code);
    if (S().res.gpu_busy_pct >= 0) m.gpu_kernel = S().res.gpu_busy_pct * 0.01 * m.period_avg;
    // the bottleneck: what the frame waits on. The GPU's load: the kernel's account where there is one (the timestamps'
    // can hold the GPU's waits inside a stage: an upload, a sync)
    const double P = m.period_avg;
    const double gpu_load = m.gpu_kernel >= 0 ? m.gpu_kernel : m.gpu_busy;
#define RAC_PROF_BOUND(id, stage, worker, text) double wait_##id = m.cpu[stage];  // (the game's own bottlenecks: zones.def)
#include <rac/profiler/zones.def>
#define RAC_PROF_BOUND_WAIT(id, stage) wait_##id += m.cpu[stage];
#include <rac/profiler/zones.def>
#if RAC_PROF_BOUND_LARGEST
    double wait_largest = 0.0;
#define RAC_PROF_BOUND(id, stage, worker, text) wait_largest = std::max(wait_largest, wait_##id);
#include <rac/profiler/zones.def>
#define RAC_PROF_LONGEST(wait) ((wait) >= wait_largest)
#else
#define RAC_PROF_LONGEST(wait) true
#endif
    const double cap = m.cpu[kPacing] + m.cpu[kPresent];
    char t[256];
    if ((m.gpu_frames > 0 || m.gpu_kernel >= 0) && gpu_load >= 0.85 * P) {
        m.bound = Bound::Gpu;
        std::snprintf(t, sizeof t, "GPU-bound: the GPU is busy %.2f of the frame's %.2f ms (%.0f %%)", gpu_load, P, 100.0 * gpu_load / P);
#define RAC_PROF_BOUND(id, stage, worker, text) \
    } else if (wait_##id >= 0.15 * P && RAC_PROF_LONGEST(wait_##id)) { \
        m.bound = Bound::id;                                             \
        std::snprintf(t, sizeof t, text, wait_##id, m.worker_busy[worker]);
#include <rac/profiler/zones.def>
    } else if (m.cpu[kGameThreadWait] >= 0.15 * P) {
        m.bound = Bound::GameThread;
        std::snprintf(t, sizeof t, "Bound by the game thread: the main thread waits %.2f ms a frame for the game's update (%.2f ms busy)", m.cpu[kGameThreadWait],
                      m.worker_busy[kWorkerGame]);
    } else if (m.main_work >= 0.85 * P) {
        m.bound = Bound::MainThread;
        std::snprintf(t, sizeof t, "CPU-bound on the main thread: %.2f of %.2f ms is its own work (game code %.2f, host %.2f)", m.main_work, P, m.game_code, m.host_work);
    } else if (cap >= 0.2 * P) {
        m.bound = Bound::Cap;
        std::snprintf(t, sizeof t, "Held by the frame cap / v-sync: %.2f ms a frame waiting (present %.2f, cap %.2f); the work fits in %.2f ms", cap, m.cpu[kPresent],
                      m.cpu[kPacing], P - cap);
    } else {
        std::snprintf(t, sizeof t, "No single bottleneck (main thread work %.2f, GPU %.2f, waits %.2f of %.2f ms)", m.main_work, gpu_load, m.waits, P);
    }
    m.bound_text = t;
#if RAC_PROF_LANES
    {  // the busiest of the pipeline's lanes (RAC_PROF_LANE_PIPELINE; none listed: every lane) and the GPU's lanes (rac2's rule)
        bool pipe[kLaneCount] = {}, any = false;
#define RAC_PROF_LANE_PIPELINE(ln) pipe[ln] = any = true;
#include <rac/profiler/zones.def>
        double top = 0;
        for (int l = 0; l < kLaneCount; ++l)
            if ((pipe[l] || !any) && m.lane_busy[l] > top) top = m.lane_busy[l], m.lane_bound = l;
#if RAC_PROF_GPU_LANES
        double gl = 0;
        for (int g = 0; g < kGpuLaneCount; ++g) gl += m.gpu_lane[g];
        if ((m.gpu_kernel >= 0 ? m.gpu_kernel : gl) > top) m.lane_bound = kLaneCount;
#endif
    }
#endif
    return m;
}

const Resources& resources() { return S().res; }

// ---- The GL objects ----

void gl_track(GlKind kind, unsigned name, const char* owner) {
    if (name == 0) return;
    std::lock_guard<std::mutex> lk(g_gl_mutex);
    g_gl_owner[{static_cast<int>(kind), name}] = owner;
}
void gl_track_n(GlKind kind, int n, const unsigned* names, const char* owner) {
    for (int i = 0; i < n; ++i) gl_track(kind, names[i], owner);
}

void set_gpu_api(const GpuApi* api) { g_api = api; }

void gl_scan(std::vector<GlOwnerRow>* out) {
    out->clear();
    if (g_api != nullptr) {  // (Vulkan: the renderer's own account)
        if (g_api->scan != nullptr) g_api->scan(out);
        return;
    }
#if RAC_KNOB_PROFILER_GL
    // (GL 4.5's direct-state queries: not in the 3.3 loader, looked up)
    using PfnTexParam = void(APIENTRYP)(GLuint, GLenum, GLint*);
    using PfnTexLevelParam = void(APIENTRYP)(GLuint, GLint, GLenum, GLint*);
    using PfnBufParam64 = void(APIENTRYP)(GLuint, GLenum, GLint64*);
    using PfnRbParam = void(APIENTRYP)(GLuint, GLenum, GLint*);
    static const auto tex_param = reinterpret_cast<PfnTexParam>(glfwGetProcAddress("glGetTextureParameteriv"));
    static const auto tex_level = reinterpret_cast<PfnTexLevelParam>(glfwGetProcAddress("glGetTextureLevelParameteriv"));
    static const auto buf_param = reinterpret_cast<PfnBufParam64>(glfwGetProcAddress("glGetNamedBufferParameteri64v"));
    static const auto rb_param = reinterpret_cast<PfnRbParam>(glfwGetProcAddress("glGetNamedRenderbufferParameteriv"));
    if (tex_param == nullptr || tex_level == nullptr || buf_param == nullptr || rb_param == nullptr) return;
    while (glGetError() != GL_NO_ERROR) {
    }
    std::map<std::string, GlOwnerRow> rows;
    std::lock_guard<std::mutex> lk(g_gl_mutex);
    auto owner_of = [](int kind, GLuint n) -> std::string {
        const auto it = g_gl_owner.find({kind, n});
        return it != g_gl_owner.end() ? it->second : "(untracked)";
    };
    auto bits_of = [&](GLuint t, GLint lvl) {
        GLint b = 0, sum = 0;
        const GLenum keys[] = {GL_TEXTURE_RED_SIZE, GL_TEXTURE_GREEN_SIZE, GL_TEXTURE_BLUE_SIZE, GL_TEXTURE_ALPHA_SIZE, GL_TEXTURE_DEPTH_SIZE, GL_TEXTURE_STENCIL_SIZE, GL_TEXTURE_SHARED_SIZE};
        for (GLenum k : keys) {
            b = 0;
            tex_level(t, lvl, k, &b);
            sum += b;
        }
        return sum;
    };
    // the names are small integers given in order: scanned until a long run of unused ones
    constexpr GLuint kRun = 4096;
    GLuint miss = 0;
    for (GLuint n = 1; miss < kRun && n < (1u << 22); ++n) {
        if (!glIsTexture(n)) {
            ++miss;
            continue;
        }
        miss = 0;
        GLint target = 0;
        tex_param(n, 0x1006 /* GL_TEXTURE_TARGET */, &target);
        if (target == GL_TEXTURE_BUFFER) continue;  // (its buffer counted)
        uint64_t bytes = 0;
        const uint64_t faces = target == GL_TEXTURE_CUBE_MAP ? 6 : 1;
        for (GLint lvl = 0; lvl < 16; ++lvl) {
            GLint w = 0, h = 0, d = 0, samples = 0, compressed = 0;
            tex_level(n, lvl, GL_TEXTURE_WIDTH, &w);
            if (w <= 0) break;
            tex_level(n, lvl, GL_TEXTURE_HEIGHT, &h);
            tex_level(n, lvl, GL_TEXTURE_DEPTH, &d);
            tex_level(n, lvl, GL_TEXTURE_SAMPLES, &samples);
            tex_level(n, lvl, GL_TEXTURE_COMPRESSED, &compressed);
            if (compressed) {
                GLint sz = 0;
                tex_level(n, lvl, GL_TEXTURE_COMPRESSED_IMAGE_SIZE, &sz);
                bytes += static_cast<uint64_t>(sz) * faces;
            } else {
                bytes += static_cast<uint64_t>(w) * static_cast<uint64_t>(std::max(h, 1)) * static_cast<uint64_t>(std::max(d, 1)) * static_cast<uint64_t>(std::max(samples, 1)) *
                         static_cast<uint64_t>(bits_of(n, lvl)) / 8 * faces;
            }
            if (target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY || target == GL_TEXTURE_RECTANGLE) break;
        }
        GlOwnerRow& r = rows[owner_of(kGlTexture, n)];
        ++r.textures;
        r.tex_bytes += bytes;
    }
    miss = 0;
    for (GLuint n = 1; miss < kRun && n < (1u << 22); ++n) {
        if (!glIsBuffer(n)) {
            ++miss;
            continue;
        }
        miss = 0;
        GLint64 sz = 0;
        buf_param(n, GL_BUFFER_SIZE, &sz);
        GlOwnerRow& r = rows[owner_of(kGlBuffer, n)];
        ++r.buffers;
        r.buf_bytes += static_cast<uint64_t>(std::max<GLint64>(sz, 0));
    }
    miss = 0;
    for (GLuint n = 1; miss < 1024 && n < (1u << 20); ++n) {
        if (!glIsRenderbuffer(n)) {
            ++miss;
            continue;
        }
        miss = 0;
        GLint w = 0, h = 0, samples = 0, sum = 0, b = 0;
        rb_param(n, GL_RENDERBUFFER_WIDTH, &w);
        rb_param(n, GL_RENDERBUFFER_HEIGHT, &h);
        rb_param(n, GL_RENDERBUFFER_SAMPLES, &samples);
        const GLenum keys[] = {GL_RENDERBUFFER_RED_SIZE, GL_RENDERBUFFER_GREEN_SIZE, GL_RENDERBUFFER_BLUE_SIZE, GL_RENDERBUFFER_ALPHA_SIZE, GL_RENDERBUFFER_DEPTH_SIZE, GL_RENDERBUFFER_STENCIL_SIZE};
        for (GLenum k : keys) {
            b = 0;
            rb_param(n, k, &b);
            sum += b;
        }
        GlOwnerRow& r = rows[owner_of(kGlRenderbuffer, n)];
        ++r.renderbuffers;
        r.rb_bytes += static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * static_cast<uint64_t>(std::max(samples, 1)) * static_cast<uint64_t>(sum) / 8;
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    for (auto& [name, r] : rows) {
        r.owner = name;
        out->push_back(r);
    }
    std::sort(out->begin(), out->end(), [](const GlOwnerRow& a, const GlOwnerRow& b) { return a.tex_bytes + a.buf_bytes + a.rb_bytes > b.tex_bytes + b.buf_bytes + b.rb_bytes; });
#endif
}

// ---- Exports ----

bool export_csv(const char* path, int frames) {
    std::FILE* f = std::fopen(path, "w");
    if (f == nullptr) return false;
    csv_header(f);
    const int n = std::min(frames, history_size());
    for (int k = history_size() - n; k < history_size(); ++k) csv_row(f, history_at(k));
    std::fclose(f);
    return true;
}

bool trace_start(const char* path, int frames) {
    State& s = S();
    if (s.tracing || path == nullptr || *path == 0) return false;
    s.tracing = true;
    s.trace_path = path;
    s.trace_from = s.frame_index + 1;
    s.trace_to = s.trace_from + static_cast<uint64_t>(std::max(1, frames));
    s.trace.clear();
    s.trace.reserve(static_cast<size_t>(frames) * 64);
    s.trace_msg = "recording " + std::to_string(frames) + " frames to " + s.trace_path;
    return true;
}
bool trace_active() { return S().tracing; }
std::string trace_status() { return S().trace_msg; }

namespace {
double mb(uint64_t b) { return static_cast<double>(b) / (1024.0 * 1024.0); }
}  // namespace

void dump(std::FILE* f, int frames, bool with_gl_scan) {
    State& s = S();
    const Summary m = summarize(frames);
    if (m.frames == 0) return;
    std::fprintf(f, "[profiler] host frames %llu..%llu (%d): %.1f fps, frame %.2f ms (min %.2f, max %.2f, p99 %.2f; 1%% low %.1f fps), %.2f game frames each\n",
                 static_cast<unsigned long long>(history_at(history_size() - m.frames).index), static_cast<unsigned long long>(history_at(history_size() - 1).index), m.frames, m.fps,
                 m.period_avg, m.period_min, m.period_max, m.period_p99, m.low1_fps, m.steps);
#if RAC_PROF_FRAME_ACCOUNT
    std::fprintf(f, "[profiler]   game frames a host frame: none in %d host frames, one in %d, two in %d, three or more in %d; the preparation with its stages %.2f ms\n",
                 m.steps_hist[0], m.steps_hist[1], m.steps_hist[2], m.steps_hist[3], m.prepare_total);
    if (m.pictures_fps > m.fps + 0.5) std::fprintf(f, "[profiler]   frame extrapolation: %.1f pictures a second (%.2f a host frame)\n", m.pictures_fps, m.pictures_fps / std::max(m.fps, 1e-9));
#endif
    std::fprintf(f, "[profiler]   main thread: work %.2f ms (game code %.2f, host %.2f), waits %.2f, its CPU time %.2f; GPU busy %.2f ms (span %.2f, %d frames read back; the kernel's account %.2f)\n",
                 m.main_work, m.game_code, m.host_work, m.waits, m.main_cpu, m.gpu_busy, m.gpu_span, m.gpu_frames, m.gpu_kernel);
    std::fprintf(f, "[profiler]   %s\n", m.bound_text.c_str());
    std::fprintf(f, "[profiler]   GPU timestamps: %llu frames read back (%.1f frames after), %llu dropped (not back in %d frames)\n", static_cast<unsigned long long>(s.gpu_read),
                 s.gpu_read != 0 ? static_cast<double>(s.gpu_age_sum) / static_cast<double>(s.gpu_read) : 0.0, static_cast<unsigned long long>(s.gpu_dropped), kSlots);
    std::fprintf(f, "[profiler]   %-38s %8s %8s %8s %8s\n", "stage", "cpu avg", "cpu max", "gpu avg", "gpu max");
    for (int i = 0; i < kStageCount; ++i) {
        if (m.cpu_max[i] < 0.005 && m.gpu_max[i] < 0.005) continue;
        if (kStages[i].gpu)
            std::fprintf(f, "[profiler]   %-38s %8.3f %8.3f %8.3f %8.3f\n", kStages[i].name, m.cpu[i], m.cpu_max[i], m.gpu[i], m.gpu_max[i]);
        else
            std::fprintf(f, "[profiler]   %-38s %8.3f %8.3f %8s %8s\n", kStages[i].name, m.cpu[i], m.cpu_max[i], "-", "-");
    }
    std::fprintf(f, "[profiler]   %-38s %8.3f %8s %8.3f\n", "(no stage)", m.cpu_other, "", m.gpu_other);
    for (int w = 0; w < kWorkerCount; ++w)
        std::fprintf(f, "[profiler]   worker %-29s busy %.3f ms/frame, CPU %.3f ms/frame\n", kWorkerNames[w], m.worker_busy[w], m.worker_cpu[w]);
#if RAC_PROF_PARTS
    for (int p = 0; p < kPartCount; ++p)
        if (m.part[p] > 0.0) std::fprintf(f, "[profiler]   part %-38s %.3f ms/frame\n", kPartNames[p], m.part[p]);
#endif
#if RAC_PROF_LANES
    for (int l = 0; l < kLaneCount; ++l)
        std::fprintf(f, "[profiler]   lane %-31s work %.3f ms/frame, waits %.3f ms/frame%s\n", kLaneNames[l], m.lane_busy[l], m.lane_wait[l],
                     l == m.lane_bound ? " (the busiest)" : "");
    if (m.lane_bound == kLaneCount) std::fprintf(f, "[profiler]   the busiest: the GPU\n");
#endif
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < kGpuLaneCount; ++g)
        std::fprintf(f, "[profiler]   GPU lane %-27s %.3f ms/frame (%.2f command buffers)\n", kGpuLaneNames[g], m.gpu_lane[g], m.gpu_lane_n[g]);
    {
        std::lock_guard<std::mutex> lk(g_jobs_mutex);
        if (!g_gpu_note.empty()) std::fprintf(f, "[profiler]   GPU timings: %s\n", g_gpu_note.c_str());
    }
#endif
#if RAC_PROF_EVENTS
    if (s.cnt_frames > 0) {  // (M41) the events a frame, by the GPU stage open (since the last summary)
        const double inv = 1.0 / static_cast<double>(s.cnt_frames);
        std::fprintf(f, "[profiler]   counts a frame (%llu frames): %-24s"
#define RAC_PROF_COUNTER(id, label, format) " %9s"
#include <rac/profiler/zones.def>
                     "\n", static_cast<unsigned long long>(s.cnt_frames), "stage"
#define RAC_PROF_COUNTER(id, label, format) , label
#include <rac/profiler/zones.def>
        );
        for (int i = 0; i <= kStageCount; ++i) {
            uint64_t any = 0;
            for (int c = 0; c < kCounterCount; ++c) any += s.cnt[i][c];
            if (any == 0) continue;
            std::fprintf(f, "[profiler]   counts: %-38s"
#define RAC_PROF_COUNTER(id, label, format) " " format
#include <rac/profiler/zones.def>
                         "\n", i < kStageCount ? kStages[i].name : "(no stage)"
#define RAC_PROF_COUNTER(id, label, format) , s.cnt[i][id] * inv
#include <rac/profiler/zones.def>
            );
        }
        std::memset(s.cnt, 0, sizeof s.cnt);
        s.cnt_frames = 0;
    }
#endif
    resources_sample(s, true);
    const Resources& R = s.res;
    std::fprintf(f, "[profiler]   process CPU %.0f %% of a core (%d logical CPUs);", R.process_cpu_pct, R.cpus);
    int shown = 0;
    for (const ThreadRow& t : R.threads) {
        if (t.cpu_pct < 1.0 || shown >= 10) continue;
        std::fprintf(f, " %s %.0f%%%s", t.name.c_str(), t.cpu_pct, shown + 1 < 10 ? "," : "");
        ++shown;
    }
    std::fprintf(f, "\n");
    std::fprintf(f, "[profiler]   memory: resident %.0f MB (peak %.0f), address space %.0f MB; EE RAM 32 MB + scratchpad 16 KB (fixed)\n", mb(R.rss), mb(R.rss_peak), mb(R.virt));
    // (no GPU side reported: RAC_KNOB_PROFILER_GL 0 and no set_gpu_api -- rac2-boot headless, its GS on a device of its own)
    const bool no_gpu = g_api == nullptr && !RAC_KNOB_PROFILER_GL;
    if (no_gpu) std::fprintf(f, "[profiler]   GPU (no window: the GS's device)");
    else std::fprintf(f, "[profiler]   GPU %s (%s, %s)", R.gl_renderer.c_str(), R.gl_vendor.c_str(), R.api.c_str());
#if RAC_PROF_HEAPS_FIRST
    if (R.vk_budget)
        std::fprintf(f, "; Vulkan device-local heaps %.0f MB, this process uses %.0f MB of a %.0f MB budget", mb(R.vk_heap_size), mb(R.vk_heap_usage), mb(R.vk_heap_budget));
#else
    if (R.vk_budget) std::fprintf(f, "; Vulkan device-local heaps: %.0f MB used of a %.0f MB budget (%.0f MB)", mb(R.vk_heap_usage), mb(R.vk_heap_budget), mb(R.vk_heap_size));
#endif
    if (R.drm)
        std::fprintf(f, "; %s: this process %.0f MB VRAM + %.0f MB GTT; the device's VRAM %.0f / %.0f MB, GTT %.0f / %.0f MB; GPU busy %.0f %%", R.drm_driver.c_str(), mb(R.drm_vram), mb(R.drm_gtt),
                     mb(R.dev_vram_used), mb(R.dev_vram_total), mb(R.dev_gtt_used), mb(R.dev_gtt_total), R.gpu_busy_pct);
#if RAC_PROF_GPU_INFO
    if (!R.gpu_name.empty()) std::fprintf(f, "; the renderer's device %s (%s)", R.gpu_name.c_str(), R.gpu_driver.c_str());
    if (R.mtl_mem) std::fprintf(f, "; Metal: this process %.0f MB allocated, of a %.0f MB recommended working set", mb(R.mtl_allocated), mb(R.mtl_working_set));
#endif
    if (R.nvx) std::fprintf(f, "; NVX: dedicated %.0f MB, available %.0f MB, evicted %.0f MB", mb(R.nvx_dedicated), mb(R.nvx_available), mb(R.nvx_evicted));
    if (R.ati) std::fprintf(f, "; ATI meminfo free: textures %.0f MB, buffers %.0f MB", mb(R.ati_tex_free), mb(R.ati_vbo_free));
    std::fprintf(f, "\n");
    if (with_gl_scan && !no_gpu) {
        std::vector<GlOwnerRow> rows;
        gl_scan(&rows);
        uint64_t tot = 0;
        for (const GlOwnerRow& r : rows) tot += r.tex_bytes + r.buf_bytes + r.rb_bytes;
        std::fprintf(f, "[profiler]   %s: %.1f MB in all;", g_api != nullptr ? "Vulkan allocations" : "GL objects", mb(tot));
        for (const GlOwnerRow& r : rows)
            std::fprintf(f, " %s %.1f MB (%d tex %.1f, %d buf %.1f, %d rb %.1f);", r.owner.c_str(), mb(r.tex_bytes + r.buf_bytes + r.rb_bytes), r.textures, mb(r.tex_bytes), r.buffers,
                         mb(r.buf_bytes), r.renderbuffers, mb(r.rb_bytes));
        std::fprintf(f, "\n");
    }
    std::fflush(f);
}

void shutdown() {
    State& s = S();
    if (s.tracing && !s.trace.empty()) trace_write(s);
    if (s.csv != nullptr) {
        std::fclose(s.csv);
        s.csv = nullptr;
    }
}

}  // namespace rac::prof
