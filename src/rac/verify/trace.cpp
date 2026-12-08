// The behaviour trace's file (see trace.h).
#include <rac/verify/trace.h>

#include <rac/core/env.h>  // (rac_game_config.h: RAC_GAME_TRACE_ID)

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>

// RAC_KNOB_TRACE_FLUSH: 1 (unset) the header and each frame flushed, 0 neither (src/rac/verify/CMakeLists.txt)
#if !defined(RAC_KNOB_TRACE_FLUSH)
#define RAC_KNOB_TRACE_FLUSH 1
#endif

namespace rac::verify {

namespace {

constexpr char kMagic[] = "R1BT";  // (4 bytes of it)
constexpr uint32_t kGame = RAC_GAME_TRACE_ID;

FILE* g_file = nullptr;
bool g_active = false;
std::mutex g_audio_mutex;
std::vector<TraceAudio> g_audio;
std::vector<uint8_t> g_out;

inline void put_u8(uint8_t v) { g_out.push_back(v); }
inline void put_u16(uint16_t v) {
    g_out.push_back(static_cast<uint8_t>(v));
    g_out.push_back(static_cast<uint8_t>(v >> 8));
}
inline void put_u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) g_out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
inline void put_i32(int32_t v) { put_u32(static_cast<uint32_t>(v)); }
inline void put_f32(float v) { put_u32(std::bit_cast<uint32_t>(v)); }
inline void put_vec3(const float (&v)[3]) {
    for (float x : v) put_f32(x);
}

}  // namespace

bool trace_open() {
    if (g_file != nullptr) return true;
    const char* path = std::getenv(RAC_ENV("BEHAV_TRACE"));
    if (path == nullptr || *path == '\0') return false;
    g_file = std::fopen(path, "wb");
    if (g_file == nullptr) {
#if RAC_KNOB_TRACE_FLUSH
        std::fprintf(stderr, "[behav_trace] %s cannot be written\n", path);
#else
        std::fprintf(stderr, "[behav_trace] failed to open '%s' for writing\n", path);
#endif
        return false;
    }
    g_out.clear();
#if !RAC_KNOB_TRACE_FLUSH
    g_out.reserve(64 * 1024);
#endif
    g_out.insert(g_out.end(), kMagic, kMagic + 4);
    put_u32(kTraceVersion);
    put_u32(0);
    put_u32(kGame);
    std::fwrite(g_out.data(), 1, g_out.size(), g_file);
#if RAC_KNOB_TRACE_FLUSH
    std::fflush(g_file);
    g_out.reserve(64 * 1024);
#endif
    g_active = true;
#if RAC_KNOB_TRACE_FLUSH
    std::printf("[behav_trace] recording %s v%u (game %u) to %s\n", kMagic, kTraceVersion, kGame, path);
#else
    std::printf("[behav_trace] recording %s v%u trace to %s\n", kMagic, kTraceVersion, path);
#endif
    return true;
}

void trace_close() {
    g_active = false;
    if (g_file != nullptr) {
        std::fflush(g_file);
        std::fclose(g_file);
        g_file = nullptr;
    }
}

bool trace_active() { return g_active; }

void trace_audio(const TraceAudio& ev) {
    if (!g_active) return;
    std::scoped_lock lock(g_audio_mutex);
    g_audio.push_back(ev);
}

void trace_frame(const TraceFrame& f, std::vector<TraceMoby>& mobys) {
    if (!g_active || g_file == nullptr) return;
    std::sort(mobys.begin(), mobys.end(), [](const TraceMoby& a, const TraceMoby& b) {
        const int ad = a.uid >= 0 ? 0 : 1, bd = b.uid >= 0 ? 0 : 1;
        if (ad != bd) return ad < bd;
        if (ad == 0 && a.uid != b.uid) return a.uid < b.uid;
        if (a.slot_idx != b.slot_idx) return a.slot_idx < b.slot_idx;
        return a.class_id < b.class_id;
    });
    std::vector<TraceAudio> audio;
    {
        std::scoped_lock lock(g_audio_mutex);
        audio.swap(g_audio);
    }

    g_out.clear();
    // the header, 144 bytes
    put_u32(static_cast<uint32_t>(f.frame));
    put_u32(static_cast<uint32_t>(f.frame >> 32));
    put_i32(f.level_id);
    put_i32(f.ovl_unit);
    put_i32(f.game_mode);
    put_u32(f.rng_seed);
    put_i32(f.bolts);
    put_i32(f.hero_state);
    put_i32(f.hero_substate);
    put_i32(f.hero_health);
    put_i32(f.hero_item);
    put_i32(f.hero_ammo);
    put_vec3(f.hero_pos);
    put_vec3(f.hero_rot);
    put_vec3(f.hero_vel);
    put_f32(f.hero_anim_pos);
    put_u8(f.hero_mode);
    put_u8(f.hero_anim_cur);
    put_u8(f.hero_anim_next);
    put_u8(f.hero_anim_frame);
    put_i32(f.cam_type);
    put_vec3(f.cam_pos);
    put_vec3(f.cam_rot);
    put_f32(f.cam_fov);
    put_i32(f.ui_menu_state);
    put_i32(f.ui_menu_page);
    put_u32(static_cast<uint32_t>(mobys.size()));
    put_u32(static_cast<uint32_t>(audio.size()));
    put_u32(0);
    for (const TraceMoby& s : mobys) {  // (48 bytes)
        put_u16(static_cast<uint16_t>(s.class_id));
        put_u16(static_cast<uint16_t>(s.uid));
        put_u16(s.slot_idx);
        put_u16(s.mode_bits);
        put_u8(static_cast<uint8_t>(s.state));
        put_u8(static_cast<uint8_t>(s.group_id));
        put_u8(s.anim_cur);
        put_u8(s.anim_next);
        put_u8(s.anim_frame);
        put_u8(s.drawn);
        put_u16(0);
        put_vec3(s.pos);
        put_vec3(s.rot);
        put_f32(s.scale);
        put_f32(s.anim_pos);
    }
    for (const TraceAudio& ev : audio) {  // (16 bytes)
        put_u16(ev.kind);
        put_u16(ev.flags);
        put_u32(ev.id);
        put_u16(static_cast<uint16_t>(ev.vol));
        put_u16(static_cast<uint16_t>(ev.pan));
        put_u16(static_cast<uint16_t>(ev.pm));
        put_u16(static_cast<uint16_t>(ev.pb));
    }
    std::fwrite(g_out.data(), 1, g_out.size(), g_file);
#if RAC_KNOB_TRACE_FLUSH
    std::fflush(g_file);
#endif
}

}  // namespace rac::verify
