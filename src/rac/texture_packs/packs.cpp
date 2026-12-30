#include "gs.h"
#include "memory.h"
#include <cstdlib>

#include <algorithm>
#include <atomic>
#include <bit>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <miniz.h>
#define XXH_INLINE_ALL
#include <xxhash.h>

namespace rac::packs {
namespace fs = std::filesystem;
namespace {
std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}
std::string utf8(const fs::path& path) {
    auto u = path.generic_u8string();
    return {u.begin(), u.end()};
}
std::string_view owner(std::string_view serial) {
    if (serial == "scus-97199" || serial == "sces-50916" || serial == "scps-15037") return "rac1";
    if (serial == "scus-97268" || serial == "sces-51607" || serial == "scps-15056" || serial == "scka-20011") return "rac2";
    if (serial == "scus-97353" || serial == "sces-52456") return "rac3";
    if (serial == "scus-97465" || serial == "sces-53285") return "dl";
    return {};
}

template <class Visit> void children(const fs::path& root, Visit visit) {
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) visit(it->path(), lower(utf8(it->path().filename())));
}

constexpr size_t max_file = 96u << 20;
struct Archive {
    mz_zip_archive zip{};
    FILE* file = nullptr;
    explicit Archive(const fs::path& path) {
#ifdef _WIN32
        file = _wfopen(path.c_str(), L"rb");
#else
        file = std::fopen(path.c_str(), "rb");
#endif
        if (file && !mz_zip_reader_init_cfile(&zip, file, 0, MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)) {
            std::fclose(file);
            file = nullptr;
        }
    }
    ~Archive() {
        if (file) {
            mz_zip_reader_end(&zip);
            std::fclose(file);
        }
    }
};
struct Entry {
    fs::path path;
    std::shared_ptr<Archive> archive;
    unsigned index;
    size_t size;
    bool read(Bytes& bytes) const {
        if (size == 0 || size > max_file) return false;
        bytes.resize(size);
        if (archive) return mz_zip_reader_extract_to_mem(&archive->zip, index, bytes.data(), bytes.size(), 0);
        std::ifstream src(path, std::ios::binary);
        return src.read(reinterpret_cast<char*>(bytes.data()), size) && src.peek() == EOF;
    }
};
struct Indexed {
    std::vector<Entry> entries;
    Picture cached;
    bool failed = false, trimmed = false;
    size_t used = 0, size = 0;
};
struct Index {
    std::unordered_map<std::string, Indexed> keys;
    std::set<std::string> palettes;
    size_t bytes = 0, tick = 0, logs = 0;
    std::mutex mutex;

    void add(const Pack& pack) {
        std::error_code ec;
        std::vector<Entry> files;
        if (fs::is_directory(pack.source, ec)) {
            for (fs::recursive_directory_iterator it(pack.source, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
                 it.increment(ec)) {
                std::error_code e;
                if (it->is_symlink(e) || !it->is_regular_file(e)) continue;
                auto size = it->file_size(e);
                if (!e && size <= max_file) files.push_back({it->path(), {}, 0, size_t(size)});
            }
        } else {
            auto a = std::make_shared<Archive>(pack.source);
            if (!a->file) return;
            for (unsigned i = 0; i < mz_zip_reader_get_num_files(&a->zip); ++i) {
                mz_zip_archive_file_stat s{};
                if (!mz_zip_reader_file_stat(&a->zip, i, &s) || s.m_is_directory || s.m_is_encrypted || s.m_uncomp_size > max_file ||
                    s.m_comp_size > max_file)
                    continue;
                std::string name(s.m_filename);
                std::replace(name.begin(), name.end(), '\\', '/');
                if (name.starts_with('/') || name.find("../") != name.npos || name.find(':') != name.npos) continue;
                fs::path path = std::u8string(name.begin(), name.end());
                bool other = false;
                for (const auto& part : path) {
                    const auto component = lower(utf8(part));
                    if ((!owner(component).empty() && component != lower(utf8(pack.source.stem()))) || component == "dumps") other = true;
                }
                if (!other) files.push_back({path, a, i, size_t(s.m_uncomp_size)});
            }
        }
        auto extension = [](const Entry& f) { return lower(utf8(f.path.extension())); };
        std::sort(files.begin(), files.end(), [&](const Entry& a, const Entry& b) {
            return std::tuple(extension(a), a.path, a.index) < std::tuple(extension(b), b.path, b.index);
        });
        for (auto& f : files) {
            if (extension(f) != ".dds" && extension(f) != ".png") continue;
            auto key = normalize(utf8(f.path.stem()));
            if (key.empty()) continue;
            const auto first = key.find('-') + 1;
            const auto last = key.find('-', first);
            if (last != key.npos) palettes.insert(key.substr(first, last - first));
            keys[key].entries.push_back(std::move(f));
        }
    }

    Picture get(const std::string& key, bool adaptive = false) {
        auto it = keys.find(key);
        if (it == keys.end()) return {};
        std::lock_guard lock(mutex);
        auto& item = it->second;
        item.used = ++tick;
        if (adaptive && item.trimmed && item.cached) {
            bytes -= item.size;
            item.size = 0;
            item.cached.reset();
        }
        if (item.cached || item.failed) return item.cached;
        for (const auto& f : item.entries) {
            Bytes data;
            auto img = std::make_shared<Image>();
            if (!f.read(data) || !decode(data, *img)) continue;
            // Large packs contain hundreds of images per scene. Drop the largest
            // levels first. A small targeted mod may spend its budget on 4K.
            item.trimmed = !adaptive && keys.size() > 32 && std::max(img->w, img->h) > 512;
            if (item.trimmed) {
                while (std::max(img->w, img->h) > 512) {
                    img->mips.erase(img->mips.begin());
                    img->w = std::max(1u, img->w / 2);
                    img->h = std::max(1u, img->h / 2);
                }
            }
            for (const auto& m : img->mips) item.size += m.size() * 4;
            bytes += item.size;
            while (bytes > (96u << 20)) {
                Indexed* first = nullptr;
                for (auto& pair : keys) {
                    auto& x = pair.second;
                    if (x.cached && (!first || x.used < first->used)) first = &x;
                }
                if (!first) break;
                bytes -= first->size;
                first->size = 0;
                first->cached.reset();
            }
            if (std::getenv("RAC_PACK_AUDIT")) std::fprintf(stderr, "[packs] decoded %s %ux%u\n", key.c_str(), img->w, img->h);
            if (logs++ < 8) std::fprintf(stderr, "[packs] matched %s (%ux%u)\n", key.c_str(), img->w, img->h);
            return item.cached = std::move(img);
        }
        item.failed = true;
        if (logs++ < 12) std::fprintf(stderr, "[packs] cannot decode %s, keeping original\n", key.c_str());
        return {};
    }
};
std::atomic<bool> active{false};
std::unique_ptr<Index> index_data;

std::string hex(std::uint64_t n) {
    char text[16];
    auto end = std::to_chars(text, text + 16, n, 16);
    return {text, end.ptr};
}
std::string bits(unsigned v) {
    std::string s = hex(v & ~0x4000u);
    return std::string(8 - s.size(), '0') + s;
}
bool number(std::string_view s, std::uint64_t& v, int radix = 16) {
    if (s.empty() || s.size() > 16) return false;
    auto r = std::from_chars(s.data(), s.data() + s.size(), v, radix);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}
} // namespace

std::vector<Pack> discover(const fs::path& entry, std::string_view game) {
    std::vector<Pack> found;
    std::error_code ec;
    const auto top = utf8(entry.filename());
    if (top.empty() || top[0] == '.' || top[0] == '_' || top.find_first_of("\r\n") != top.npos) return {};
    auto serial = [&](const fs::path& path, std::string name) {
        const bool zip = name.ends_with(".zip");
        if (zip) name.resize(name.size() - 4);
        const auto id = owner(name);
        if (id.empty() || (!game.empty() && id != game)) return;
        auto add = [&](const fs::path& source) {
            const auto key = utf8(path.lexically_relative(entry.parent_path()));
            found.push_back({"pcsx2/" + key, "PCSX2 " + key, source});
        };
        if (zip) {
            if (fs::is_regular_file(path, ec)) add(path);
        } else
            children(path, [&](const fs::path& p, const std::string& n) {
                if (n == "replacements" && fs::is_directory(p, ec)) add(p);
            });
    };
    if (fs::is_directory(entry, ec) && fs::exists(entry / "mod.json", ec)) return {};
    serial(entry, lower(top));
    if (found.empty() && fs::is_directory(entry, ec))
        children(entry, [&](const fs::path& p, const std::string& name) {
            serial(p, name);
            if (name == "textures") children(p, serial);
        });
    return found;
}

Pack external(std::string_view choice, std::string_view game) {
    if (!choice.starts_with(external_prefix) || game.empty()) return {};
    try {
        auto path = choice.substr(external_prefix.size());
        if (path.find_first_of("\r\n") != path.npos || path.find(char(0)) != path.npos) return {};
        fs::path entry(std::u8string(path.begin(), path.end()));
        if (!entry.is_absolute()) return {};
        std::error_code ec;
        if (lower(utf8(entry.filename())) == "replacements") {
            if (!fs::is_directory(entry, ec)) return {};
            entry = entry.parent_path();
        }
        auto name = lower(utf8(entry.filename()));
        if (name.ends_with(".zip")) {
            if (!fs::is_regular_file(entry, ec)) return {};
            name.resize(name.size() - 4);
        }
        if (owner(name) != game) return {};
        for (auto& pack : discover(entry, game)) {
            if (pack.source != entry && (pack.source.parent_path() != entry || lower(utf8(pack.source.filename())) != "replacements")) continue;
            pack.id = choice;
            return std::move(pack);
        }
    } catch (const std::exception&) {
        // A missing drive or an invalid path must not prevent startup.
    }
    return {};
}

void start(const std::vector<Pack>& ordered) {
    if (ordered.empty() || enabled()) return;
    auto data = std::make_unique<Index>();
    for (const auto& p : ordered) {
        try {
            data->add(p);
        } catch (const std::exception&) {
            std::fprintf(stderr, "[packs] skipped unreadable entries\n");
        }
    }
    std::fprintf(stderr, "[packs] %zu names from %zu packs\n", data->keys.size(), ordered.size());
    if (data->keys.empty()) return;
    index_data = std::move(data);
    active.store(true, std::memory_order_release);
}
bool enabled() { return active.load(std::memory_order_acquire); }

static Picture reduce(Picture image, size_t& budget, bool adaptive) {
    if (!image) return {};
    // Scale down progressively instead of exhausting the budget on the first arrays.
    const size_t allowance = adaptive || index_data->keys.size() <= 32 ? budget : std::min(budget, std::max(size_t(24576), budget / 200));
    for (size_t l = 0; l < image->mips.size(); ++l) {
        const auto bytes = image->mips[l].size() * 6;
        if (bytes > allowance) continue;
        budget -= bytes;
        if (!l) return image;
        auto smaller = std::make_shared<Image>();
        smaller->w = std::max(1u, image->w >> l);
        smaller->h = std::max(1u, image->h >> l);
        smaller->opaque = image->opaque;
        smaller->mips.assign(image->mips.begin() + l, image->mips.end());
        return smaller;
    }
    return {};
}

Picture fit(Picture image, size_t& budget) { return reduce(std::move(image), budget, false); }

std::string normalize(std::string_view s) {
    std::string key;
    bool region = false;
    unsigned count = 0;
    while (true) {
        size_t pos = s.find('-');
        auto part = s.substr(0, pos);
        std::uint64_t v = 0;
        if (pos == s.npos) {
            if (!count || part.size() > 8 || !number(part, v)) return {};
            return key + "-" + bits(unsigned(v));
        }
        if (region || part.empty()) return {};
        if (part.front() == 'r' || part.front() == 'R') {
            if (!count) return {};
            region = true;
            part.remove_prefix(1);
            size_t sep = part.find_first_of("xX");
            std::uint64_t w = 0, h = 0;
            if (sep != part.npos) {
                if (!number(part.substr(0, sep), w, 10) || !number(part.substr(sep + 1), h, 10)) return {};
            } else {
                if (!number(part, v)) return {};
                w = std::int16_t(v >> 16) - std::int16_t(v);
                h = std::int16_t(v >> 48) - std::int16_t(v >> 32);
            }
            if (w > 65535 || h > 65535) return {};
            if (w || h) key += "-r" + std::to_string(w) + "x" + std::to_string(h);
        } else {
            if (++count > 2 || !number(part, v)) return {};
            if (!key.empty()) key += '-';
            key += hex(v);
        }
        s.remove_prefix(pos + 1);
    }
}

std::uint64_t next_id() {
    static std::atomic<std::uint64_t> id{std::uint64_t{1} << 57};
    return id.fetch_add(1, std::memory_order_relaxed);
}

static std::string palette_hash(std::span<const std::uint32_t, 256> palette) {
    std::uint32_t colors[256];
    for (unsigned i = 0; i < 256; ++i) colors[i] = palette[(i & 231) | ((i & 8) << 1) | ((i & 16) >> 1)];
    return hex(XXH3_64bits(colors, sizeof colors));
}
bool known(const Source& source) { return enabled() && index_data->palettes.contains(palette_hash(source.palette)); }

Picture crop(const Source& source, unsigned width, unsigned height, unsigned x, unsigned y, unsigned w, unsigned h) {
    if (!enabled() || !w || !h || w > width || h > height || x > width - w || y > height - h || source.rows.size() != size_t(width) * height)
        return {};
    try {
        XXH3_state_t state{};
        XXH3_64bits_reset(&state);
        for (unsigned j = 0; j < h; ++j) XXH3_64bits_update(&state, source.rows.data() + (y + j) * width + x, w);
        const auto key = hex(XXH3_64bits_digest(&state)) + "-" + palette_hash(source.palette) + "-r" + std::to_string(w) + "x" +
                         std::to_string(h) + "-" + bits(19 | std::countr_zero(width) << 6 | std::countr_zero(height) << 10);
        return index_data->get(key);
    } catch (const std::exception&) {
        return {};
    }
}

struct Keys { std::string full, base; };
static Keys identify(unsigned w, unsigned h, std::span<const std::uint32_t, 256> palette, std::span<const Bytes> levels, unsigned limit, unsigned psm) {
    if (!enabled() || !std::has_single_bit(w) || !std::has_single_bit(h) || w > 1024 || h > 1024) return {};
    try {
        const auto suffix = "-" + palette_hash(palette) + "-" + bits(psm | std::countr_zero(w) << 6 | std::countr_zero(h) << 10);
        XXH3_state_t state{};
        XXH3_64bits_reset(&state);
        std::string base, full;
        for (unsigned l = 0; l < levels.size() && l < limit && w && h; ++l, w /= 2, h /= 2) {
            const auto& src = levels[l];
            if (src.size() != w * h) break;
            if (psm == 27 || w < 16 || h < 16)
                XXH3_64bits_update(&state, src.data(), src.size());
            else {
                std::uint8_t block[256];
                for (unsigned by = 0; by < h; by += 16)
                    for (unsigned bx = 0; bx < w; bx += 16) {
                        for (unsigned y = 0; y < 16; ++y)
                            for (unsigned x = 0; x < 16; ++x) {
                                unsigned at = (y / 4) * 64 + (x & 1) * 4 + (x & 2) * 8 + ((x ^ y ^ (y << 1)) & 4) * 8 + (x / 8) * 2 +
                                              ((y >> 1) & 1) + (y & 1) * 8;
                                block[at] = src[(by + y) * w + bx + x];
                            }
                        XXH3_64bits_update(&state, block, sizeof block);
                    }
            }
            full = hex(XXH3_64bits_digest(&state)) + suffix;
            if (!l) base = full;
        }
        return {std::move(full), std::move(base)};
    } catch (const std::exception&) {
        return {};
    }
}

Picture find(unsigned w, unsigned h, std::span<const std::uint32_t, 256> palette, std::span<const Bytes> levels, unsigned limit, unsigned psm) {
    auto keys = identify(w, h, palette, levels, limit, psm);
    if (keys.full.empty()) return {};
    try {
        if (keys.full != keys.base)
            if (auto match = index_data->get(keys.full)) return match;
        return index_data->get(keys.base);
    } catch (const std::exception&) {
        return {};
    }
}

Picture sky(unsigned w, unsigned h, std::span<const std::uint32_t, 256> palette, const Bytes& rows, size_t& remaining) {
    auto keys = identify(w, h, palette, {&rows, 1}, 1, 19);
    if (keys.full.empty()) return {};
    try {
        if (remaining == SIZE_MAX) {
            auto m = memory();
            auto ram = available_ram();
            if (m.total && (!m.shared || ram)) remaining = allowance(m, ram) / 10;
        }
        if (!remaining) return {};
        if (remaining == SIZE_MAX) return index_data->get(keys.full);
        // Keep room for the rest of the sky before the full set is known.
        auto credit = remaining / 8;
        auto selected = reduce(index_data->get(keys.full, true), credit, true);
        if (selected) {
            remaining -= remaining / 8 - credit;
            std::fprintf(stderr, "[packs] sky %s %ux%u\n", keys.full.c_str(), selected->w, selected->h);
        }
        return selected;
    } catch (const std::exception&) {
        return {};
    }
}

struct Batch::State {
    struct Slot {
        Keys keys;
        size_t original, credit = 0;
    };
    const char* kind;
    int level;
    bool adaptive, ready = false;
    size_t budget, used = 0, inputs = 0, applied = 0;
    std::unordered_map<const void*, Slot> slots;
    std::set<std::string> seen;
    std::map<std::pair<unsigned, unsigned>, size_t> sizes;

    void plan() {
        if (!adaptive || ready) return;
        std::vector<Slot*> order;
        for (auto& [_, slot] : slots) order.push_back(&slot);
        // Fund one whole scale at a time. At equal relative detail, a smaller
        // upgrade costs fewer pixels. Break ties by name, never by load order.
        std::sort(order.begin(), order.end(), [](const Slot* a, const Slot* b) {
            return std::tie(a->original, a->keys.full) < std::tie(b->original, b->keys.full);
        });
        auto remaining = budget;
        for (unsigned scale = 1; scale <= 8192; scale *= 2) {
            bool advanced = false;
            for (auto* slot : order) {
                const auto want = std::min<std::uint64_t>(96u << 20, std::uint64_t(slot->original) * scale * scale);
                auto extra = want - slot->credit;
                if (!extra || extra > remaining) continue;
                slot->credit += static_cast<size_t>(extra);
                remaining -= static_cast<size_t>(extra);
                advanced = true;
            }
            if (!advanced) break;
        }
        ready = true;
    }
};

Batch::Batch(const char* kind, int level, size_t fallback, unsigned percent) {
    if (!enabled()) return;
    try {
        auto m = memory();
        auto ram = available_ram();
        state = std::make_unique<State>();
        state->kind = kind;
        state->level = level;
        state->adaptive = m.total && (!m.shared || ram);
        state->budget = state->adaptive ? allowance(m, ram) / 100 * percent : fallback;
        std::fprintf(stderr, "[packs] %s level %d: %s GPU %llu/%llu MiB free, %s, table budget %zu MiB\n", kind, level,
                     m.shared ? "shared" : "local", (unsigned long long)(m.free >> 20), (unsigned long long)(m.total >> 20),
                     state->adaptive ? "adaptive" : "legacy", state->budget >> 20);
    } catch (const std::exception&) {
        state.reset();
    }
}

void Batch::note(const void* ptr, unsigned w, unsigned h, std::span<const std::uint32_t, 256> palette, std::span<const Bytes> levels, unsigned limit) {
    ++state->inputs;
    auto keys = identify(w, h, palette, levels, limit, 19);
    if (keys.full.empty() || !(index_data->keys.contains(keys.full) || index_data->keys.contains(keys.base))) return;
    try {
        state->slots.emplace(ptr, State::Slot{std::move(keys), size_t(w) * h * 6});
    } catch (const std::exception&) {
        // Not registered means the caller keeps its original.
    }
}

Picture Batch::choose(const void* ptr) {
    auto& s = *state;
    auto it = s.slots.find(ptr);
    if (it == s.slots.end()) return {};
    try {
        s.plan();
        auto& slot = it->second;
        size_t& credit = s.adaptive ? slot.credit : s.budget;
        if (!credit) return {};
        const auto& keys = slot.keys;
        const auto* key = &keys.full;
        auto image = index_data->get(*key, s.adaptive);
        if (!image && keys.base != keys.full) {
            key = &keys.base;
            image = index_data->get(*key, s.adaptive);
        }
        if (!image) return {};
        const auto before = credit;
        auto chosen = reduce(std::move(image), credit, s.adaptive);
        if (!chosen) return {};
        s.used += before - credit;
        ++s.applied;
        if (s.seen.insert(*key).second) ++s.sizes[{chosen->w, chosen->h}];
        if (std::getenv("RAC_PACK_AUDIT")) std::fprintf(stderr, "[fit] %s %u %u\n", key->c_str(), chosen->w, chosen->h);
        return chosen;
    } catch (const std::exception&) {
        return {};
    }
}

Batch::~Batch() {
    if (!state) return;
    const auto& s = *state;
    std::fprintf(stderr, "[packs] %s level %d: %zu distinct, %zu/%zu slots, %zu KiB reserved", s.kind, s.level, s.seen.size(), s.applied,
                 s.inputs, s.used >> 10);
    for (auto [wh, count] : s.sizes) std::fprintf(stderr, " %ux%u=%zu", wh.first, wh.second, count);
    std::fprintf(stderr, "\n");
}
} // namespace rac::packs
