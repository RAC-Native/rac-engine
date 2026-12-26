// tests/verify/trace_test.cpp <file>: made up frames through rac::verify's trace (<file>.r1bt), and the same values as text (<file>.txt, a
// line each frame, moby and sound: the floats' bits), for read_trace.py to compare with what the tool reads.
#include <rac/verify/trace.h>

#include <algorithm>
#include <bit>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>

using namespace rac::verify;

namespace {
int fails = 0;
#define CHECK(x) ((x) ? void() : (++fails, void(std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x))))

std::mt19937 g_rng(1);
template <class T> void fill(T& v) {
    const uint32_t u = g_rng();
    if constexpr (std::is_same_v<T, float>) v = std::bit_cast<float>(u % 4 != 0 ? 0x42000000u | (u >> 8) : u);  // (any bits: NaNs, infinities)
    else v = static_cast<T>(u);
}
void fill(float (&v)[3]) { for (float& x : v) fill(x); }

void say(std::ofstream& o, float v) { o << " " << std::bit_cast<uint32_t>(v); }
void say(std::ofstream& o, const float (&v)[3]) { for (float x : v) say(o, x); }
template <class T> void say(std::ofstream& o, const T& v) { o << " " << +v; }
template <class... T> void line(std::ofstream& o, char kind, const T&... v) {
    o << kind;
    (say(o, v), ...);
    o << "\n";
}

TraceMoby moby(bool uid) {
    TraceMoby m;
    fill(m.class_id), fill(m.slot_idx), fill(m.mode_bits), fill(m.state), fill(m.group_id), fill(m.anim_cur), fill(m.anim_next);
    fill(m.anim_frame), fill(m.drawn), fill(m.pos), fill(m.rot), fill(m.scale), fill(m.anim_pos);
    m.uid = static_cast<int16_t>(uid ? g_rng() % 300 : -1 - static_cast<int>(g_rng() % 3));
    return m;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string made = argv[1];
    const std::string file = made + ".r1bt";
    std::ofstream text(made + ".txt", std::ios::binary);
    std::vector<TraceMoby> none;

    CHECK(!trace_active());
    trace_audio({1, 0, 99, 0, 0, 0, 0});  // (off: dropped)
    trace_frame({}, none);
    CHECK(trace_open() && trace_active() && trace_open());
    CHECK(std::filesystem::file_size(file) == 16);
    uintmax_t size = 16;
    for (int n = 0; n < 200; ++n) {
        TraceFrame f;
        f.frame = n < 100 ? static_cast<uint64_t>(n) : (uint64_t{g_rng()} << 32 | g_rng());
        fill(f.level_id), fill(f.ovl_unit), fill(f.game_mode), fill(f.rng_seed), fill(f.bolts), fill(f.hero_state), fill(f.hero_substate);
        fill(f.hero_health), fill(f.hero_item), fill(f.hero_ammo), fill(f.hero_pos), fill(f.hero_rot), fill(f.hero_vel), fill(f.hero_anim_pos);
        fill(f.hero_mode), fill(f.hero_anim_cur), fill(f.hero_anim_next), fill(f.hero_anim_frame), fill(f.cam_type), fill(f.cam_pos);
        fill(f.cam_rot), fill(f.cam_fov), fill(f.ui_menu_state), fill(f.ui_menu_page);
        std::vector<TraceMoby> mobys;
        for (unsigned k = g_rng() % 40; k > 0; --k) mobys.push_back(moby(g_rng() % 4 != 0));
        std::vector<TraceAudio> sounds(g_rng() % 6);
        for (TraceAudio& a : sounds) fill(a.kind), fill(a.flags), fill(a.id), fill(a.vol), fill(a.pan), fill(a.pm), fill(a.pb);
        // (played by another thread: before the frame, so in it)
        std::thread([&] { for (const TraceAudio& a : sounds) trace_audio(a); }).join();
        const size_t count = mobys.size();
        trace_frame(f, mobys);
        CHECK(mobys.size() == count);
        // the ones with a uid by it, the others after them, then by slot
        CHECK(std::is_sorted(mobys.begin(), mobys.end(), [](const TraceMoby& a, const TraceMoby& b) {
            const auto key = [](const TraceMoby& m) { return std::tuple(m.uid < 0, std::max<int>(m.uid, -1), m.slot_idx, m.class_id); };
            return key(a) < key(b);
        }));
        size += 144 + 48 * count + 16 * sounds.size();
        CHECK(std::filesystem::file_size(file) == size);  // (whole frames: a run cut short leaves them)

        line(text, 'f', f.frame, f.level_id, f.ovl_unit, f.game_mode, f.rng_seed, f.bolts, f.hero_state, f.hero_substate, f.hero_health, f.hero_item,
             f.hero_ammo, f.hero_pos, f.hero_rot, f.hero_vel, f.hero_anim_pos, f.hero_mode, f.hero_anim_cur, f.hero_anim_next, f.hero_anim_frame,
             f.cam_type, f.cam_pos, f.cam_rot, f.cam_fov, f.ui_menu_state, f.ui_menu_page);
        for (const TraceMoby& m : mobys)
            line(text, 'm', m.class_id, m.uid, m.slot_idx, m.mode_bits, m.state, m.group_id, m.anim_cur, m.anim_next, m.anim_frame, m.drawn, m.pos,
                 m.rot, m.scale, m.anim_pos);
        for (const TraceAudio& a : sounds) line(text, 'a', a.kind, a.flags, a.id, a.vol, a.pan, a.pm, a.pb);
    }
    trace_close();
    CHECK(!trace_active());
    trace_frame({}, none);
    CHECK(std::filesystem::file_size(file) == size);
    std::printf("trace: %s\n", fails == 0 ? "ok" : "failed");
    return fails != 0;
}
