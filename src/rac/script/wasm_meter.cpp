// The step counter put into a mod's WebAssembly (see wasm_meter.h): a reader of the binary format that checks every length,
// the counter's global and export appended, every function body rewritten with its checks.
#include <rac/script/wasm_meter.h>

#include <cstddef>
#include <cstring>

namespace rac::script {

namespace {

constexpr std::uint32_t kMaxLocals = 50000;   // (in one function: more is a hostile module, not a mod)
constexpr std::size_t kMaxDepth = 10000;      // (blocks inside blocks)
constexpr std::uint32_t kMaxCount = 1u << 20; // (a section's entries: functions, globals, exports, imports)

// A reader of one span of the module: every read checked against its end; the first failure sticks.
struct Reader {
    Reader(const std::uint8_t* bytes, std::size_t size, std::size_t at = 0) : p(bytes), n(size), i(at) {}
    const std::uint8_t* p = nullptr;
    std::size_t n = 0, i = 0;
    bool ok = true;
    std::string why;

    bool fail(const char* w) {
        if (ok) why = w;
        ok = false;
        return false;
    }
    bool more() const { return ok && i < n; }
    std::uint8_t u8() {
        if (!ok || i >= n) {
            fail("the module ends inside an entry");
            return 0;
        }
        return p[i++];
    }
    // an unsigned LEB128 of at most `bits` bits
    std::uint64_t uleb(int bits) {
        std::uint64_t v = 0;
        for (int shift = 0;; shift += 7) {
            if (shift >= bits) {
                fail("a number longer than its type");
                return 0;
            }
            const std::uint8_t b = u8();
            if (!ok) return 0;
            const std::uint64_t part = b & 0x7f;
            if (bits - shift < 7 && (part >> (bits - shift)) != 0) {
                fail("a number past its type's range");
                return 0;
            }
            v |= part << shift;
            if ((b & 0x80) == 0) return v;
        }
    }
    std::uint32_t u32() { return static_cast<std::uint32_t>(uleb(32)); }
    // a signed LEB128 of at most `bits` bits (its value is not needed, only its length checked)
    std::int64_t sleb(int bits) {
        std::int64_t v = 0;
        int shift = 0;
        std::uint8_t b = 0;
        do {
            if (shift >= bits) {
                fail("a number longer than its type");
                return 0;
            }
            b = u8();
            if (!ok) return 0;
            if (shift < 64) v |= static_cast<std::int64_t>(static_cast<std::uint64_t>(b & 0x7f) << shift);
            shift += 7;
        } while (b & 0x80);
        if (shift < 64 && (b & 0x40)) v |= static_cast<std::int64_t>(~std::uint64_t{0} << shift);
        return v;
    }
    void skip(std::size_t k) {
        if (!ok || k > n - i) {
            fail("a length past the module's end");
            return;
        }
        i += k;
    }
    std::string name() {
        const std::uint32_t len = u32();
        if (!ok || len > n - i) {
            fail("a name past the module's end");
            return {};
        }
        std::string s(reinterpret_cast<const char*>(p + i), len);
        i += len;
        return s;
    }
    std::uint32_t count() {
        const std::uint32_t c = u32();
        if (ok && (c > kMaxCount || c > n - i)) fail("a count larger than its section");  // (each entry takes a byte at least)
        return c;
    }
};

void put_u32(std::vector<std::uint8_t>& o, std::uint32_t v) {
    do {
        std::uint8_t b = v & 0x7f;
        v >>= 7;
        if (v != 0) b |= 0x80;
        o.push_back(b);
    } while (v != 0);
}

void put_s64(std::vector<std::uint8_t>& o, std::int64_t v) {
    for (;;) {
        const std::uint8_t b = static_cast<std::uint8_t>(v & 0x7f);
        v >>= 7;  // (arithmetic: C++20)
        if ((v == 0 && !(b & 0x40)) || (v == -1 && (b & 0x40))) {
            o.push_back(b);
            return;
        }
        o.push_back(b | 0x80);
    }
}

bool valtype(std::uint8_t t) { return t == 0x7f || t == 0x7e || t == 0x7d || t == 0x7c || t == 0x70 || t == 0x6f; }

// a block's type: empty, one value type, or a type's index (s33, not negative)
void blocktype(Reader& r) {
    if (!r.ok || r.i >= r.n) {
        r.fail("the module ends inside an entry");
        return;
    }
    const std::uint8_t b = r.p[r.i];
    if (b == 0x40 || valtype(b)) {
        ++r.i;
        return;
    }
    if (r.sleb(33) < 0) r.fail("a block type the host does not know");
}

void limits(Reader& r) {
    const std::uint8_t flags = r.u8();
    if (flags > 3) {
        r.fail("limits the host does not know (64-bit memory)");
        return;
    }
    r.u32();
    if (flags & 1) r.u32();
}

// One instruction's immediates, its opcode `op` read. `globals`: the module's own globals (imported and defined): a global.get
// or global.set past them names the counter, refused. False: refused (r.why says why).
bool immediates(Reader& r, std::uint8_t op, std::uint32_t globals) {
    switch (op) {
        case 0x00: case 0x01: case 0x05: case 0x0b: case 0x0f: case 0x1a: case 0x1b: case 0xd1:
            return r.ok;
        case 0x02: case 0x03: case 0x04:
            blocktype(r);
            return r.ok;
        case 0x0c: case 0x0d: case 0x10: case 0x12: case 0x20: case 0x21: case 0x22: case 0x25: case 0x26: case 0xd2:
            r.u32();
            return r.ok;
        case 0x23: case 0x24:
            if (r.u32() >= globals && r.ok) return r.fail("code that names a global past the module's own (the host's counter)");
            return r.ok;
        case 0x0e: {
            const std::uint32_t c = r.count();
            for (std::uint32_t k = 0; k <= c && r.ok; ++k) r.u32();
            return r.ok;
        }
        case 0x11: case 0x13:
            r.u32();
            r.u32();
            return r.ok;
        case 0x1c: {
            const std::uint32_t c = r.count();
            for (std::uint32_t k = 0; k < c && r.ok; ++k)
                if (!valtype(r.u8()) && r.ok) return r.fail("a value type the host does not know");
            return r.ok;
        }
        case 0x3f: case 0x40: case 0xd0:
            r.u8();
            return r.ok;
        case 0x41: r.sleb(32); return r.ok;
        case 0x42: r.sleb(64); return r.ok;
        case 0x43: r.skip(4); return r.ok;
        case 0x44: r.skip(8); return r.ok;
        case 0xfc: {
            const std::uint32_t sub = r.u32();
            if (!r.ok) return false;
            switch (sub) {
                case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: return true;
                case 8: r.u32(); r.u8(); return r.ok;
                case 9: case 13: case 15: case 16: case 17: r.u32(); return r.ok;
                case 10: r.u8(); r.u8(); return r.ok;
                case 11: r.u8(); return r.ok;
                case 12: case 14: r.u32(); r.u32(); return r.ok;
                default: return r.fail("an instruction the host does not know (0xfc)");
            }
        }
        default:
            if (op >= 0x28 && op <= 0x3e) {  // loads and stores: the alignment and the offset
                r.u32();
                r.u32();
                return r.ok;
            }
            if (op >= 0x45 && op <= 0xc4) return true;  // the numeric instructions (sign extension included)
            return r.fail("an instruction the host does not know (SIMD, threads, exceptions, GC)");
    }
}

// a constant expression (a global's first value) up to its end
bool const_expr(Reader& r, std::uint32_t globals) {
    for (int k = 0; k < 64; ++k) {
        const std::uint8_t op = r.u8();
        if (!r.ok) return false;
        if (op == 0x0b) return true;
        if (op == 0x02 || op == 0x03 || op == 0x04) return r.fail("a block in a constant expression");
        if (!immediates(r, op, globals)) return false;
    }
    return r.fail("a constant expression too long");
}

// the check: the piece's cost taken from the counter, a trap when it drops below zero
void put_check(std::vector<std::uint8_t>& o, std::uint32_t g, std::int64_t cost) {
    o.push_back(0x23);  // global.get g
    put_u32(o, g);
    o.push_back(0x42);  // i64.const cost
    put_s64(o, cost);
    o.push_back(0x7d);  // i64.sub
    o.push_back(0x24);  // global.set g
    put_u32(o, g);
    o.push_back(0x23);  // global.get g
    put_u32(o, g);
    o.push_back(0x42);  // i64.const 0
    o.push_back(0x00);
    o.push_back(0x53);  // i64.lt_s
    o.push_back(0x04);  // if (empty)
    o.push_back(0x40);
    o.push_back(0x00);  // unreachable
    o.push_back(0x0b);  // end
}

// One function body (its bytes without the size) with its checks, into `o`
bool meter_body(Reader& r, std::uint32_t globals, std::uint32_t g, std::vector<std::uint8_t>& o, std::uint32_t* checks) {
    const std::size_t start = r.i;
    const std::uint32_t groups = r.count();
    std::uint64_t locals = 0;
    for (std::uint32_t k = 0; k < groups && r.ok; ++k) {
        locals += r.u32();
        if (!valtype(r.u8()) && r.ok) return r.fail("a local of a type the host does not know");
        if (locals > kMaxLocals) return r.fail("a function with too many locals");
    }
    if (!r.ok) return false;
    const std::size_t code = r.i;
    struct Ins {
        std::size_t begin, end;
        int loop_seg;  // (a loop: its piece; else -1)
    };
    std::vector<Ins> ins;
    std::vector<std::int64_t> cost{0};  // per piece: 0 the function's, then one per loop
    std::vector<int> stack{0};          // the open blocks' pieces (the function's own block first)
    while (!stack.empty()) {
        const std::size_t b = r.i;
        if (r.i >= r.n) return r.fail("a function without its end");
        const std::uint8_t op = r.u8();
        ++cost[static_cast<std::size_t>(stack.back())];
        int loop_seg = -1;
        if (!immediates(r, op, globals)) return false;
        if (op == 0x02 || op == 0x03 || op == 0x04) {
            if (stack.size() >= kMaxDepth) return r.fail("blocks nested too deep");
            if (op == 0x03) {
                loop_seg = static_cast<int>(cost.size());
                cost.push_back(0);
                stack.push_back(loop_seg);
            } else {
                stack.push_back(stack.back());
            }
        } else if (op == 0x0b) {
            stack.pop_back();
        }
        ins.push_back({b, r.i, loop_seg});
    }
    if (r.i != r.n) return r.fail("a function body longer than its code");
    o.insert(o.end(), r.p + start, r.p + code);
    put_check(o, g, cost[0]);
    ++*checks;
    for (const Ins& x : ins) {
        o.insert(o.end(), r.p + x.begin, r.p + x.end);
        if (x.loop_seg >= 0) {
            put_check(o, g, cost[static_cast<std::size_t>(x.loop_seg)]);
            ++*checks;
        }
    }
    return true;
}

// where a section stands in the module's order (custom sections apart)
int rank(std::uint8_t id) {
    static const std::uint8_t order[] = {1, 2, 3, 4, 5, 13, 6, 7, 8, 9, 12, 10, 11};
    for (int k = 0; k < static_cast<int>(sizeof order); ++k)
        if (order[k] == id) return k;
    return -1;
}

struct Section {
    std::uint8_t id;
    std::vector<std::uint8_t> payload;
};

}  // namespace

bool meter_module(const std::vector<std::uint8_t>& in, std::int64_t initial, Metered* out, std::string* error) {
    auto refuse = [&](const std::string& why) {
        if (error != nullptr) *error = "the step counter: " + why;
        return false;
    };
    static const std::uint8_t kHead[8] = {0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00};
    if (in.size() < 8 || std::memcmp(in.data(), kHead, 8) != 0) return refuse("not a WebAssembly module (version 1)");

    // the sections, in their order
    std::vector<Section> secs;
    Reader top{in.data(), in.size(), 8};
    int last_rank = -1;
    while (top.more()) {
        const std::uint8_t id = top.u8();
        const std::uint32_t size = top.u32();
        if (!top.ok) return refuse(top.why);
        if (size > top.n - top.i) return refuse("a section past the module's end");
        if (id != 0) {
            const int rk = rank(id);
            if (rk < 0) return refuse("a section the host does not know");
            if (rk <= last_rank) return refuse("sections out of order, or one twice");
            last_rank = rk;
        }
        secs.push_back({id, std::vector<std::uint8_t>(in.begin() + static_cast<std::ptrdiff_t>(top.i), in.begin() + static_cast<std::ptrdiff_t>(top.i + size))});
        top.i += size;
    }
    if (!top.ok) return refuse(top.why);

    auto find = [&](std::uint8_t id) -> Section* {
        for (Section& s : secs)
            if (s.id == id) return &s;
        return nullptr;
    };
    auto reader = [](const Section& s) { return Reader{s.payload.data(), s.payload.size(), 0}; };

    // the imported globals
    std::uint32_t globals = 0;
    if (const Section* s = find(2)) {
        Reader r = reader(*s);
        const std::uint32_t c = r.count();
        for (std::uint32_t k = 0; k < c && r.ok; ++k) {
            r.name();
            r.name();
            switch (r.u8()) {
                case 0x00: r.u32(); break;
                case 0x01:
                    if (!valtype(r.u8()) && r.ok) r.fail("a table of a type the host does not know");
                    limits(r);
                    break;
                case 0x02: limits(r); break;
                case 0x03:
                    if (!valtype(r.u8()) && r.ok) r.fail("a global of a type the host does not know");
                    if (r.u8() > 1 && r.ok) r.fail("a global neither constant nor mutable");
                    ++globals;
                    break;
                default: r.fail("an import of a kind the host does not know"); break;
            }
        }
        if (!r.ok || r.i != r.n) return refuse(r.ok ? "an import section longer than its entries" : r.why);
    }
    // the module's own globals: their first values may read the imported ones (and the earlier ones), never the counter
    std::uint32_t defined = 0;
    std::vector<std::uint8_t> global_entries;
    if (const Section* s = find(6)) {
        Reader r = reader(*s);
        defined = r.count();
        const std::size_t first = r.i;
        for (std::uint32_t k = 0; k < defined && r.ok; ++k) {
            if (!valtype(r.u8()) && r.ok) r.fail("a global of a type the host does not know");
            if (r.u8() > 1 && r.ok) r.fail("a global neither constant nor mutable");
            const_expr(r, globals + defined);
        }
        if (!r.ok || r.i != r.n) return refuse(r.ok ? "a global section longer than its entries" : r.why);
        global_entries.assign(s->payload.begin() + static_cast<std::ptrdiff_t>(first), s->payload.end());
    }
    const std::uint32_t all = globals + defined;
    if (all >= kMaxCount) return refuse("too many globals");
    const std::uint32_t g = all;  // the counter: the last global

    // the exports: none named like the counter, none of a global past the module's own
    std::uint32_t exports = 0;
    std::vector<std::uint8_t> export_entries;
    if (const Section* s = find(7)) {
        Reader r = reader(*s);
        exports = r.count();
        const std::size_t first = r.i;
        for (std::uint32_t k = 0; k < exports && r.ok; ++k) {
            if (r.name() == kFuelExport && r.ok) r.fail("an export named like the host's counter");
            const std::uint8_t kind = r.u8();
            const std::uint32_t idx = r.u32();
            if (kind > 3 && r.ok) r.fail("an export of a kind the host does not know");
            if (kind == 3 && idx >= all && r.ok) r.fail("an export of a global past the module's own");
        }
        if (!r.ok || r.i != r.n) return refuse(r.ok ? "an export section longer than its entries" : r.why);
        export_entries.assign(s->payload.begin() + static_cast<std::ptrdiff_t>(first), s->payload.end());
    }

    // the function bodies
    Metered m;
    m.fuel_global = g;
    if (Section* s = find(10)) {
        Reader r = reader(*s);
        const std::uint32_t c = r.count();
        std::vector<std::uint8_t> code;
        put_u32(code, c);
        for (std::uint32_t k = 0; k < c && r.ok; ++k) {
            const std::uint32_t size = r.u32();
            if (!r.ok || size > r.n - r.i) return refuse("a function body past its section");
            Reader body{r.p + r.i, size, 0};
            std::vector<std::uint8_t> o;
            if (!meter_body(body, all, g, o, &m.checks)) return refuse("function " + std::to_string(k) + ": " + body.why);
            if (o.size() > 0xffffffffu) return refuse("a function too long");
            put_u32(code, static_cast<std::uint32_t>(o.size()));
            code.insert(code.end(), o.begin(), o.end());
            r.i += size;
        }
        if (!r.ok || r.i != r.n) return refuse(r.ok ? "a code section longer than its bodies" : r.why);
        s->payload = std::move(code);
    }

    // the counter's global: mutable i64, `initial` first
    std::vector<std::uint8_t> gl;
    put_u32(gl, defined + 1);
    gl.insert(gl.end(), global_entries.begin(), global_entries.end());
    gl.push_back(0x7e);
    gl.push_back(0x01);
    gl.push_back(0x42);
    put_s64(gl, initial);
    gl.push_back(0x0b);
    // its export
    std::vector<std::uint8_t> ex;
    put_u32(ex, exports + 1);
    ex.insert(ex.end(), export_entries.begin(), export_entries.end());
    const std::size_t nlen = std::strlen(kFuelExport);
    put_u32(ex, static_cast<std::uint32_t>(nlen));
    ex.insert(ex.end(), kFuelExport, kFuelExport + nlen);
    ex.push_back(0x03);
    put_u32(ex, g);
    // put both in their places (a section of its own where the module had none)
    auto place = [&](std::uint8_t id, std::vector<std::uint8_t> payload) {
        if (Section* s = find(id)) {
            s->payload = std::move(payload);
            return;
        }
        std::size_t at = secs.size();
        for (std::size_t k = 0; k < secs.size(); ++k)
            if (secs[k].id != 0 && rank(secs[k].id) > rank(id)) {
                at = k;
                break;
            }
        secs.insert(secs.begin() + static_cast<std::ptrdiff_t>(at), Section{id, std::move(payload)});
    };
    place(6, std::move(gl));
    place(7, std::move(ex));

    m.wasm.assign(kHead, kHead + 8);
    for (const Section& s : secs) {
        if (s.payload.size() > 0xffffffffu) return refuse("a section too long");
        m.wasm.push_back(s.id);
        put_u32(m.wasm, static_cast<std::uint32_t>(s.payload.size()));
        m.wasm.insert(m.wasm.end(), s.payload.begin(), s.payload.end());
    }
    *out = std::move(m);
    return true;
}

}  // namespace rac::script
