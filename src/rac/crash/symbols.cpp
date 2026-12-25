// The names of a program's functions from its own symbol table: the players build the games themselves, so the address alone would
// tell us nothing, and no debugger need be installed. ELF (64-bit) and PE with a COFF table (MinGW-w64, clang).
#include "internal.h"

#include <rac/platform/platform.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <system_error>

#include <cxxabi.h>

namespace rac::crash::detail {
namespace {

struct File {
    const std::byte* data = nullptr;
    std::size_t size = 0;
    ~File() {
        if (data != nullptr) platform::unmap_file(data, size);
    }
    template <typename T> bool get(std::uint64_t at, T& v) const {
        if (at > size || size - at < sizeof(T)) return false;
        std::memcpy(&v, data + at, sizeof(T));
        return true;
    }
    std::string text(std::uint64_t at, std::uint64_t end) const {
        std::string s;
        for (end = std::min<std::uint64_t>(end, size); at < end && data[at] != std::byte{0} && s.size() < 4096; ++at) s += static_cast<char>(data[at]);
        return s;
    }
};

std::string plain(const std::string& name) {
    int status = 0;
    char* d = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
    std::string s = status == 0 && d != nullptr ? d : name;
    std::free(d);
    return s;
}

// The best function so far for each offset asked: the last one that starts at or before it (and holds it, when its size is known)
struct Best {
    std::uint64_t start = 0, size = 0, name = 0;
    bool any = false;
};
void offer(std::vector<Best>& best, const std::vector<std::uint64_t>& at, std::uint64_t start, std::uint64_t size, std::uint64_t name) {
    for (std::size_t i = 0; i < at.size(); ++i)
        if (start <= at[i] && (size == 0 || at[i] - start < size) && (!best[i].any || start >= best[i].start)) best[i] = {start, size, name, true};
}

struct ElfHeader {
    unsigned char id[16];
    std::uint16_t type, machine;
    std::uint32_t version;
    std::uint64_t entry, phoff, shoff;
    std::uint32_t flags;
    std::uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct ElfSection {
    std::uint32_t name, type;
    std::uint64_t flags, addr, offset, size;
    std::uint32_t link, info;
    std::uint64_t align, entsize;
};
struct ElfSymbol {
    std::uint32_t name;
    std::uint8_t info, other;
    std::uint16_t section;
    std::uint64_t value, size;
};

void elf(const File& f, const std::vector<std::uint64_t>& at, std::vector<Symbol>& out) {
    ElfHeader h;
    if (!f.get(0, h) || h.id[4] != 2 || h.id[5] != 1 || h.shentsize != sizeof(ElfSection)) return;
    for (const std::uint32_t kind : {2u, 11u}) {  // (the whole table; a stripped program's exported names)
        for (unsigned i = 0; i < h.shnum; ++i) {
            ElfSection s, names;
            if (!f.get(h.shoff + i * sizeof s, s) || s.type != kind || s.entsize != sizeof(ElfSymbol)) continue;
            if (s.link >= h.shnum || !f.get(h.shoff + s.link * sizeof names, names)) continue;
            std::vector<Best> best(at.size());
            ElfSymbol y;
            for (std::uint64_t k = 0; k < s.size / sizeof y && f.get(s.offset + k * sizeof y, y); ++k)
                if ((y.info & 15) == 2 && y.section != 0) offer(best, at, y.value, y.size, y.name);
            for (std::size_t k = 0; k < at.size(); ++k)
                if (best[k].any && out[k].name.empty())
                    out[k] = {best[k].start, best[k].size, plain(f.text(names.offset + best[k].name, names.offset + names.size))};
        }
    }
}

void pe(const File& f, const std::vector<std::uint64_t>& at, std::vector<Symbol>& out) {
    std::uint32_t head = 0, magic = 0, table = 0, count = 0;
    std::uint16_t sections = 0, optional = 0;
    if (!f.get(0x3c, head) || !f.get(head, magic) || magic != 0x4550 || !f.get(head + 6, sections) || !f.get(head + 12, table) ||
        !f.get(head + 16, count) || !f.get(head + 20, optional) || table == 0)
        return;
    std::vector<std::uint32_t> starts(sections);
    for (unsigned i = 0; i < sections; ++i)
        if (!f.get(head + 24ull + optional + 40ull * i + 12, starts[i])) return;
    const std::uint64_t strings = table + 18ull * count;
    const auto name = [&](std::uint64_t y) {  // (8 bytes, or 0 and its place among the long ones)
        std::uint32_t zero = 0, offset = 0;
        f.get(y, zero);
        f.get(y + 4, offset);
        return zero == 0 ? f.text(strings + offset, f.size) : f.text(y, y + 8);
    };
    // (a library's local function may have left only its section's name, ".text$<function>": those first, a function's own name over them)
    const std::string section_of = ".text$";
    std::vector<Best> best(at.size());
    for (const bool functions : {false, true})
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint64_t y = table + 18ull * i;
            std::uint32_t value = 0;
            std::int16_t section = 0;
            std::uint16_t type = 0;
            std::uint8_t aux = 0;
            if (!f.get(y + 8, value) || !f.get(y + 12, section) || !f.get(y + 14, type) || !f.get(y + 17, aux)) return;
            i += aux;
            if (section <= 0 || section > sections || (type == 0x20) != functions) continue;
            if (!functions && name(y).rfind(section_of, 0) != 0) continue;
            offer(best, at, starts[static_cast<std::size_t>(section) - 1] + std::uint64_t{value}, 0, y);
        }
    for (std::size_t k = 0; k < at.size(); ++k) {
        if (!best[k].any) continue;
        std::string n = name(best[k].name);
        if (n.rfind(section_of, 0) == 0) n = n.substr(section_of.size());
        out[k] = {best[k].start, 0, plain(n)};
    }
}

}  // namespace

std::vector<Symbol> symbols(const std::filesystem::path& file, const std::vector<std::uint64_t>& offsets) {
    std::vector<Symbol> out(offsets.size());
    File f;
    std::uint32_t magic = 0;
    if (!platform::map_file(file, &f.data, &f.size) || !f.get(0, magic)) return out;
    if (magic == 0x464c457f) elf(f, offsets, out);
    else if ((magic & 0xffff) == 0x5a4d) pe(f, offsets, out);
    return out;
}

}  // namespace rac::crash::detail
