// A module's loops made countable (see wasm_meter.h): the binary format of the WebAssembly specification, section 5.
#include <rac/script/wasm_meter.h>

#include <cstddef>

namespace rac::script {
namespace {

using Bytes = std::vector<std::uint8_t>;

struct Reader {
    const Bytes& b;
    std::size_t at, end;
    bool ok = true;

    Reader(const Bytes& bytes, std::size_t from, std::size_t to) : b(bytes), at(from), end(to) {}
    std::uint8_t byte() {
        if (at >= end) {
            ok = false;
            return 0;
        }
        return b[at++];
    }
    void skip(std::uint64_t n) {
        if (n > end - at) {
            ok = false;
            at = end;
        } else at += static_cast<std::size_t>(n);
    }
    std::uint32_t u32() {
        std::uint64_t v = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const std::uint8_t c = byte();
            v |= static_cast<std::uint64_t>(c & 0x7f) << shift;
            if ((c & 0x80) == 0) {
                if (v > 0xffffffffu) ok = false;
                return static_cast<std::uint32_t>(v);
            }
        }
        ok = false;
        return 0;
    }
    void leb() {  // (a number of either sign, at most 64 bits: its value is not needed)
        for (int k = 0; k < 10; ++k)
            if ((byte() & 0x80) == 0) return;
        ok = false;
    }
    void limits() {
        if ((byte() & 1) != 0) leb();
        leb();
    }
};

void put(Bytes& out, std::uint32_t v) {
    do {
        const std::uint8_t c = v & 0x7f;
        v >>= 7;
        out.push_back(static_cast<std::uint8_t>(c | (v != 0 ? 0x80 : 0)));
    } while (v != 0);
}

void put(Bytes& out, const Bytes& in, std::size_t from, std::size_t to) {
    out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(from), in.begin() + static_cast<std::ptrdiff_t>(to));
}

// past an instruction's immediates; false: not one this knows
bool immediates(Reader& r, std::uint8_t op) {
    if (op <= 0x01 || op == 0x05 || op == 0x0b || op == 0x0f || op == 0x1a || op == 0x1b || (op >= 0x45 && op <= 0xc4) || op == 0xd1) return true;
    if ((op >= 0x02 && op <= 0x04) || op == 0x0c || op == 0x0d || op == 0x10 || op == 0x12 || (op >= 0x20 && op <= 0x26) || (op >= 0x3f && op <= 0x42) ||
        op == 0xd0 || op == 0xd2) {
        r.leb();
        return true;
    }
    if (op == 0x11 || op == 0x13 || (op >= 0x28 && op <= 0x3e)) {
        r.leb();
        r.leb();
        return true;
    }
    if (op == 0x0e || op == 0x1c) {  // (br_table's targets and its default; select's types)
        for (std::uint32_t n = r.u32(); n != 0 && r.ok; --n) r.leb();
        if (op == 0x0e) r.leb();
        return true;
    }
    if (op == 0x43 || op == 0x44) {
        r.skip(op == 0x43 ? 4 : 8);
        return true;
    }
    if (op == 0xfc) {
        const std::uint32_t sub = r.u32();
        if (sub > 17) return false;
        for (int n = sub < 8 ? 0 : sub == 8 || sub == 10 || sub == 12 || sub == 14 ? 2 : 1; n > 0; --n) r.leb();
        return true;
    }
    return false;
}

struct Section {
    std::uint8_t id;
    std::size_t from, to;  // (its contents)
};

}  // namespace

bool meter_loops(Bytes& wasm, std::string& why) {
    static const std::uint8_t head[8] = {0, 'a', 's', 'm', 1, 0, 0, 0};
    why = "not a WebAssembly module";
    if (wasm.size() < 8) return false;
    for (std::size_t k = 0; k < 8; ++k)
        if (wasm[k] != head[k]) return false;
    why = "a damaged module";

    std::vector<Section> sections;
    const Section *types = nullptr, *imports = nullptr, *functions = nullptr, *code = nullptr;
    for (Reader r(wasm, 8, wasm.size()); r.at < r.end;) {
        const std::uint8_t id = r.byte();
        const std::uint32_t n = r.u32();
        const std::size_t from = r.at;
        r.skip(n);
        if (!r.ok) return false;
        sections.push_back({id, from, r.at});
    }
    for (const Section& s : sections) {
        const Section** const one = s.id == 1 ? &types : s.id == 2 ? &imports : s.id == 3 ? &functions : s.id == 10 ? &code : nullptr;
        if (one == nullptr) continue;
        if (*one != nullptr) return false;  // (twice)
        *one = &s;
    }
    if (code == nullptr || functions == nullptr || types == nullptr) {
        why.clear();
        return true;  // (no code of its own)
    }

    std::uint32_t index = 0;  // the added function's: after the imported ones and the module's
    if (imports != nullptr) {
        Reader r(wasm, imports->from, imports->to);
        for (std::uint32_t n = r.u32(); n != 0 && r.ok; --n) {
            r.skip(r.u32());
            r.skip(r.u32());
            switch (r.byte()) {
            case 0: r.leb(); ++index; break;
            case 1: r.leb(); r.limits(); break;
            case 2: r.limits(); break;
            case 3: r.leb(); r.byte(); break;
            default: return false;
            }
        }
        if (!r.ok) return false;
    }
    Reader f(wasm, functions->from, functions->to);
    const std::uint32_t defined = f.u32();
    Reader t(wasm, types->from, types->to);
    const std::uint32_t type_count = t.u32();
    if (!f.ok || !t.ok) return false;
    index += defined;

    // the bodies, a call of the added function after each loop's head
    Bytes bodies;
    bool any = false;
    Reader r(wasm, code->from, code->to);
    if (r.u32() != defined) return false;
    for (std::uint32_t k = 0; k < defined; ++k) {
        const std::uint32_t size = r.u32();
        const std::size_t from = r.at;
        r.skip(size);
        if (!r.ok) return false;
        Reader c(wasm, from, r.at);
        for (std::uint32_t n = c.u32(); n != 0 && c.ok; --n) {
            c.leb();
            c.leb();
        }
        Bytes body;
        std::size_t done = from;
        while (c.ok && c.at < c.end) {
            const std::uint8_t op = c.byte();
            if (!immediates(c, op)) {
                why = "an instruction the interpreter does not have (" + std::to_string(op) + ")";
                return false;
            }
            if (op != 0x03 || !c.ok) continue;
            put(body, wasm, done, c.at);
            done = c.at;
            body.push_back(0x10);
            put(body, index);
            any = true;
        }
        if (!c.ok) return false;
        put(body, wasm, done, c.end);
        put(bodies, static_cast<std::uint32_t>(body.size()));
        bodies.insert(bodies.end(), body.begin(), body.end());
    }
    why.clear();
    if (!any) return true;

    Bytes out(wasm.begin(), wasm.begin() + 8);
    for (const Section& s : sections) {
        Bytes now;
        if (&s == types) {  // (one more type, () -> (): a second one like it does no harm)
            put(now, type_count + 1);
            put(now, wasm, t.at, t.end);
            now.insert(now.end(), {0x60, 0, 0});
        } else if (&s == functions) {
            put(now, defined + 1);
            put(now, wasm, f.at, f.end);
            put(now, type_count);
        } else if (&s == code) {
            put(now, defined + 1);
            now.insert(now.end(), bodies.begin(), bodies.end());
            now.insert(now.end(), {2, 0, 0x0b});
        } else put(now, wasm, s.from, s.to);
        out.push_back(s.id);
        put(out, static_cast<std::uint32_t>(now.size()));
        out.insert(out.end(), now.begin(), now.end());
    }
    wasm = std::move(out);
    return true;
}

}  // namespace rac::script
