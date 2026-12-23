// tests/script: the step counter (rac/script/wasm_meter.h) on modules built here by hand, malformed and hostile, and on the
// mod of plugin.c cut and changed at random: the host refuses what it must, never reads past a module, and what it lets
// through wasm3 runs within its steps. Best built with the sanitizers: -DCMAKE_CXX_FLAGS=-fsanitize=address,undefined.
#include <rac/script/wasm_host.h>
#include <rac/script/wasm_meter.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
using rac::script::Limits;
using rac::script::Metered;
using rac::script::WasmPlugin;

int fails = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++fails;
    }
}

void leb(Bytes& o, std::uint64_t v) {
    do {
        std::uint8_t b = v & 0x7f;
        v >>= 7;
        if (v != 0) b |= 0x80;
        o.push_back(b);
    } while (v != 0);
}
Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes o;
    for (const Bytes& p : parts) o.insert(o.end(), p.begin(), p.end());
    return o;
}
Bytes sec(std::uint8_t id, const Bytes& payload) {
    Bytes o{id};
    leb(o, payload.size());
    o.insert(o.end(), payload.begin(), payload.end());
    return o;
}
Bytes name(const char* s) {
    Bytes o;
    const std::string n(s);
    leb(o, n.size());
    o.insert(o.end(), n.begin(), n.end());
    return o;
}
const Bytes kHead = {0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00};
const Bytes kTypes = sec(1, {0x01, 0x60, 0x00, 0x00});  // one type: () -> ()

// A module of `bodies.size()` functions of type () -> (), each body its code (after its locals: none) with its end; function
// 0 exported as "f"; `extra`: sections put before the code (globals, exports of their own...), `start`: a start function.
Bytes module(const std::vector<Bytes>& bodies, const Bytes& extra_before_export = {}, const Bytes& exports = {}, int start = -1) {
    Bytes funcs;
    leb(funcs, bodies.size());
    for (std::size_t k = 0; k < bodies.size(); ++k) funcs.push_back(0x00);
    Bytes code;
    leb(code, bodies.size());
    for (const Bytes& b : bodies) {
        Bytes body{0x00};
        body.insert(body.end(), b.begin(), b.end());
        leb(code, body.size());
        code.insert(code.end(), body.begin(), body.end());
    }
    Bytes ex = exports.empty() ? cat({{0x01}, name("f"), {0x00, 0x00}}) : exports;
    Bytes st;
    if (start >= 0) {
        Bytes p;
        leb(p, static_cast<std::uint64_t>(start));
        st = sec(8, p);
    }
    return cat({kHead, kTypes, sec(3, funcs), extra_before_export, sec(7, ex), st, sec(10, code)});
}

bool meters(const Bytes& m, std::string* why = nullptr) {
    Metered out;
    std::string w;
    const bool ok = rac::script::meter_module(m, 1000, &out, &w);
    if (why != nullptr) *why = w;
    return ok;
}

// refused, with the reason holding `part`
void refused(const Bytes& m, const char* part, const char* what) {
    std::string why;
    check(!meters(m, &why), std::string(what) + ": refused");
    check(why.find(part) != std::string::npos, std::string(what) + ": " + why);
}
}  // namespace

int main(int argc, char** argv) {
    const Bytes kLoop = {0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b};  // loop; br 0; end; end

    {  // a plain module: metered, and wasm3 runs it; an endless loop stops; the start function's steps
        std::string why;
        check(meters(module({{0x0b}}), &why), "a module of one empty function: " + why);
        WasmPlugin p;
        Limits l;
        l.name = "hand";
        l.steps_per_call = 5000;
        check(p.load(module({kLoop}), {}, l), "the endless loop loads: " + p.error());
        check(!p.call("f") && p.off(), "the endless loop is stopped, the plugin off");
        check(p.error().find("hand used up its 5000 steps in f") == 0, "its error: " + p.error());
        WasmPlugin q;
        check(!q.load(module({kLoop}, {}, {}, 0), {}, l), "an endless start function fails the load");
        check(q.error().find("hand: its start function used up its") == 0, "its error: " + q.error());
        check(!q.call("f") && !q.has("f"), "nothing runs after it");
        WasmPlugin r;
        check(r.load(module({{0x01, 0x01, 0x0b}}), {}, l) && r.call("f") && r.steps_used() == 3, "three instructions, three steps: " +
              std::to_string(r.steps_used()));
    }
    {  // the counter is the host's: a module may not name it
        // global.set 0 in a module with no global of its own: index 0 would be the counter
        refused(module({{0x42, 0x00, 0x24, 0x00, 0x0b}}), "names a global past the module's own", "a global.set of the counter");
        refused(module({{0x23, 0x00, 0x1a, 0x0b}}), "names a global past the module's own", "a global.get of the counter");
        // one global of its own (mutable i64): global.set 1 is the counter, global.set 0 its own
        const Bytes one_global = sec(6, {0x01, 0x7e, 0x01, 0x42, 0x00, 0x0b});
        check(meters(module({{0x42, 0x05, 0x24, 0x00, 0x0b}}, one_global)), "a global.set of its own global");
        refused(module({{0x42, 0x05, 0x24, 0x01, 0x0b}}, one_global), "names a global past", "a global.set past its own");
        refused(module({{0x0b}}, {}, cat({{0x01}, name("__rac_fuel"), {0x00, 0x00}})), "named like the host's counter",
                "an export named like the counter");
        refused(module({{0x0b}}, {}, cat({{0x01}, name("g"), {0x03, 0x00}})), "a global past the module's own", "an export of the counter");
        // a global whose first value reads the counter
        refused(module({{0x0b}}, sec(6, {0x01, 0x7e, 0x00, 0x23, 0x01, 0x0b})), "names a global past", "a global's value reading the counter");
    }
    {  // malformed
        refused({0x00, 0x61, 0x73, 0x6d, 0x02, 0x00, 0x00, 0x00}, "not a WebAssembly module", "version 2");
        refused({}, "not a WebAssembly module", "nothing");
        refused(cat({kHead, {0x01, 0x7f}}), "past the module's end", "a section longer than the module");
        refused(cat({kHead, {0x01, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00}}), "longer than its type", "a size of six bytes");
        refused(cat({kHead, {0x01, 0xff, 0xff, 0xff, 0xff, 0x7f}}), "past its type's range", "a size past 32 bits");
        refused(cat({kHead, kTypes, kTypes}), "out of order", "a section twice");
        refused(cat({kHead, sec(14, {})}), "does not know", "an unknown section");
        // four billion functions in a few bytes
        refused(cat({kHead, kTypes, sec(3, {0x00}), sec(10, {0xff, 0xff, 0xff, 0xff, 0x0f})}), "larger than its section", "a huge count");
        refused(module({{0x01}}), "without its end", "a body without its end");
        refused(module({{0x0b, 0x01}}), "longer than its code", "code after the body's end");
        refused(module({{0xfd, 0x0c, 0x0b}}), "does not know", "a SIMD instruction");
        refused(module({{0xfe, 0x00, 0x0b}}), "does not know", "an atomic");
        refused(module({{0x06, 0x40, 0x0b, 0x0b}}), "does not know", "an exception's try");
        refused(module({{0x41, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x0b}}), "longer than its type", "an i32.const of six bytes");
        refused(module({{0x0e, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x0b}}), "larger than its section", "a br_table of four billion targets");
        Bytes deep;
        for (int k = 0; k < 20000; ++k) deep.insert(deep.end(), {0x02, 0x40});
        for (int k = 0; k < 20001; ++k) deep.push_back(0x0b);
        refused(module({deep}), "nested too deep", "20000 blocks inside each other");
        // a body with four billion locals
        Bytes many{0x01, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x7f, 0x0b};
        Bytes funcs{0x01, 0x00};
        Bytes code{0x01};
        leb(code, many.size());
        code.insert(code.end(), many.begin(), many.end());
        refused(cat({kHead, kTypes, sec(3, funcs), sec(10, code)}), "too many locals", "four billion locals");
    }
    // the mod of plugin.c: every prefix and changed bytes, never a read past it (the sanitizers), and what loads runs in its steps
    if (argc >= 2) {
        std::ifstream in(argv[1], std::ios::binary);
        const Bytes wasm((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(!wasm.empty(), "the plugin's bytes");
        check(meters(wasm), "the plugin is metered");
        int cut_ok = 0;
        for (std::size_t n = 0; n < wasm.size(); ++n)
            if (meters(Bytes(wasm.begin(), wasm.begin() + static_cast<std::ptrdiff_t>(n)))) ++cut_ok;
        // (a cut at a section's end is a whole module: those few may be metered)
        check(cut_ok < 20, "almost no cut plugin is metered (" + std::to_string(cut_ok) + ")");
        std::uint32_t seed = 2026;
        auto rnd = [&seed] { return seed = seed * 1664525u + 1013904223u; };
        int loaded = 0, metered = 0;
        const char* exports[] = {"init", "frame", "hud", "kills_so_far", "spin", "crash"};
        for (int k = 0; k < 3000; ++k) {
            Bytes m = wasm;
            for (int c = 1 + static_cast<int>(rnd() % 4); c > 0; --c) m[rnd() % m.size()] = static_cast<std::uint8_t>(rnd() >> 24);
            if (!meters(m)) continue;
            ++metered;
            WasmPlugin p;
            Limits l;
            l.steps_per_call = 20000;
            l.steps_at_load = 20000;
            // the plugin's imports, all answered with nothing: the module's own code is what is tested here
            std::vector<rac::script::HostFn> s;
            for (const char* n : {"log", "bolts_add"}) s.push_back({"rac1", n, "v(i)", [](rac::script::Call&) {}, nullptr});
            for (const char* n : {"bolts", "random"}) s.push_back({"rac1", n, "i()", [](rac::script::Call& c) { c.ret_i32(1); }, nullptr});
            s.push_back({"rac1", "hud_text", "v(iiii)", [](rac::script::Call&) {}, nullptr});
            s.push_back({"rac1", "frame_count", "I()", [](rac::script::Call& c) { c.ret_i64(30); }, nullptr});
            if (!p.load(m, s, l)) continue;
            ++loaded;
            for (const char* e : exports) {
                p.call(e);
                check(p.steps_used() <= 20000 + 1000, std::string("a changed plugin's ") + e + " stays within its steps");
            }
        }
        std::printf("(changed plugins: 3000, metered %d, loaded %d)\n", metered, loaded);
    }
    std::printf("%s\n", fails == 0 ? "all checks passed" : "checks failed");
    return fails == 0 ? 0 : 1;
}
