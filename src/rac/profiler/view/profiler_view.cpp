// rac/profiler/view/profiler_view.cpp — the debug menu's Profiler tab and overlay (profiler_view.h). Moved from the games'
// src/_devtools/dev_profiler.cpp (openly invented: rac1's, ADR 0003; rac3's a copy of it; rac2's with its lanes): the code
// without RAC_PROF_LANES is rac1's and rac3's, the code with it rac2's, and Options holds what else differed.

#include <rac/profiler/view/profiler_view.h>

#include <rac/core/env.h>
#include <rac/platform/platform.h>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

namespace rac::prof::view {

namespace {
namespace prof = ::rac::prof;

int g_window = 300;         // the frames the averages and the graph cover
bool g_overlay = false;
bool g_gl_auto = false;     // the GL objects scanned again every 2 s
double g_gl_scanned = -1e9;
std::vector<prof::GlOwnerRow> g_gl_rows;
std::string g_export_msg;
#if RAC_PROF_LANES
int g_sort_col = 2;         // the table's order (its column, descending)
#else
int g_sort_col = 1;
#endif
bool g_sort_desc = true;

double mb(uint64_t b) { return static_cast<double>(b) / (1024.0 * 1024.0); }

ImU32 with_alpha(ImU32 c, float a) { return (c & 0x00ffffffu) | (static_cast<ImU32>(std::clamp(a, 0.0f, 1.0f) * 255.0f) << 24); }

// "<game>_profile_<date>_<time><ext>": the game's prefix (RAC_GAME_ENV_PREFIX, "RAC1_") in lower case
std::string stamp_name(const char* ext) {
    std::string base;
    for (const char* p = RAC_GAME_ENV_PREFIX; *p != '\0'; ++p) base += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    base += "profile";
    const std::string fmt = base + "_%Y%m%d_%H%M%S";
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    char b[64];
    if (rac::platform::local_time(t, &tm) && std::strftime(b, sizeof b, fmt.c_str(), &tm) > 0) base = b;
    return base + ext;
}

#if RAC_PROF_GPU_LANES
// the GPU's time a host frame: its lanes' (the command buffers read back)
double gpu_lanes(const double* lane) {
    double t = 0;
    for (int g = 0; g < prof::kGpuLaneCount; ++g) t += lane[g];
    return t;
}
#endif
#if RAC_PROF_GPU_LANES
const char* gpu_label(int g, const Options& o) {
    if (o.gpu_lane_label != nullptr)
        if (const char* s = o.gpu_lane_label(g); s != nullptr) return s;
    return prof::gpu_lane_name(g);
}
#endif
#if RAC_PROF_VSYNC
// the game's vsyncs a second (the engine's `steps` are the vsyncs a host frame: RAC_PROF_VSYNC)
double vsync_rate(const prof::Summary& m) { return m.period_avg > 0 ? m.steps * 1000.0 / m.period_avg : 0.0; }
#endif

#if RAC_PROF_LANES
// a frame's busy time on one thread (its stages that are not waits)
double lane_busy(const prof::FrameRec& r, int lane) {
    double b = 0;
    for (int s = 0; s < prof::kStageCount; ++s)
        if (prof::stage_lane(s) == lane && !prof::stage_info(s).wait) b += r.cpu[s];
    return b;
}
#endif

// What the graph draws of one frame: the blue line (the main thread's work, or the graph lane's busy time) and the orange
// one (the GPU's), and whether the GPU's is there.
struct GraphPoint {
    double work = 0, gpu = 0;
    bool gpu_ok = true;
};
GraphPoint graph_point(const prof::FrameRec& r, const Options& o) {
    GraphPoint p;
#if RAC_PROF_LANES
    p.work = lane_busy(r, o.graph_lane);
#else
    (void)o;
    double waits = 0;
    for (int s = 0; s < prof::kStageCount; ++s)
        if (prof::stage_info(s).wait) waits += r.cpu[s];
    p.work = std::max(0.0, r.period - waits);
#endif
#if RAC_PROF_GPU_LANES && RAC_PROF_LANES
    p.gpu = gpu_lanes(r.gpu_lane);
#else
    p.gpu = r.gpu_busy;
    p.gpu_ok = r.gpu_ok;
#endif
    return p;
}

void graph_tooltip(const prof::FrameRec& r, const Options& o) {
#if RAC_PROF_LANES
    std::string gpu;
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < prof::kGpuLaneCount; ++g) {
        char t[128];
        std::snprintf(t, sizeof t, "%s%s %.2f", g == 0 ? "" : ", ", gpu_label(g, o), r.gpu_lane[g]);
        gpu += t;
    }
#endif
    const GraphPoint p = graph_point(r, o);
    ImGui::SetTooltip("host frame %llu: %.2f ms (%.0f fps)\n%s thread busy %.2f ms\nGPU %.2f ms (%s)\nvsyncs %d", static_cast<unsigned long long>(r.index), r.period,
                      r.period > 0 ? 1000.0 / r.period : 0.0, prof::lane_name(o.graph_lane), p.work, p.gpu, gpu.c_str(), r.steps);
#else
    (void)o;
    double waits = 0;
    for (int s = 0; s < prof::kStageCount; ++s)
        if (prof::stage_info(s).wait) waits += r.cpu[s];
    ImGui::SetTooltip("host frame %llu: %.2f ms (%.0f fps)\nmain thread work %.2f ms, waits %.2f\nGPU %s%.2f ms\ngame frames %d", static_cast<unsigned long long>(r.index), r.period,
                      r.period > 0 ? 1000.0 / r.period : 0.0, r.period - waits, waits, r.gpu_ok ? "" : "(not read back) ", r.gpu_busy, r.steps);
#endif
}

// The frame times of the last `n` frames: the period (white), the main thread's own work or the graph lane's (blue), the GPU
// (orange); the 60 / 30 fps lines.
void frame_graph(int n, float height, bool labels, const Options& o) {
    const int have = prof::history_size();
    n = std::min(n, have);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    ImGui::Dummy(ImVec2(w, height));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + height), IM_COL32(0, 0, 0, 120));
    if (n < 2) return;
    std::vector<double> sorted;
    sorted.reserve(static_cast<size_t>(n));
    for (int k = have - n; k < have; ++k) sorted.push_back(prof::history_at(k).period);
    std::sort(sorted.begin(), sorted.end());
    const double top = std::max(20.0, sorted[static_cast<size_t>(n - 1)] * 1.1);
    auto y_of = [&](double ms) { return p0.y + height - static_cast<float>(std::min(ms, top) / top) * height; };
    for (double line : {1000.0 / 60.0, 1000.0 / 30.0}) {
        if (line > top) continue;
        dl->AddLine(ImVec2(p0.x, y_of(line)), ImVec2(p0.x + w, y_of(line)), IM_COL32(255, 255, 255, 50));
        if (labels) {
            char t[32];
            std::snprintf(t, sizeof t, "%.1f ms", line);
            dl->AddText(ImVec2(p0.x + 2, y_of(line) - 13), IM_COL32(255, 255, 255, 90), t);
        }
    }
    const float dx = w / static_cast<float>(n - 1);
    std::vector<ImVec2> pp, pw, pg;
    for (int i = 0; i < n; ++i) {
        const prof::FrameRec& r = prof::history_at(have - n + i);
        const float x = p0.x + dx * static_cast<float>(i);
        const GraphPoint p = graph_point(r, o);
        pp.emplace_back(x, y_of(r.period));
        pw.emplace_back(x, y_of(p.work));
        if (p.gpu_ok) pg.emplace_back(x, y_of(p.gpu));
    }
    dl->AddPolyline(pg.data(), static_cast<int>(pg.size()), IM_COL32(255, 150, 40, 230), 0, 1.5f);
    dl->AddPolyline(pw.data(), static_cast<int>(pw.size()), IM_COL32(80, 170, 255, 230), 0, 1.5f);
    dl->AddPolyline(pp.data(), static_cast<int>(pp.size()), IM_COL32(240, 240, 240, 255), 0, 1.5f);
    if (labels) {
        char t[64];
        std::snprintf(t, sizeof t, "%.0f ms", top);
        dl->AddText(ImVec2(p0.x + w - 50, p0.y + 1), IM_COL32(255, 255, 255, 110), t);
    }
    if (ImGui::IsMouseHoveringRect(p0, ImVec2(p0.x + w, p0.y + height))) {
        const int i = std::clamp(static_cast<int>(std::lround((ImGui::GetIO().MousePos.x - p0.x) / dx)), 0, n - 1);
        graph_tooltip(prof::history_at(have - n + i), o);
    }
}

// One stacked bar's frame: its label, its background; `seg` then adds a stage's time (scaled to `scale` ms over the width).
class StackedBar {
public:
    StackedBar(const char* label, double scale, float height, float label_w) : scale_(scale), height_(height) {
        ImGui::TextUnformatted(label);
        ImGui::SameLine(label_w);
        p0_ = ImGui::GetCursorScreenPos();
        w_ = std::max(100.0f, ImGui::GetContentRegionAvail().x);
        ImGui::Dummy(ImVec2(w_, height));
        dl_ = ImGui::GetWindowDrawList();
        dl_->AddRectFilled(p0_, ImVec2(p0_.x + w_, p0_.y + height), IM_COL32(0, 0, 0, 100));
        x_ = p0_.x;
    }
    void seg(double ms, ImU32 col, const char* name, bool wait, bool label_small_bars) {
        if (scale_ <= 0 || ms <= 0) return;
        const float sw = static_cast<float>(ms / scale_) * w_;
        const ImVec2 a(x_, p0_.y), b(std::min(x_ + sw, p0_.x + w_), p0_.y + height_);
        dl_->AddRectFilled(a, b, wait ? with_alpha(col, 0.45f) : col);
        if (sw > 3) dl_->AddLine(ImVec2(b.x, a.y), ImVec2(b.x, b.y), IM_COL32(0, 0, 0, 160));
        if (sw > 60 && (label_small_bars || height_ >= 14)) {
            char t[64];
            std::snprintf(t, sizeof t, "%.1f", ms);
            dl_->AddText(ImVec2(a.x + 3, a.y + (height_ - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(0, 0, 0, 220), t);
        }
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        if (mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y) ImGui::SetTooltip("%s: %.3f ms%s", name, ms, wait ? " (waiting)" : "");
        x_ += sw;
    }

private:
    double scale_;
    float height_, w_ = 0, x_ = 0;
    ImVec2 p0_;
    ImDrawList* dl_ = nullptr;
};

#if RAC_PROF_LANES
// One thread's stacked bar (lane < 0: the GPU's lanes)
void lane_bar(const char* label, int lane, const prof::Summary& m, double scale, float height, float label_w) {
    StackedBar bar(label, scale, height, label_w);
    if (lane < 0) {
#if RAC_PROF_GPU_LANES
        static const ImU32 kCols[] = {IM_COL32(255, 150, 40, 255), IM_COL32(200, 110, 60, 255)};
        for (int g = 0; g < prof::kGpuLaneCount; ++g) bar.seg(m.gpu_lane[g], kCols[g % 2], prof::gpu_lane_name(g), false, false);
#endif
        return;
    }
    for (int s = 0; s < prof::kStageCount; ++s)
        if (prof::stage_lane(s) == lane) bar.seg(m.cpu[s], prof::stage_info(s).color, prof::stage_info(s).name, prof::stage_info(s).wait, false);
}

double gpu_total(const prof::Summary& m) {
#if RAC_PROF_GPU_LANES
    return gpu_lanes(m.gpu_lane);
#else
    return m.gpu_busy;
#endif
}

void bars(const prof::Summary& m, float height, bool all) {
    const double scale = std::max(m.period_avg, gpu_total(m));
    const float label_w = height >= 14 ? 120.0f : 70.0f;
    for (int l = 0; l < prof::kLaneCount; ++l) {
        if (!all && m.lane_busy[l] + m.lane_wait[l] < 0.001) continue;
        lane_bar(prof::lane_name(l), l, m, scale, height, label_w);
    }
    lane_bar("GPU", -1, m, scale, height, label_w);
}
#else
// The main thread's stages (`v`) or the GPU's as one stacked bar
void stage_bar(const char* label, const double* v, double other, double scale, float height) {
    StackedBar bar(label, scale, height, 110);
    for (int s = 0; s < prof::kStageCount; ++s) bar.seg(v[s], prof::stage_info(s).color, prof::stage_info(s).name, prof::stage_info(s).wait, true);
    bar.seg(other, IM_COL32(60, 60, 60, 255), "(no stage)", false, true);
}

void bars(const prof::Summary& m, float height) {
    // the stages side by side, on one scale: the frame's period or the GPU's, the longer
    const double scale = std::max(m.period_avg, m.gpu_span);
    stage_bar(height >= 14 ? "CPU (main)" : "CPU", m.cpu, m.cpu_other, scale, height);
    stage_bar("GPU", m.gpu, m.gpu_other, scale, height);
}

// a bottleneck of the game's own (RAC_PROF_BOUND): its worker
int bound_worker(prof::Bound b) {
    switch (b) {
#define RAC_PROF_BOUND(id, stage, worker, text) \
    case prof::Bound::id: return prof::worker;
#include <rac/profiler/zones.def>
        default: return -1;
    }
}
#endif

#if RAC_PROF_LANES
void summary_lines(const prof::Summary& m, const Options& o) {
    ImGui::Text("%.1f fps   host frame %.2f ms  (min %.2f  max %.2f  p99 %.2f)   1%% low %.1f fps", m.fps, m.period_avg, m.period_min, m.period_max, m.period_p99,
                m.low1_fps);
    std::string gpu;
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < prof::kGpuLaneCount; ++g) {
        char t[128];
        std::snprintf(t, sizeof t, "%s%s %.2f", g == 0 ? "" : ", ", gpu_label(g, o), m.gpu_lane[g]);
        gpu += t;
    }
#endif
#if RAC_PROF_VSYNC
    ImGui::Text("Game: %.2f vsyncs a second (%.2f a host frame)   GPU: %.2f ms a host frame (%s)", vsync_rate(m), m.steps, gpu_total(m), gpu.c_str());
    const bool slow = m.steps > 0 && vsync_rate(m) < 58.5;
#else
    ImGui::Text("Game: %.2f frames a host frame   GPU: %.2f ms a host frame (%s)", m.steps, gpu_total(m), gpu.c_str());
    const bool slow = false;
#endif
    if (m.gpu_kernel >= 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("  the kernel's account: %.2f ms (%.0f %% busy)", m.gpu_kernel, prof::resources().gpu_busy_pct);
    }
    const ImVec4 col = slow ? ImVec4(1.0f, 0.6f, 0.25f, 1.0f) : ImVec4(0.6f, 0.9f, 0.6f, 1.0f);
    ImGui::TextColored(col, "%s", m.bound_text.c_str());
#if RAC_PROF_GPU_INFO
    if (!prof::resources().gpu_note.empty()) ImGui::TextDisabled("GPU timings: %s", prof::resources().gpu_note.c_str());
#endif
}
#else
void summary_lines(const prof::Summary& m, const Options& o) {
    ImGui::Text("%.1f fps   frame %.2f ms  (min %.2f  max %.2f  p99 %.2f)   1%% low %.1f fps   %.2f game frames a host frame", m.fps, m.period_avg, m.period_min, m.period_max,
                m.period_p99, m.low1_fps, m.steps);
#if RAC_PROF_FRAME_ACCOUNT
    if (m.pictures_fps > m.fps + 0.5)
        ImGui::Text("Frame extrapolation: %.1f pictures a second shown (%.2f a host frame; the fps above count the game's steps)", m.pictures_fps, m.pictures_fps / std::max(m.fps, 1e-9));
#endif
    ImGui::Text("CPU (main thread): work %.2f ms = game code %.2f + host %.2f; waits %.2f (present %.2f, %s %.2f); its CPU time %.2f ms", m.main_work, m.game_code, m.host_work,
                m.waits, m.cpu[prof::kPresent], o.pacing_label, m.cpu[prof::kPacing], m.main_cpu);
    if (m.gpu_frames > 0)
        ImGui::Text("GPU: busy %.2f ms a frame (first to last command %.2f ms)", m.gpu_busy, m.gpu_span);
    else
        ImGui::TextDisabled("GPU: no timings read back yet");
    if (m.gpu_kernel >= 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("  the kernel's account: %.2f ms (%.0f %% busy)", m.gpu_kernel, prof::resources().gpu_busy_pct);
    }
    ImVec4 col(0.6f, 0.9f, 0.6f, 1.0f);
    if (m.bound == prof::Bound::Gpu) col = ImVec4(1.0f, 0.6f, 0.25f, 1.0f);
    else if (m.bound == prof::Bound::MainThread) col = ImVec4(0.4f, 0.7f, 1.0f, 1.0f);
    else if (bound_worker(m.bound) >= 0 || m.bound == prof::Bound::GameThread) col = ImVec4(1.0f, 0.85f, 0.3f, 1.0f);
    ImGui::TextColored(col, "%s", m.bound_text.c_str());
}
#endif

void stage_name_cell(const prof::StageInfo& si) {
    const ImVec2 c = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(c.x, c.y + 3), ImVec2(c.x + 10, c.y + 13), si.color);
    ImGui::Dummy(ImVec2(14, 0));
    ImGui::SameLine();
    if (si.wait) ImGui::TextDisabled("%s", si.name);
    else ImGui::TextUnformatted(si.name);
}

void read_sort_specs() {
    if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss != nullptr && ss->SpecsCount > 0) {
        g_sort_col = ss->Specs[0].ColumnIndex;
        g_sort_desc = ss->Specs[0].SortDirection == ImGuiSortDirection_Descending;
    }
}

#if RAC_PROF_LANES
void stage_table(const prof::Summary& m) {
    const ImGuiTableFlags tf = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("stages", 5, tf, ImVec2(0, 22.0f * 12))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn("Stage", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_PreferSortDescending | ImGuiTableColumnFlags_DefaultSort, 1.0f);
    ImGui::TableSetupColumn("max", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableSetupColumn("% time", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableHeadersRow();
    read_sort_specs();
    std::vector<int> rows;
    int top = -1;
    for (int s = 0; s < prof::kStageCount; ++s) {
        if (m.cpu_max[s] < 0.001) continue;
        rows.push_back(s);
        if (!prof::stage_info(s).wait && (top < 0 || m.cpu[s] > m.cpu[top])) top = s;
    }
    auto key = [&m](int s, int col) -> double {
        switch (col) {
            case 0: return -prof::stage_lane(s) * 100.0 - s;
            case 2: return m.cpu[s];
            case 3: return m.cpu_max[s];
            case 4: return m.cpu[s];
            default: return -s;
        }
    };
    std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) { return g_sort_desc ? key(a, g_sort_col) > key(b, g_sort_col) : key(a, g_sort_col) < key(b, g_sort_col); });
    for (int s : rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", prof::lane_name(prof::stage_lane(s)));
        ImGui::TableNextColumn();
        stage_name_cell(prof::stage_info(s));
        ImGui::TableNextColumn();
        if (s == top) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%.3f", m.cpu[s]);
        else ImGui::Text("%.3f", m.cpu[s]);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.cpu_max[s]);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.cpu[s] / m.period_avg : 0.0);
    }
#if RAC_PROF_GPU_LANES
    for (int g = 0; g < prof::kGpuLaneCount; ++g) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("GPU");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(prof::gpu_lane_name(g));
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.gpu_lane[g]);
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.gpu_lane[g] / m.period_avg : 0.0);
    }
#endif
    ImGui::EndTable();
}
#else
void stage_table(const prof::Summary& m) {
    const ImGuiTableFlags tf = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("stages", 6, tf, ImVec2(0, 22.0f * 14))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Stage", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("CPU ms", ImGuiTableColumnFlags_PreferSortDescending | ImGuiTableColumnFlags_DefaultSort, 1.0f);
    ImGui::TableSetupColumn("CPU max", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableSetupColumn("GPU ms", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableSetupColumn("GPU max", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableSetupColumn("% frame", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableHeadersRow();
    read_sort_specs();
    std::vector<int> rows;
    int top_cpu = -1, top_gpu = -1;
    for (int s = 0; s < prof::kStageCount; ++s) {
        if (m.cpu_max[s] < 0.001 && m.gpu_max[s] < 0.001) continue;
        rows.push_back(s);
        if (!prof::stage_info(s).wait && (top_cpu < 0 || m.cpu[s] > m.cpu[top_cpu])) top_cpu = s;
        if (prof::stage_info(s).gpu && (top_gpu < 0 || m.gpu[s] > m.gpu[top_gpu])) top_gpu = s;
    }
    auto key = [&m](int s, int col) -> double {
        switch (col) {
            case 1: return m.cpu[s];
            case 2: return m.cpu_max[s];
            case 3: return m.gpu[s];
            case 4: return m.gpu_max[s];
            case 5: return std::max(m.cpu[s], m.gpu[s]);
            default: return -s;
        }
    };
    std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) { return g_sort_desc ? key(a, g_sort_col) > key(b, g_sort_col) : key(a, g_sort_col) < key(b, g_sort_col); });
    for (int s : rows) {
        const prof::StageInfo& si = prof::stage_info(s);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        stage_name_cell(si);
        const ImVec4 hot(1.0f, 0.85f, 0.3f, 1.0f);
        ImGui::TableNextColumn();
        if (s == top_cpu) ImGui::TextColored(hot, "%.3f", m.cpu[s]);
        else ImGui::Text("%.3f", m.cpu[s]);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.cpu_max[s]);
        ImGui::TableNextColumn();
        if (!si.gpu) ImGui::TextDisabled("-");
        else if (s == top_gpu) ImGui::TextColored(hot, "%.3f", m.gpu[s]);
        else ImGui::Text("%.3f", m.gpu[s]);
        ImGui::TableNextColumn();
        if (si.gpu) ImGui::Text("%.3f", m.gpu_max[s]);
        else ImGui::TextDisabled("-");
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * std::max(m.cpu[s], m.gpu[s]) / m.period_avg : 0.0);
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Dummy(ImVec2(14, 0));
    ImGui::SameLine();
    ImGui::TextDisabled("(no stage)");
    ImGui::TableNextColumn();
    ImGui::Text("%.3f", m.cpu_other);
    ImGui::TableNextColumn();
    ImGui::TableNextColumn();
    ImGui::Text("%.3f", m.gpu_other);
    ImGui::EndTable();
}
#endif

// the threads with stages a frame: rac2's lanes, or the workers and the main thread
void own_threads_table(const prof::Summary& m) {
#if RAC_PROF_LANES
    if (!ImGui::BeginTable("lanes", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) return;
    ImGui::TableSetupColumn("Thread (a host frame)");
    ImGui::TableSetupColumn("busy ms");
    ImGui::TableSetupColumn("waits ms");
    ImGui::TableSetupColumn("% busy");
    ImGui::TableHeadersRow();
    for (int l = 0; l < prof::kLaneCount; ++l) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (l == m.lane_bound) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%s", prof::lane_name(l));
        else ImGui::TextUnformatted(prof::lane_name(l));
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.lane_busy[l]);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.lane_wait[l]);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.lane_busy[l] / m.period_avg : 0.0);
    }
    ImGui::EndTable();
#else
    if (!ImGui::BeginTable("workers", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) return;
    ImGui::TableSetupColumn("Worker (per frame)");
    ImGui::TableSetupColumn("busy ms");
    ImGui::TableSetupColumn("CPU ms");
    ImGui::TableSetupColumn("% of frame");
    ImGui::TableHeadersRow();
    for (int w = 0; w < prof::kWorkerCount; ++w) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(prof::worker_name(w));
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.worker_busy[w]);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.worker_cpu[w]);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.worker_busy[w] / m.period_avg : 0.0);
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted("main thread");
    ImGui::TableNextColumn();
    ImGui::Text("%.3f", m.main_work);
    ImGui::TableNextColumn();
    ImGui::Text("%.3f", m.main_cpu);
    ImGui::TableNextColumn();
    ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.main_work / m.period_avg : 0.0);
    ImGui::EndTable();
#endif
}

void threads_section(const prof::Summary& m) {
    const prof::Resources& R = prof::resources();
    ImGui::Text("Process: %.0f %% of one core (%d logical CPUs: %.1f %% of the machine)", R.process_cpu_pct, R.cpus, R.process_cpu_pct / std::max(1, R.cpus));
    own_threads_table(m);
    ImGui::TextDisabled("Every thread of the process (CPU %% of one core, sampled twice a second):");
    if (ImGui::BeginTable("threads", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0, 22.0f * 8))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("CPU %", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableHeadersRow();
        for (const prof::ThreadRow& t : R.threads) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (t.ours) ImGui::TextUnformatted(t.name.c_str());
            else ImGui::TextDisabled("%s", t.name.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%llu", static_cast<unsigned long long>(t.tid));
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", t.cpu_pct);
        }
        ImGui::EndTable();
    }
}

// the GL objects, or the renderer's allocations, per owner (gl_scan)
void alloc_scan_section(bool vk) {
    ImGui::Separator();
    const double now = ImGui::GetTime();
    if (ImGui::Button(vk ? "Count Vulkan allocations" : "Count GL objects") || (g_gl_auto && now - g_gl_scanned > 2.0)) {
        prof::gl_scan(&g_gl_rows);
        g_gl_scanned = now;
    }
    ImGui::SameLine();
    ImGui::Checkbox("every 2 s", &g_gl_auto);
    ImGui::SameLine();
    ImGui::TextDisabled(vk ? "(the renderer's images and buffers, by use)" : "(each texture's, buffer's and renderbuffer's size, per owner; a few ms)");
    if (g_gl_rows.empty()) return;
    uint64_t tot = 0;
    for (const prof::GlOwnerRow& r : g_gl_rows) tot += r.tex_bytes + r.buf_bytes + r.rb_bytes;
    ImGui::Text("%s: %.1f MB in all (the window's own buffers not counted)", vk ? "Vulkan allocations" : "GL objects", mb(tot));
    if (ImGui::BeginTable("gl", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0, 22.0f * 10))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Owner", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("MB", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("textures", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("buffers", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("renderbuffers", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableHeadersRow();
        for (const prof::GlOwnerRow& r : g_gl_rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.owner.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", mb(r.tex_bytes + r.buf_bytes + r.rb_bytes));
            ImGui::TableNextColumn();
            if (r.textures > 0) ImGui::Text("%d: %.1f", r.textures, mb(r.tex_bytes));
            ImGui::TableNextColumn();
            if (r.buffers > 0) ImGui::Text("%d: %.1f", r.buffers, mb(r.buf_bytes));
            ImGui::TableNextColumn();
            if (r.renderbuffers > 0) ImGui::Text("%d: %.1f", r.renderbuffers, mb(r.rb_bytes));
        }
        ImGui::EndTable();
    }
}

void memory_section(const Options& o) {
    const prof::Resources& R = prof::resources();
    ImGui::Text("Process: resident %.0f MB (peak %.0f MB), address space %.0f MB", mb(R.rss), mb(R.rss_peak), mb(R.virt));
    ImGui::TextDisabled("The EE's RAM (32 MB) and scratchpad, the IOP's RAM: fixed, inside the resident memory");
    const bool vk = R.api == "Vulkan";
#if RAC_PROF_GPU_INFO
    ImGui::Text("GPU: %s (%s)", R.gpu_name.c_str(), R.gpu_driver.c_str());
#else
    ImGui::Text("GPU: %s (%s, %s)", R.gl_renderer.c_str(), R.gl_vendor.c_str(), R.api.c_str());
#endif
    if (R.vk_budget)
        ImGui::Text("Vulkan (VK_EXT_memory_budget): device-local heaps %.0f MB, this process uses %.0f MB of its %.0f MB budget", mb(R.vk_heap_size), mb(R.vk_heap_usage),
                    mb(R.vk_heap_budget));
#if RAC_PROF_GPU_INFO
    if (R.mtl_mem)
        ImGui::Text("Metal: this process has %.0f MB allocated on the device, of a recommended working set of %.0f MB", mb(R.mtl_allocated), mb(R.mtl_working_set));
#endif
    if (R.drm) {
        ImGui::Text("Kernel (%s): this process %.0f MB in VRAM, %.0f MB in GTT (system memory the GPU maps)", R.drm_driver.c_str(), mb(R.drm_vram), mb(R.drm_gtt));
        if (R.dev_vram_total > 0)
            ImGui::Text("Device: VRAM %.0f / %.0f MB used, GTT %.0f / %.0f MB (every process)", mb(R.dev_vram_used), mb(R.dev_vram_total), mb(R.dev_gtt_used), mb(R.dev_gtt_total));
        if (R.gpu_busy_pct >= 0) ImGui::Text("GPU busy with this process: %.0f %% (the kernel's account)", R.gpu_busy_pct);
    }
    if (R.nvx)
        ImGui::Text("GL_NVX_gpu_memory_info: dedicated %.0f MB, available %.0f / %.0f MB, evicted %.0f MB", mb(R.nvx_dedicated), mb(R.nvx_available), mb(R.nvx_total), mb(R.nvx_evicted));
    if (R.ati) ImGui::Text("GL_ATI_meminfo, free: textures %.0f MB, buffers %.0f MB, renderbuffers %.0f MB", mb(R.ati_tex_free), mb(R.ati_vbo_free), mb(R.ati_rb_free));
    if (!R.drm && !R.nvx && !R.ati && !R.vk_budget) ImGui::TextDisabled("(the driver gives no GPU memory figures)");
    if (o.alloc_scan) alloc_scan_section(vk);
}

#if !RAC_PROF_LANES
const char* bound_line(const prof::Summary& m, const Options& o, std::string* buf) {
    switch (m.bound) {
        case prof::Bound::Gpu: return "GPU-bound";
        case prof::Bound::MainThread: return "CPU-bound (main thread)";
        case prof::Bound::GameThread: return "game thread-bound";
        case prof::Bound::Cap: return o.cap_text;
        default: break;
    }
    const int w = bound_worker(m.bound);
    if (w < 0) return "no single bottleneck";
    if (o.bound_short != nullptr)
        if (const char* s = o.bound_short(m.bound); s != nullptr) return s;
    *buf = prof::worker_name(w);
    *buf += "-bound";
    return buf->c_str();
}
#endif

}  // namespace

void tab(const Options& o) {
    prof::request();  // (recorded while the tab is shown)
    static bool sized = false;  // (the menu's window made room for the tables the first time)
    if (!sized) {
        sized = true;
        if (o.min_window_w > 0 || o.min_window_h > 0) {
            const ImVec2 cur = ImGui::GetWindowSize();
            ImGui::SetWindowSize(ImVec2(std::max(cur.x, o.min_window_w), std::max(cur.y, o.min_window_h)));
        }
    }
    if (ImGui::Checkbox("Overlay", &g_overlay)) prof::set_pinned(g_overlay);
    ImGui::SameLine();
    bool fr = prof::frozen();
    if (ImGui::Checkbox("Freeze", &fr)) prof::set_frozen(fr);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::SliderInt("frames", &g_window, 30, prof::history_capacity());
    ImGui::SameLine();
    if (ImGui::Button("Export CSV")) {
        const std::string f = stamp_name(".csv");
        g_export_msg = prof::export_csv(f.c_str(), g_window) ? "wrote " + f : "could not write " + f;
    }
    ImGui::SameLine();
    if (prof::trace_active()) {
        ImGui::BeginDisabled();
        ImGui::Button("Tracing...");
        ImGui::EndDisabled();
    } else if (ImGui::Button("Chrome trace (300 frames)")) {
        prof::trace_start(stamp_name(".json").c_str(), 300);
    }
    if (!g_export_msg.empty()) ImGui::TextDisabled("%s", g_export_msg.c_str());
    if (const std::string ts = prof::trace_status(); !ts.empty()) ImGui::TextDisabled("Chrome trace: %s", ts.c_str());

    const prof::Summary m = prof::summarize(g_window);
    if (m.frames == 0) {
        ImGui::TextDisabled("Recording: the numbers come with the next frames.");
        return;
    }
#if RAC_PROF_LANES
    summary_lines(m, o);
    frame_graph(g_window, 110.0f, true, o);
    ImGui::TextColored(ImVec4(0.94f, 0.94f, 0.94f, 1), "host frame");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.31f, 0.67f, 1, 1), "%s thread busy", prof::lane_name(o.graph_lane));
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.59f, 0.16f, 1), "GPU");
    ImGui::TextDisabled("Each thread's stages a host frame (faded: waits), on one scale:");
    bars(m, 18.0f, true);
#else
    summary_lines(m, o);
    frame_graph(g_window, 120.0f, true, o);
    ImGui::TextColored(ImVec4(0.94f, 0.94f, 0.94f, 1), "frame");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.31f, 0.67f, 1, 1), "main thread work");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.59f, 0.16f, 1), "GPU busy");
    bars(m, 20.0f);
#endif
    stage_table(m);
    if (ImGui::CollapsingHeader("Threads", ImGuiTreeNodeFlags_DefaultOpen)) threads_section(m);
    if (ImGui::CollapsingHeader("Memory", ImGuiTreeNodeFlags_DefaultOpen)) memory_section(o);
}

bool overlay_wanted() {
    static bool env_done = false;  // (testing: <prefix>PROFILER_OVERLAY=1, the overlay on from the start, e.g. in a menu shot)
    if (!env_done) {
        env_done = true;
        if (const char* e = std::getenv(RAC_ENV("PROFILER_OVERLAY")); e != nullptr && std::atoi(e) != 0) {
            g_overlay = true;
            prof::set_pinned(true);
        }
    }
    return g_overlay;
}

void overlay(const Options& o) {
    if (!overlay_wanted()) return;
    const prof::Summary m = prof::summarize(120);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - 8, vp->WorkPos.y + 8), ImGuiCond_Always, ImVec2(1, 0));
#if RAC_PROF_LANES
    ImGui::SetNextWindowSize(ImVec2(440, 0), ImGuiCond_Always);
#else
    ImGui::SetNextWindowSize(ImVec2(420, 0), ImGuiCond_Always);
#endif
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (ImGui::Begin("profiler overlay", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
        if (m.frames == 0) {
            ImGui::TextDisabled("profiler: recording");
        } else {
#if RAC_PROF_LANES
#if RAC_PROF_VSYNC
            ImGui::Text("%.1f fps  %.2f ms (max %.1f, 1%% low %.0f fps)  game %.1f vsync/s", m.fps, m.period_avg, m.period_max, m.low1_fps, vsync_rate(m));
#else
            ImGui::Text("%.1f fps  %.2f ms (max %.1f, 1%% low %.0f fps)", m.fps, m.period_avg, m.period_max, m.low1_fps);
#endif
            ImGui::TextColored(ImVec4(1, 0.85f, 0.3f, 1), "%s", m.bound_text.c_str());
            frame_graph(120, 46.0f, false, o);
            bars(m, 8.0f, false);
#else
            ImGui::Text("%.1f fps  %.2f ms  (max %.1f, 1%% low %.0f fps)", m.fps, m.period_avg, m.period_max, m.low1_fps);
#if RAC_PROF_FRAME_ACCOUNT
            if (m.pictures_fps > m.fps + 0.5) ImGui::Text("%.1f pictures a second (frame extrapolation)", m.pictures_fps);
#endif
            ImGui::Text("CPU %.2f ms (game %.2f)  GPU %.2f ms  waits %.2f", m.main_work, m.game_code, m.gpu_busy, m.waits);
            std::string buf;
            ImGui::TextColored(ImVec4(1, 0.85f, 0.3f, 1), "%s", bound_line(m, o, &buf));
            frame_graph(120, 50.0f, false, o);
            bars(m, 10.0f);
#endif
        }
    }
    ImGui::End();
}

}  // namespace rac::prof::view
