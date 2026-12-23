// rac/profiler/host_profiler.h — the host's frame profiler (namespace rac::prof): where a host frame's time goes, stage by
// stage, on the CPU (the main thread's wall time) and on the GPU (timestamp queries around each stage, read back frames later:
// never a stall), the worker threads' busy time, the threads' CPU time, the process's memory and the GPU's memory. A game's
// debug menu shows it; <PREFIX>PROFILER_DUMP, <PREFIX>PROFILER_CSV and <PREFIX>PROFILER_TRACE use it without the menu
// (<PREFIX>: the game's RAC_GAME_ENV_PREFIX). From src/profiler/ of rac3-native-game (1805d9d), after rac1-native-game's; the
// same code apart from names. (M23 .. M56: rac3-native-game's milestones.)
//
// The stages, the workers and the counters are each game's own: the game's file <rac_game/profiler_zones.def>, read through
// rac/profiler/zones.def (its format and what the engine needs of it are said there).
//
// Off (no view, no <PREFIX>PROFILER_*): every zone is one relaxed atomic load, nothing is queried.
// The zones and frame_mark are for the main (GL) thread, the zones also for the game thread (game_thread_attach: its own stack,
// its stages' times added to the frame's while the main thread waits for it); Job is for the worker threads.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// the game's options (rac/profiler/zones.def says what each is)
#include <rac/profiler/zones.def>
#ifndef RAC_PROF_EVENTS
#define RAC_PROF_EVENTS 1
#endif
#ifndef RAC_PROF_QUERIES
#define RAC_PROF_QUERIES 2048
#endif
#ifndef RAC_PROF_PARTS
#define RAC_PROF_PARTS 0
#endif
#ifndef RAC_PROF_FRAME_ACCOUNT
#define RAC_PROF_FRAME_ACCOUNT 0
#endif
#ifndef RAC_PROF_JOB_TRACKS
#define RAC_PROF_JOB_TRACKS 0
#endif
#ifndef RAC_PROF_BOUND_LARGEST
#define RAC_PROF_BOUND_LARGEST 0
#endif
#ifndef RAC_PROF_HEAPS_FIRST
#define RAC_PROF_HEAPS_FIRST 0
#endif
#ifndef RAC_PROF_VSYNC
#define RAC_PROF_VSYNC 0
#endif
#ifndef RAC_PROF_GPU_LANES
#define RAC_PROF_GPU_LANES 0
#endif
#ifndef RAC_PROF_LANES
#define RAC_PROF_LANES 0
#endif
#ifndef RAC_PROF_ACQUIRE
#define RAC_PROF_ACQUIRE 0
#endif
#ifndef RAC_PROF_GPU_INFO
#define RAC_PROF_GPU_INFO 0
#endif
#ifndef RAC_PROF_RENAME
#define RAC_PROF_RENAME 0
#endif
#if RAC_PROF_GPU_INFO && !RAC_PROF_GPU_LANES
#error "rac-engine: RAC_PROF_GPU_INFO needs RAC_PROF_GPU_LANES (the GPU note is gpu_unavailable's)"
#endif

// (the API level of the lane work, docs/profiler-lanes.md: 1 end() without a token and Phases; 2 the lanes, RAC_PROF_LANES; 3 the
// GPU's lanes, RAC_PROF_GPU_LANES, and vsync_mark)
#define RAC_PROF_LANES_STEP 3

namespace rac::prof {

// The stages of a host frame, in the order they usually run (the game's: rac/profiler/zones.def). A zone inside another counts
// in its own stage only: each stage's time is its "self" time, so the stages add up to the frame.
enum Stage : int {
#define RAC_PROF_STAGE(id, name, wait, gpu, game, r, g, b) id,
#include <rac/profiler/zones.def>
    kStageCount
};

struct StageInfo {
    const char* name;
    bool wait;      // the main thread waits there (for another thread, the display or the cap): not its own work
    bool gpu;       // timed on the GPU too
    uint32_t color; // ImGui's ABGR
    bool game = false;  // a part of the game code (kGameCode and its sub-stages): Summary::game_code is their sum
};
const StageInfo& stage_info(int s);

// The worker threads whose jobs are timed (their busy wall time and their CPU time, per frame).
enum Worker : int {
#define RAC_PROF_WORKER(id, name) id,
#include <rac/profiler/zones.def>
    kWorkerCount
};
const char* worker_name(int w);

#if RAC_PROF_PARTS
// Parts of the workers' jobs (their wall time inside the job, any thread; the CSV's "part:" columns and the dump): where a
// worker's time goes, per kind. A part inside another counts in both.
enum Part : int {
#define RAC_PROF_PART(id, name) id,
#include <rac/profiler/zones.def>
    kPartCount
};
const char* part_name(int p);
#endif

#if RAC_PROF_LANES
// (RAC_PROF_LANES) the host's threads with stages: kLaneMain (the main thread's, the game thread's and every stage not placed
// elsewhere) and the game's (RAC_PROF_LANE)
enum Lane : int {
    kLaneMain,
#define RAC_PROF_LANE(id, name) id,
#include <rac/profiler/zones.def>
    kLaneCount
};
const char* lane_name(int l);
int stage_lane(int s);  // (RAC_PROF_STAGE_LANE; kLaneMain when not listed)
// The calling thread records its zones on lane `l`'s own stack (not the main thread, not the game thread): their self time
// in their stages, any frame they end in (a zone open across a frame_mark is that frame's where it ends, never cut)
void lane_attach(Lane l);
#if RAC_PROF_RENAME
// (RAC_PROF_RENAME) a lane named otherwise at run time, before the threads start (rac2's name_gs_lane: in the MRP's frame its
// GS replica's lane is the MRP's reader). `name` must outlive the profiler
void rename_lane(Lane l, const char* name);
#endif
#endif
#if RAC_PROF_RENAME
// (RAC_PROF_RENAME) a stage named otherwise at run time, before the threads start; `name` must outlive the profiler
void rename_stage(Stage s, const char* name);
#endif

#if RAC_PROF_GPU_LANES
// (RAC_PROF_GPU_LANES) what the GPU runs, timed per command buffer by the game
enum GpuLane : int {
#define RAC_PROF_GPU_LANE(id, name) id,
#include <rac/profiler/zones.def>
    kGpuLaneCount
};
const char* gpu_lane_name(int g);
// One command buffer's GPU time, read back after its fence (never waited for): its first and last timestamps (ms, the GPU's
// clock) and when the CPU submitted it (ms, the steady clock: the trace's calibration). Any thread; the frame it is read in.
void gpu_time(GpuLane g, double begin_ms, double end_ms, double submit_ms);
// The GPU's timestamps are not available (no timestamp support on the queue): shown so.
void gpu_unavailable(const char* why);
#endif
#if RAC_PROF_VSYNC
// (L3, RAC_PROF_VSYNC) The game's frame done (rac2's vsync; any thread): counted in the host frame it ends in, beside
// frame_steps (a game uses one of them: FrameRec::steps is their sum). vsyncs_total: every one since the start.
void vsync_mark();
uint64_t vsyncs_total();
#endif

namespace detail {
extern std::atomic<bool> g_on;
extern uint32_t g_zone_gen;  // (the frame's zones' generation: a zone left open across frames, the EE coroutine suspended in it, is not closed twice)
int zone_begin(Stage s);
void zone_end(int z);
#if RAC_PROF_LANES
void zone_end_top();  // (L1) the calling thread's innermost open zone closed
constexpr int kLaneZone0 = 1 << 22;  // (a lane thread's zone's token: kLaneZone0 + its depth)
#endif
void job_begin(int w, double* t0, double* c0);
void job_end(int w, double t0, double c0, int lane);
#if RAC_PROF_PARTS
double part_now();
void part_add(int p, double ms);
#endif
}  // namespace detail

// Whether the profiler records this frame.
inline bool on() { return detail::g_on.load(std::memory_order_relaxed); }

// A stage's zone on the main thread (RAII): CPU wall time, and a GPU timestamp pair when the stage has one.
struct Zone {
    int z;
    uint32_t gen;
#if RAC_PROF_LANES
    // (a lane's zone: ended across a frame_mark too, and g_zone_gen, the main thread's, never read on a lane's thread)
    explicit Zone(Stage s) : z(on() ? detail::zone_begin(s) : -1), gen(z >= detail::kLaneZone0 ? 0 : detail::g_zone_gen) {}
#else
    explicit Zone(Stage s) : z(on() ? detail::zone_begin(s) : -1), gen(detail::g_zone_gen) {}
#endif
    ~Zone() {
#if RAC_PROF_LANES
        if (z >= detail::kLaneZone0 || (z >= 0 && gen == detail::g_zone_gen)) detail::zone_end(z);
#else
        if (z >= 0 && gen == detail::g_zone_gen) detail::zone_end(z);
#endif
    }
    Zone(const Zone&) = delete;
    Zone& operator=(const Zone&) = delete;
};
// A worker's job (RAII), on that worker's thread (`lane`: the job pool's worker, rac/jobs; 0 for the others).
struct Job {
    int w, lane;
    double t0 = 0, c0 = 0;
    explicit Job(Worker k, int lane_ = 0) : w(on() ? static_cast<int>(k) : -1), lane(lane_) {
        if (w >= 0) detail::job_begin(w, &t0, &c0);
    }
    ~Job() {
        if (w >= 0) detail::job_end(w, t0, c0, lane);
    }
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
};

#if RAC_PROF_PARTS
// A part of a worker's job (RAII, any thread): its wall time added to the frame's part `p`.
struct PartTimer {
    int p;
    double t0 = 0;
    explicit PartTimer(Part k) : p(on() ? static_cast<int>(k) : -1) {
        if (p >= 0) t0 = detail::part_now();
    }
    ~PartTimer() {
        if (p >= 0) detail::part_add(p, detail::part_now() - t0);
    }
    PartTimer(const PartTimer&) = delete;
    PartTimer& operator=(const PartTimer&) = delete;
};
#endif

// A zone opened and closed by hand (-1: none), where a scope does not fit.
inline int begin(Stage s) { return on() ? detail::zone_begin(s) : -1; }
inline void end(int z) {
    if (z >= 0) detail::zone_end(z);
}
#if RAC_PROF_LANES
// (L1, RAC_PROF_LANES) the calling thread's innermost zone closed, without its token (rac2's form): a zone opened by begin()
// on the main thread, the game thread or a lane's
inline void end() {
    if (on()) detail::zone_end_top();
}
#endif
// (L1, rac2's) zones one after the other on the calling thread (a loop's phases): to() closes the one open and opens the
// next; the last one closes at the end of the scope (a `continue` too). A frame_mark in between leaves it closed.
struct Phases {
    int z = -1;
    uint32_t gen = 0;
    void to(Stage s) {
        stop();
        z = on() ? detail::zone_begin(s) : -1;
#if RAC_PROF_LANES
        gen = z >= detail::kLaneZone0 ? 0 : detail::g_zone_gen;
#else
        gen = detail::g_zone_gen;
#endif
    }
    void stop() {
#if RAC_PROF_LANES
        if (z >= detail::kLaneZone0 || (z >= 0 && gen == detail::g_zone_gen)) detail::zone_end(z);
#else
        if (z >= 0 && gen == detail::g_zone_gen) detail::zone_end(z);
#endif
        z = -1;
    }
    Phases() = default;
    ~Phases() { stop(); }
    Phases(const Phases&) = delete;
    Phases& operator=(const Phases&) = delete;
};

#define RAC_PROF_CAT2(a, b) a##b
#define RAC_PROF_CAT(a, b) RAC_PROF_CAT2(a, b)
#define RAC_PROF_ZONE(stage) ::rac::prof::Zone RAC_PROF_CAT(rac_prof_zone_, __LINE__)(::rac::prof::stage)

#if RAC_PROF_EVENTS
// (M41) the frame's Vulkan / GL events counted, by the GPU stage open on the main thread when they happen (none: the frame's
// first segment); summed between two <PREFIX>PROFILER_DUMP summaries, printed per frame there. Main thread only, recorded frames only.
enum Counter : int {
#define RAC_PROF_COUNTER(id, label, format) id,
#include <rac/profiler/zones.def>
    kCounterCount
};
void count(Counter c, uint64_t n = 1);
// (M41) the frame's parts (M36's split submit): the GPU's idle between them, its own segment (before the part ends: true;
// after the next part began: false). Main thread only.
void split_gap(bool before);
// (M41) <PREFIX>PROF_DETAIL=1: the finer GPU stages (uploads, copies) timed
bool detail_on();
#else
// (the engine's own events, of which this game's profiler keeps none)
enum Counter : int { kCntBarrier, kCntRenderBegin, kCntCopy, kCntCopyKpx, kCntUpload, kCntUploadKB, kCntSplit };
inline void count(Counter, uint64_t = 1) {}
inline void split_gap(bool) {}
constexpr bool detail_on() { return false; }
inline constexpr Stage kGpuUpload = kStageCount;  // (never timed: detail_on)
#endif

// The calling thread's name in the Threads list (the main thread, the workers, the audio's): once per thread, any time.
void thread_name(const char* name);
// The calling thread is the game thread (the game's): its zones recorded on a stack of their own. Its jobs run
// only between the main thread's frame_mark calls (the main thread waits for each before the next frame).
void game_thread_attach();

// The host frame's start (the main loop's top): the frame before ends there. Reads back the GPU's results of the frames
// before (when ready), samples the threads and the memory now and then, and decides whether this frame is recorded.
void frame_mark();
// The game frames this host frame runs (its first zone's context).
void frame_steps(int steps);
#if RAC_PROF_FRAME_ACCOUNT
// This turn of the main loop is not a frame: it ran no game frame and drew nothing (it came before the next game frame was
// due, and waits for it). Its time goes on in the frame being recorded - the next frame_mark does not end it -, so the
// frames counted are the frames shown, whether or not the view asked for the profiler in between.
void frame_hold();
// A picture presented by this host frame beyond the frame's own (a frame extrapolation's: k pictures a step).
void frame_picture();
#endif

// The view asks for the profiler this frame (the Profiler tab drawn); `pinned`: the overlay kept on screen.
void request();
void set_pinned(bool on);
bool pinned();
// Recording held (the numbers kept as they are), or going on.
void set_frozen(bool on);
bool frozen();

// ---- What it measured ----

// One host frame, in milliseconds.
struct FrameRec {
    uint64_t index = 0;          // the host frame's number
    double period = 0;           // its start to the next one's
    double cpu[kStageCount] = {};// the main thread's self time per stage
    double cpu_other = 0;        // the main thread's time in no stage
    double gpu[kStageCount] = {};// the GPU's time per stage (self)
    double gpu_other = 0;        // the GPU's time in no GPU-timed stage: idle, or the few commands outside the stages
    double gpu_busy = 0;         // the GPU's time in the stages (with its idle waits inside them, see gpu_boundary)
    double gpu_span = 0;         // the GPU's first to last timestamp of the frame (its idle gaps included)
    bool gpu_ok = false;         // the GPU's results came back
    double main_cpu = 0;         // the main thread's CPU time (the system's account: its waits left out)
    double worker_busy[kWorkerCount] = {}, worker_cpu[kWorkerCount] = {};
#if RAC_PROF_PARTS
    double part[kPartCount] = {};// the workers' parts (Part)
#endif
#if RAC_PROF_LANES
    double lane_busy[kLaneCount] = {}, lane_wait[kLaneCount] = {};  // each lane's stages' self time: its work, its waits
#endif
#if RAC_PROF_GPU_LANES
    double gpu_lane[kGpuLaneCount] = {};  // the GPU's time of the command buffers read back in this frame
    int gpu_lane_n[kGpuLaneCount] = {};
#endif
    int steps = 0;               // the game frames it ran
#if RAC_PROF_FRAME_ACCOUNT
    int pictures = 0;            // the pictures it presented (0: one, the frame's own; a frame extrapolation's: k)
#endif
};
// The frames recorded, the oldest first (up to history_capacity()).
int history_size();
int history_capacity();
const FrameRec& history_at(int i);  // 0 = the oldest kept

enum class Bound {
    None,
    Gpu,
    MainThread,
#define RAC_PROF_BOUND(id, stage, worker, text) id,
#include <rac/profiler/zones.def>
    GameThread,
    Cap
};
struct Summary {
    int frames = 0;
    double fps = 0, period_avg = 0, period_min = 0, period_max = 0, period_p99 = 0, low1_fps = 0;  // low1: the worst 1 % of the frames' mean, as fps
    double cpu[kStageCount] = {}, cpu_max[kStageCount] = {}, cpu_other = 0;
    double gpu[kStageCount] = {}, gpu_max[kStageCount] = {}, gpu_other = 0;
    double gpu_busy = 0, gpu_span = 0;
    int gpu_frames = 0;
    double gpu_kernel = -1;  // the GPU's time a frame by the kernel's account (Linux DRM; -1: none): the check on gpu_busy
    double main_work = 0;   // the main thread's wall time minus its waits
    double waits = 0;       // the main thread's waits (the stages marked wait)
    double game_code = 0, host_work = 0;
    double main_cpu = 0;
#if RAC_PROF_FRAME_ACCOUNT
    double prepare_total = 0;  // the preparation's stages (RAC_PROF_PREPARE) summed
    int steps_hist[4] = {};    // the host frames that ran 0, 1, 2 and 3 or more game frames
#endif
    double worker_busy[kWorkerCount] = {}, worker_cpu[kWorkerCount] = {};
#if RAC_PROF_PARTS
    double part[kPartCount] = {};
#endif
    double steps = 0;
#if RAC_PROF_FRAME_ACCOUNT
    double pictures_fps = 0;  // the pictures presented a second (above fps with a frame extrapolation)
#endif
#if RAC_PROF_GPU_LANES
    double gpu_lane[kGpuLaneCount] = {}, gpu_lane_n[kGpuLaneCount] = {};
#endif
#if RAC_PROF_LANES
    double lane_busy[kLaneCount] = {}, lane_wait[kLaneCount] = {};
    int lane_bound = -1;  // the lane with the most work a frame (RAC_PROF_LANE_PIPELINE's; kLaneCount: the GPU's lanes; -1: none)
#endif
    Bound bound = Bound::None;
    std::string bound_text;
};
// The last `frames` frames' statistics.
Summary summarize(int frames);

// The threads, sampled about twice a second while the profiler is on: CPU % of one core (100 = one core busy).
struct ThreadRow {
    uint64_t tid = 0;
    std::string name;  // ours ("main", "GS chain worker" ...) or the system's
    bool ours = false;
    double cpu_pct = 0;
};
struct Resources {
    double sampled_at = 0;            // (steady clock, s; 0 = not yet)
    std::vector<ThreadRow> threads;   // busiest first
    double process_cpu_pct = 0;       // of one core
    int cpus = 1;
    uint64_t rss = 0, rss_peak = 0, virt = 0;
    // the GPU: the kernel's account (Linux DRM) and the GL driver's (NVX / ATI meminfo), bytes
    bool drm = false;
    std::string drm_driver;
    uint64_t drm_vram = 0, drm_gtt = 0, dev_vram_total = 0, dev_vram_used = 0, dev_gtt_total = 0, dev_gtt_used = 0;
    double gpu_busy_pct = -1;         // the kernel's GPU time of this process over the last sample (-1: not given)
    bool nvx = false, ati = false;
    uint64_t nvx_total = 0, nvx_dedicated = 0, nvx_available = 0, nvx_evicted = 0;
    uint64_t ati_tex_free = 0, ati_vbo_free = 0, ati_rb_free = 0;
    std::string gl_renderer, gl_vendor;  // (the renderer's device and driver: OpenGL's strings, or Vulkan's - api)
    std::string api = "OpenGL";
    // (M23) Vulkan (VK_EXT_memory_budget): the device-local heaps' size, the driver's budget for this process and its use of them
    bool vk_budget = false;
    uint64_t vk_heap_size = 0, vk_heap_budget = 0, vk_heap_usage = 0;
#if RAC_PROF_GPU_INFO
    // (RAC_PROF_GPU_INFO) the renderer's own (set_gpu_info): its device and driver; Metal's allocation for this process and the
    // device's recommended working set; why there are no GPU timings (gpu_unavailable)
    std::string gpu_name, gpu_driver;
    bool mtl_mem = false;
    uint64_t mtl_allocated = 0, mtl_working_set = 0;
    std::string gpu_note;
#endif
};
const Resources& resources();
#if RAC_PROF_GPU_INFO
// (RAC_PROF_GPU_INFO) the renderer's side of the resources (rac2's GpuInfo): called on the thread that samples them (the
// window's, at frame_mark and dump), after the GpuApi's, to fill the device's names and memory
using GpuInfoFn = void (*)(Resources* r, void* user);
void set_gpu_info(GpuInfoFn fn, void* user);
#endif

// The GL objects counted (a scan of the texture, buffer and renderbuffer names: main thread, a few ms), per owner.
struct GlOwnerRow {
    std::string owner;
    int textures = 0, buffers = 0, renderbuffers = 0;
    uint64_t tex_bytes = 0, buf_bytes = 0, rb_bytes = 0;
};
void gl_scan(std::vector<GlOwnerRow>* out);
// An allocation's owner for gl_scan (kind: kGlTexture / kGlBuffer / kGlRenderbuffer; any thread with the context: the main).
enum GlKind : int { kGlTexture, kGlBuffer, kGlRenderbuffer };
void gl_track(GlKind kind, unsigned name, const char* owner);
void gl_track_n(GlKind kind, int n, const unsigned* names, const char* owner);

// (M23, rac1's) The GPU side when the game draws with Vulkan (rac::vk sets it when it starts); none: OpenGL's
// queries. Its timestamps go in the frame's command buffer (a slot's `per_slot` of them a frame, kept until read); gl_scan then
// counts the renderer's own allocations (images and buffers by use) instead of the GL objects.
struct GpuApi {
    const char* name;                                // ("Vulkan")
    bool (*alloc)(int slots, int per_slot);          // the timestamps' pool (false: none, no GPU timings)
    void (*slot_reset)(int slot);                    // the slot's timestamps made writable again (before its first write)
    void (*write)(int slot, int q);                  // a timestamp at this point of the GPU's stream
    bool (*read)(int slot, int n, uint64_t* ns);     // the slot's n timestamps (ns), false while the last is not there; never waits
    double (*now_ms)();                              // the GPU's clock now, ms (the trace's calibration; may be null)
    void (*resources)(Resources* r);                 // the device's names and memory figures
    void (*scan)(std::vector<GlOwnerRow>* out);      // the allocations, by use
};
void set_gpu_api(const GpuApi* api);


// ---- Exports ----
// The last `frames` frames as CSV (a row a frame, the stages' CPU and GPU ms). False when the file cannot be written.
bool export_csv(const char* path, int frames);
// A Chrome trace (chrome://tracing, ui.perfetto.dev) of the next `frames` frames: the main thread's zones, the GPU's,
// the workers' jobs; written when they are done (trace_status says where).
bool trace_start(const char* path, int frames);
bool trace_active();
std::string trace_status();

// The text summary of the last `frames` frames (<PREFIX>PROFILER_DUMP), with the threads and the memory.
void dump(std::FILE* f, int frames, bool with_gl_scan);
// At exit: a pending trace written, the CSV closed.
void shutdown();

}  // namespace rac::prof
