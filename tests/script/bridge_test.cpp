// tests/script/bridge_test.cpp: a mod written for rac1_mod.h, compiled to WebAssembly (bridge_plugin.c), run by
// sdk/wasm/host/rac1_wasm_bridge on a stand-in table: every service gets what the mod passed and the mod what it gave back;
// the callbacks' arguments; objects spawned inside a spawn while the memory moves; what the sandbox must refuse; the C library
// against this machine's (libc_cases.inc compiled on both sides).
#include <cfenv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <rac1_mod.h>

#include "host/rac1_wasm_bridge.h"

namespace {
int fails = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++fails;
    }
}

std::string g_want;                // what the mod says it passes to the next service
std::vector<std::string> g_lines;  // the log
int g_seen = 0;

class T {  // what a service got, as the same text
public:
    explicit T(const char* name) : s_(std::string("want ") + name) {}
    ~T() {
        ++g_seen;
        check(s_ == g_want, "the mod passed\n  " + g_want + "\nthe game got\n  " + s_);
    }
    template <class V> void value(V v) {
        std::uint32_t w = 0;
        if constexpr (std::is_same_v<V, float>) std::memcpy(&w, &v, 4);
        else w = static_cast<std::uint32_t>(v);
        word(w);
    }
    void text(const char* s) { s_ += std::string(" ") + (s != nullptr ? s : "null"); }
    template <class V> void words(const V* p, int n) {
        if (p == nullptr) {
            s_ += " null";
            return;
        }
        const std::size_t each = sizeof(V) == 1 ? 1 : 4;
        for (int k = 0; k < n; ++k) {
            std::uint32_t w = 0;
            std::memcpy(&w, reinterpret_cast<const char*>(p) + static_cast<std::size_t>(k) * each, each);
            word(w);
        }
    }
    template <class V> void fill(V* p, int n) {
        if (p == nullptr) return;
        for (int k = 0; k < n; ++k) {
            const std::uint32_t w = sizeof(V) == 1 ? static_cast<std::uint32_t>('A' + k % 26) : 0x40000000u + static_cast<std::uint32_t>(k);
            std::memcpy(p + k, &w, sizeof(V));
        }
    }
    template <class V> void fill_struct(V* p, int n) {
        if (p == nullptr) return;
        for (int k = 1; k < n; ++k) {
            const std::uint32_t w = 0x40000000u + static_cast<std::uint32_t>(k);
            std::memcpy(reinterpret_cast<char*>(p) + 4 * k, &w, 4);
        }
    }

private:
    void word(std::uint32_t w) {
        char b[16];
        std::snprintf(b, sizeof b, " %08x", w);
        s_ += b;
    }
    std::string s_;
};

#define GAME
#include "rac1_services_test.inc"

// -- the stand-in game's log and classes --
std::vector<rac1_class_def> g_defs;
std::uint32_t g_next = 100;
const char* g_track = nullptr;

void log_line(const char* text) {
    if (std::strncmp(text, "want ", 5) == 0) g_want = text;
    else g_lines.push_back(text);
}
int class_define(const rac1_class_def* d) {
    g_lines.push_back(std::string("class ") + d->name + (d->update != nullptr ? " update" : "") + (d->hit != nullptr ? " hit" : ""));
    g_defs.push_back(*d);
    return 1;
}
std::uint32_t object_spawn(std::int32_t cls, const float pos[3], float yaw) {
    const std::uint32_t h = g_next++;
    rac1_spawn s{};
    s.size = sizeof s;
    std::memcpy(s.pos, pos, 12);
    s.yaw = yaw;
    s.params = cls == 5 ? "speed=2 name=crate" : nullptr;
    s.placed = cls;
    s.index = static_cast<std::int32_t>(h) - 100;
    g_defs[0].spawn(g_defs[0].user, h, &s);
    return h;
}
const char* music_track_now() { return g_track; }

rac1_api table() {
    rac1_api t{};
    t.abi = RAC1_MOD_ABI;
    t.size = sizeof t;
    fill_table(t);
    t.class_define = class_define;
    t.music_track_now = music_track_now;
    return t;
}

// `what` done by a mod of its own: the log it left
std::vector<std::string> once(const std::vector<std::uint8_t>& wasm, const rac1_api& api, const char* what, std::string* error) {
    g_defs.clear();
    rac1_wasm::Bridge b;
    rac1_mod m{};
    check(b.load(wasm, &api) && b.main(&m) == 0, std::string(what) + ": load: " + b.error());
    g_lines.clear();
    if (m.test != nullptr) m.test(m.user, what, 1);
    *error = b.error();
    if (b.stopped()) {  // a stopped mod does nothing more, and says so once
        const std::size_t n = g_lines.size();
        m.level_end(m.user);
        std::uint8_t buf[8];
        check(g_lines.size() == n && m.save(m.user, buf, 8) == 0 && m.object_update(m.user, 0x1234560u, 7, -3) == 0, std::string(what) + ": a stopped mod goes on");
    }
    return g_lines;
}

void expect(const std::vector<std::string>& got, const std::vector<std::string>& want, const char* what) {
    for (std::size_t k = 0; k < std::max(got.size(), want.size()); ++k) {
        const std::string g = k < got.size() ? got[k] : "(nothing)", w = k < want.size() ? want[k] : "(nothing)";
        check(g == w, std::string(what) + ", line " + std::to_string(k) + ":\n  got  " + g + "\n  want " + w);
    }
}

std::vector<std::string>* g_native;
#include "libc_cases.inc"
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<std::uint8_t> wasm((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const rac1_api plain = table();
    rac1_api api = plain;
    api.log = log_line;
    std::string error;

    {  // the load, and each callback
        rac1_wasm::Bridge b;
        rac1_mod m{};
        check(b.load(wasm, &api), "load: " + b.error());
        check(b.abi() == RAC1_MOD_ABI, "the mod's ABI");
        check(b.main(&m) == 0, "rac1_mod_main: " + b.error());
        expect(g_lines, {"class crate update hit", "class plain", "main abi 20 size 1 class 1 1 ram 0"}, "main");
        check(m.frame == nullptr && m.hud == nullptr && m.load != nullptr && m.boss != nullptr && m.section_leave == nullptr && m.shutdown == nullptr, "only the callbacks it has");
        g_lines.clear();
        const rac1_level_info l{3, 20, "night-arena", 1, 238};
        m.level_start(m.user, &l);
        check(m.object_update(m.user, 0x1234560u, 7, -3) == 1 && m.object_update(m.user, 0x1234560u, 8, -3) == 0, "object_update's result");
        std::vector<std::uint8_t> buf(0xff00, 0xee);
        check(m.save(m.user, buf.data(), static_cast<std::uint32_t>(buf.size())) == buf.size(), "save's count");
        bool same = true;
        std::uint32_t sum = 0;
        for (std::size_t k = 0; k < buf.size(); ++k) {
            same = same && buf[k] == static_cast<std::uint8_t>(k * 7);
            sum = sum * 31 + buf[k];
        }
        check(same, "save's bytes");
        m.load(m.user, buf.data(), static_cast<std::uint32_t>(buf.size()));
        m.load(m.user, nullptr, 0);
        check(m.session_save(m.user, buf.data(), 16) == 0, "session_save: none");
        m.trigger(m.user, 4, "gate", 1);
        const rac1_respawn r{sizeof r, 2, nullptr, {1, 2.5f, 3}, -1.25f}, r2{sizeof r2, 3, "arena", {1, 2.5f, 3}, 0.5f};
        m.respawn(m.user, &r);
        m.respawn(m.user, &r2);
        m.section_enter(m.user, "lava", "");
        m.rail(m.user, 2, "escape", 1);
        m.boss(m.user, "rex", 12, 77, 3);
        m.level_end(m.user);
        char sums[64];
        std::snprintf(sums, sizeof sums, "load bytes 65280 %08x", sum);
        expect(g_lines, {"level_start mod: 3 20 'night-arena' 1 238", sums, "load none 0 00000000", "trigger 4 gate 1", "respawn 28 2 (none) 2.50 -1.25",
                         "respawn 28 3 arena 2.50 0.50", "section_enter lava ''", "rail 2 escape 1", "boss rex 12 77 3", "level_end mod"}, "callbacks");
    }
    {  // the other callbacks, on a game newer than the mod
        rac1_api a = api;
        a.abi = RAC1_MOD_ABI + 1;
        rac1_wasm::Bridge b;
        rac1_mod m{};
        check(b.load(wasm, &a) && b.main(&m) == 0, "load (newer game): " + b.error());
        g_lines.clear();
        const std::uint8_t d[3] = {1, 2, 3};
        m.new_game(m.user);
        m.frame(m.user);
        m.camera(m.user);
        m.hud(m.user);
        m.session_load(m.user, d, 3);
        m.section_leave(m.user, "lava");
        m.shutdown(m.user);
        expect(g_lines, {"new_game mod", "frame mod", "camera mod", "hud mod", "load bytes 3 00000402", "section_leave mod lava", "shutdown mod"}, "the other callbacks");
    }
    {  // a class: spawns inside spawns while the memory grows, its state, its hits
        g_defs.clear();
        rac1_api a = api;
        a.object_spawn = object_spawn;
        rac1_wasm::Bridge b;
        rac1_mod m{};
        check(b.load(wasm, &a) && b.main(&m) == 0, "load (classes)");
        g_lines.clear();
        g_next = 100;
        const float p[3] = {10, 20, 30};
        object_spawn(2, p, 0.5f);
        const rac1_class_def& d = g_defs[0];
        for (int k = 0; k < 3; ++k) d.update(d.user, 101);
        const rac1_hit h{sizeof h, 9, 0x20, 1.5f, {1, 2, 3}, {4, 5, 6}};
        d.hit(d.user, 102, &h);
        for (std::uint32_t o : {101u, 100u, 103u, 102u}) d.remove(d.user, o);
        expect(g_lines, {"spawn A obj 103 size 32 at 13.00 20.00 30.00 yaw 3.50 params speed=2 name=crate placed 5 index 3", "inner 103",
                         "spawn A obj 102 size 32 at 12.00 20.00 30.00 yaw 2.50 params speed=2 name=crate placed 5 index 2", "inner 102",
                         "spawn A obj 101 size 32 at 11.00 20.00 30.00 yaw 1.50 params speed=2 name=crate placed 5 index 1", "inner 101",
                         "spawn A obj 100 size 32 at 10.00 20.00 30.00 yaw 0.50 params (none) placed 2 index 0",
                         "hit 102 from 9 kinds 20 strength 1.50 point 3.00 dir 6.00", "remove A obj 101 updates 3 params speed=2 name=crate",
                         "remove A obj 100 updates 0 params (none)", "remove A obj 103 updates 0 params speed=2 name=crate",
                         "remove A obj 102 updates 0 params speed=2 name=crate"}, "classes");
        check(!b.stopped(), "classes: " + b.error());
    }
    int calls = 0;
    for (const char* what : {"all", "null"}) {  // each service, with its pointers, then NULL where it may be
        g_seen = 0;
        rac1_api a = api;
        static void (*service)(const char*);
        service = plain.log;  // (the mod's "want" lines apart, `log` is checked as any other)
        a.log = [](const char* t) {
            if (std::strncmp(t, "want ", 5) == 0 || std::strstr(t, " calls, ") != nullptr || std::strncmp(t, "WRONG", 5) == 0 || std::strncmp(t, "main ", 5) == 0 || std::strncmp(t, "stopped", 7) == 0) log_line(t);
            else service(t);
        };
        const std::vector<std::string> got = once(wasm, a, what, &error);
        calls = g_seen;
        expect(got, {std::string(what) + ": " + std::to_string(g_seen) + " calls, 0 wrong, frame 1"}, what);
        check(error.empty(), std::string(what) + ": " + error);
    }
    check(calls > 100, "every service called");
    // what is refused, and why
    const struct { const char *what, *why; } bad[] = {
        {"in", "argument 1 is not inside the mod's memory"}, {"out", "argument 0 is not inside the mod's memory"},
        {"count", "argument 2 is not inside the mod's memory"}, {"string", "argument 3: a text with no end"},
        {"struct", "argument 0 is not inside the mod's memory"}, {"no null", "argument 0 is NULL"},
        {"endless", "it ran too long"}, {"deep", "its calls go too deep"}, {"raw", "ov: not for a WebAssembly mod"}, {"path", "mod_path: not for a WebAssembly mod"}};
    for (const auto& c : bad) {
        const std::vector<std::string> got = once(wasm, api, c.what, &error);
        check(error.find(c.why) != std::string::npos, std::string(c.what) + ": refused with: " + error);
        check(got.size() == 1 && got[0].rfind("stopped: ", 0) == 0, std::string(c.what) + ": the log says it once");
    }
    {  // a failure in a callback the game ran for the mod's own call stops the outer call too
        rac1_api a = api;
        a.object_spawn = [](std::int32_t, const float*, float) -> std::uint32_t {
            const rac1_hit h{sizeof h, 0, 0xdead, 0, {}, {}};
            g_defs[0].hit(g_defs[0].user, 1, &h);
            return 1;
        };
        const std::vector<std::string> got = once(wasm, a, "nested", &error);
        check(got.size() == 1 && got[0].rfind("stopped: ", 0) == 0, "a failure inside a nested callback ends the outer call: " + (got.empty() ? error : got.back()));
    }
    {  // a service an older game has not
        rac1_api a = api;
        a.camera_position = nullptr;
        once(wasm, a, "out", &error);
        check(error.find("camera_position: not in this game") != std::string::npos, "a missing service: " + error);
    }
    {  // the steps of a call, the same each time
        std::uint64_t steps[2];
        for (std::uint64_t& n : steps) {
            rac1_wasm::Bridge b;
            rac1_mod m{};
            check(b.load(wasm, &api) && b.main(&m) == 0, "load (steps)");
            g_lines.clear();
            m.test(m.user, "long", 1);
            expect(g_lines, {"counted 1000000"}, "a long loop within the budget");
            n = b.most_steps();
        }
        check(steps[0] == steps[1] && steps[0] >= 1000000 && steps[0] < 1001000, "its steps: " + std::to_string(steps[0]) + ", " + std::to_string(steps[1]));
    }
    expect(once(wasm, api, "track", &error), {"track (none)"}, "music_track_now");
    g_track = "finale";
    expect(once(wasm, api, "track", &error), {"track finale"}, "music_track_now");
    {
        rac1_api a = api;
        a.objects_near = [](const float*, float, std::uint32_t* out, std::int32_t max) -> std::int32_t { return out != nullptr ? max : 99; };
        expect(once(wasm, a, "minus", &error), {"near -5"}, "a negative count with no array: given as it is, with room for none");
    }
    {
        const std::vector<std::string> got = once(wasm, api, "memory", &error);
        check(got.size() == 1 && got[0].rfind("refused after ", 0) == 0, "the memory's limit: " + (got.empty() ? error : got[0]));
    }
    for (const int mode : {FE_TONEAREST, FE_TOWARDZERO}) {  // (the game runs its mods rounding toward zero)
        std::fesetround(mode);
        const std::vector<std::string> got = once(wasm, api, "libc", &error);
        std::vector<std::string> native;
        g_native = &native;
        libc_cases([](const char* s) { g_native->push_back(std::string("libc ") + s); });
        std::fesetround(FE_TONEAREST);
        check(native.size() > 400 && error.empty(), "the C library's cases: " + error);
        expect(got, native, mode == FE_TONEAREST ? "libc" : "libc, rounding toward zero");
    }
    std::printf("%s: %d services called, %zu bytes of mod\n", fails == 0 ? "all checks passed" : "checks failed", calls, wasm.size());
    return fails == 0 ? 0 : 1;
}
