// tests/script: rac::script's host on a mod built from tests/script/plugin.c, with a stand-in game: the services answer
// from a fake state, the frames run twice give the same log (deterministic), the sandbox refuses what it must.
#include <rac/script/wasm_host.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
int fails = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++fails;
    }
}

struct Game {  // what the services read and write
    std::string log;
    std::int32_t bolts = 100;
    std::uint64_t frame = 0;
    std::uint32_t seed = 12345;
    std::vector<std::string> hud;
};

std::vector<rac::script::HostFn> services(Game& g) {
    using rac::script::Call;
    return {
        {"rac1", "log", "v(i)", [](Call& c) {
             const char* s = c.str(0);
             if (s == nullptr) return c.trap("log: the text is not inside the mod's memory");
             static_cast<Game*>(c.user)->log += std::string("[mod wasm] ") + s + "\n";
         }, &g},
        {"rac1", "bolts", "i()", [](Call& c) { c.ret_i32(static_cast<Game*>(c.user)->bolts); }, &g},
        {"rac1", "bolts_add", "v(i)", [](Call& c) { static_cast<Game*>(c.user)->bolts += c.i32(0); }, &g},
        {"rac1", "hud_text", "v(iiii)", [](Call& c) {
             const char* s = c.str(3);
             if (s == nullptr) return c.trap("hud_text: the text is not inside the mod's memory");
             char b[64];
             std::snprintf(b, sizeof b, "%d,%d %08x ", c.i32(0), c.i32(1), c.u32(2));
             static_cast<Game*>(c.user)->hud.push_back(b + std::string(s));
         }, &g},
        {"rac1", "random", "i()", [](Call& c) {
             Game* g = static_cast<Game*>(c.user);
             g->seed = g->seed * 1103515245u + 12345u;
             c.ret_i32(static_cast<std::int32_t>(g->seed >> 8));
         }, &g},
        {"rac1", "frame_count", "I()", [](Call& c) { c.ret_i64(static_cast<std::int64_t>(static_cast<Game*>(c.user)->frame)); }, &g},
    };
}

std::uint64_t g_most_steps = 0;  // (the most steps one call of the mod's callbacks used)

std::string run(const std::vector<std::uint8_t>& wasm, int frames, std::int32_t* kills) {
    Game g;
    rac::script::WasmPlugin p;
    check(p.load(wasm, services(g)), ("load: " + p.error()).c_str());
    check(p.call("init"), "init");
    g_most_steps = std::max(g_most_steps, p.steps_used());
    for (int f = 0; f < frames; ++f) {
        ++g.frame;
        check(p.call("frame"), ("frame: " + p.error()).c_str());
        g_most_steps = std::max(g_most_steps, p.steps_used());
        check(p.call("hud"), "hud");
        g_most_steps = std::max(g_most_steps, p.steps_used());
    }
    check(p.call("kills_so_far", {}, kills), "kills_so_far");
    return g.log + "bolts " + std::to_string(g.bolts) + "\nhud " + std::to_string(g.hud.size()) + " " +
           (g.hud.empty() ? "" : g.hud.back()) + "\n";
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: script_test <plugin.wasm>\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const std::vector<std::uint8_t> wasm((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    check(!wasm.empty(), "the plugin's bytes");

    std::int32_t k1 = -1, k2 = -2;
    const std::string a = run(wasm, 120, &k1), b = run(wasm, 120, &k2);
    check(a == b && k1 == k2, "two runs give the same log");
    check(a.find("[mod wasm] wasm mod loaded\n") == 0, "init's line first");
    check(a.find("bolts " + std::to_string(100 + 5 * k1) + "\n") != std::string::npos, "bolts_add reached the game");
    check(a.find("hud 120 10,20 ff00ffff night arena") != std::string::npos, "hud_text reached the game");
    check(k1 > 0 && k1 < 120, "random drove the kills");

    {  // the sandbox: bad pointers and the mod's own traps fail the call, the plugin goes on
        Game g;
        rac::script::WasmPlugin p;
        check(p.load(wasm, services(g)), "load (sandbox)");
        check(!p.call("bad_pointer"), "a pointer past the memory is refused");
        check(p.error().find("not inside the mod's memory") != std::string::npos, ("bad_pointer's error: " + p.error()).c_str());
        check(!p.call("no_end"), "a string with no end is refused");
        check(!p.call("crash"), "the mod's trap fails its call");
        check(p.call("hud") && g.hud.size() == 1, "the plugin still runs after its traps");
        check(!p.call("missing"), "a missing export");
        check(!p.call("hud", {1}), "the wrong number of arguments");
        check(!p.has("missing") && p.has("frame"), "has()");
        std::int32_t r = 7;
        check(!p.call("wide_arg", {1}), "an i64 argument is refused");
        check(!p.call("wide_ret", {}, &r) && r == 7, "an i64 result is refused");
    }
    {  // the time limit: the mod's callbacks far below it; an endless loop stopped at the same step every time, the plugin then off
        const rac::script::Limits def;
        std::printf("(steps: the most one callback used %llu, the limit %llu)\n", static_cast<unsigned long long>(g_most_steps),
                    static_cast<unsigned long long>(def.steps_per_call));
        check(g_most_steps > 0 && g_most_steps * 1000 < def.steps_per_call, "the mod's callbacks use under 0.1 % of the limit");
        std::uint64_t used[2] = {};
        for (int k = 0; k < 2; ++k) {
            Game g;
            rac::script::WasmPlugin p;
            rac::script::Limits l;
            l.name = "night-arena";
            l.steps_per_call = 100000;
            check(p.load(wasm, services(g), l), "load (limits)");
            check(!p.call("spin"), "an endless loop is stopped");
            used[k] = p.steps_used();
            check(p.off(), "the plugin is off after it");
            check(p.error().find("night-arena used up its 100000 steps in spin") == 0, ("spin's error: " + p.error()).c_str());
            check(!p.call("hud") && g.hud.empty(), "an off plugin runs nothing more");
            check(p.error().find("night-arena is off") == 0, ("an off plugin's error: " + p.error()).c_str());
            check(p.load(wasm, services(g), l) && !p.off() && p.call("hud"), "a new load turns it on again");
        }
        check(used[0] == used[1] && used[0] > 100000 && used[0] < 100100, "it stops at the same step every time");
        Game g;
        rac::script::WasmPlugin p;
        check(p.load(wasm, services(g)), "load (recursion)");
        check(!p.call("recurse") && !p.off(), "endless recursion: the stack's trap, the plugin not off");
        check(p.call("hud"), "it still runs after the stack's trap");
    }
    {  // an import the game does not give: refused at load
        Game g;
        std::vector<rac::script::HostFn> fewer = services(g);
        fewer.pop_back();
        rac::script::WasmPlugin p;
        check(!p.load(wasm, fewer), "an import nobody gives is refused at load");
        std::printf("(missing import: %s)\n", p.error().c_str());
        check(!p.call("hud") && !p.has("hud"), "nothing runs after a failed load");
    }
    {  // not a module
        rac::script::WasmPlugin p;
        Game g;
        check(!p.load({'n', 'o', 'p', 'e'}, services(g)), "bytes that are no module");
    }
    std::printf("%s\n%s", fails == 0 ? "all checks passed" : "checks failed", a.c_str());
    return fails == 0 ? 0 : 1;
}
