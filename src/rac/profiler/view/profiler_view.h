#pragma once
// rac/profiler/view/profiler_view.h — the debug menu's Profiler tab and overlay, drawn with Dear ImGui (the module
// profiler_view, opt-in): what rac/profiler/host_profiler.h measured. The frame time over the last frames, the stages side by
// side (stacked bars, a sortable table, the bottleneck), the threads, the memory and the GPU's memory.
//
// One view for every game, built with the game's zones (rac_game/profiler_zones.def): with RAC_PROF_LANES (rac2) a stacked bar
// and the busy time per lane, the GPU per GPU lane, the vsyncs; without (rac1, rac3) the main thread's and the GPU's stages
// side by side and the workers. It was each game's src/_devtools/dev_profiler.cpp (rac1's first, rac3's and rac2's after
// it); what differed between them is in Options. Recorded only while the tab is shown or the overlay is on (prof::request,
// prof::set_pinned). Every call: inside an ImGui frame, on the thread that draws it.

#include <rac/profiler/host_profiler.h>

namespace rac::prof::view {

// What the games' views differ in. The defaults are rac1's.
struct Options {
    // The menu's window grown to at least this, once, the first time the tab is drawn (0: left as it is).
    float min_window_w = 1020.0f, min_window_h = 860.0f;
    // (no RAC_PROF_LANES) the summary's name for the stage kPacing ("waits ... (present 0.1, cap 3.2)")
    const char* pacing_label = "cap";
    // (no RAC_PROF_LANES) the overlay's line for Bound::Cap
    const char* cap_text = "held by the cap / v-sync";
    // (no RAC_PROF_LANES) the overlay's short line for one of the game's own bottlenecks (RAC_PROF_BOUND); null, or null
    // returned: "<its worker's name>-bound"
    const char* (*bound_short)(Bound b) = nullptr;
    // The Memory section's button that counts the GL objects (or, with a GpuApi, the renderer's allocations): gl_scan.
    bool alloc_scan = true;
#if RAC_PROF_GPU_LANES
    // a GPU lane's name in the summary and the graph's tooltip ("GPU: 1.2 ms (the GS 0.8, the window 0.4)"); null, or null
    // returned: gpu_lane_name
    const char* (*gpu_lane_label)(int g) = nullptr;
#endif
#if RAC_PROF_LANES
    // the lane drawn blue in the frame graph as "<its name> thread busy" (rac2: its game lane)
    int graph_lane = kLaneMain;
#endif
};

// The tab's contents (inside the debug menu's window).
void tab(const Options& o = {});
// Whether the overlay is on (drawn with the menu closed too). <prefix>PROFILER_OVERLAY=1 (RAC_ENV) turns it on at the first call.
bool overlay_wanted();
// The overlay: a small window over the frame, top right; nothing while it is off.
void overlay(const Options& o = {});

}  // namespace rac::prof::view
