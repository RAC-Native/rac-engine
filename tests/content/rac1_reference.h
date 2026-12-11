// tests/content: rac1-native-game's own lookups, as reference. The bodies of files_under, disc_index, mods_disc_file and
// mods_files are copied from runtime/kernel/mods.cpp at native/1.0 39677a71 (lines 75-103, 355-399), with two changes only:
// ModInfo is cut to the fields they read, and std::printf / std::fprintf(stderr, ...) write into a list of lines (the same
// format strings) instead of the terminal. The mods' list stands in for mods_active() / g_mods. files_stamp,
// mods_level_inputs_stamp and mods_plugin_inputs_stamp (lines 404-438) as they are.
#pragma once

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace rac1ref {

struct ModInfo {
    std::string folder;
    std::filesystem::path dir;
    int priority = 0;
    bool active = true;
};

struct Line {
    bool err;
    std::string text;
};
inline std::vector<Line> g_lines;
inline std::vector<ModInfo> g_mods;  // in load order
inline std::mutex g_lock;

inline void put(bool err, const char* fmt, ...) {
    char b[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    std::string s(b);
    if (!s.empty() && s.back() == '\n') s.pop_back();
    g_lines.push_back({err, s});
}
#define REF_PRINTF(...) put(false, __VA_ARGS__)
#define REF_EPRINTF(...) put(true, __VA_ARGS__)

inline bool mods_on() { return !g_mods.empty(); }
inline std::vector<const ModInfo*> mods_active() {
    std::vector<const ModInfo*> out;
    for (const ModInfo& m : g_mods)
        if (m.active) out.push_back(&m);
    return out;
}

inline std::vector<std::pair<std::string, std::filesystem::path>> files_under(const std::filesystem::path& dir) {
    std::vector<std::pair<std::string, std::filesystem::path>> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return out;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        out.emplace_back(std::filesystem::relative(it->path(), dir, ec).generic_string(), it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

struct DiscEntry {
    std::vector<std::pair<const ModInfo*, std::filesystem::path>> by_order;  // the load order: the first wins
};
inline std::map<std::string, DiscEntry>* g_disc = nullptr;

inline std::map<std::string, DiscEntry>& disc_index() {
    if (g_disc != nullptr) return *g_disc;
    g_disc = new std::map<std::string, DiscEntry>();
    for (const ModInfo& m : g_mods) {
        if (!m.active) continue;
        for (auto& [rel, path] : files_under(m.dir / "disc")) (*g_disc)[rel].by_order.emplace_back(&m, path);
    }
    return *g_disc;
}

inline std::filesystem::path mods_disc_file(const std::string& rel, uint64_t size) {
    std::scoped_lock lock(g_lock);
    if (!mods_on()) return {};
    const auto& index = disc_index();
    const auto it = index.find(rel);
    if (it == index.end()) return {};
    std::filesystem::path chosen;
    const ModInfo* winner = nullptr;
    for (const auto& [m, path] : it->second.by_order) {
        std::error_code ec;
        const uint64_t have = std::filesystem::file_size(path, ec);
        if (ec || have != size) {
            REF_EPRINTF("[mods] %s: %s's file is %llu bytes, the disc's %llu: not used (a mod's disc file keeps the original's size)\n",
                        rel.c_str(), m->folder.c_str(), static_cast<unsigned long long>(ec ? 0 : have), static_cast<unsigned long long>(size));
            continue;
        }
        if (winner == nullptr) {
            winner = m;
            chosen = path;
        } else {
            REF_EPRINTF("[mods] conflict: %s from %s (priority %d) over %s (priority %d)\n", rel.c_str(), winner->folder.c_str(), winner->priority,
                        m->folder.c_str(), m->priority);
        }
    }
    if (winner != nullptr) REF_PRINTF("[mods] disc file %s from %s\n", rel.c_str(), winner->folder.c_str());
    return chosen;
}

inline std::vector<std::pair<std::string, std::filesystem::path>> mods_files(const char* sub) {
    std::vector<std::pair<std::string, std::filesystem::path>> out;
    std::map<std::string, const ModInfo*> winner;
    for (const ModInfo* m : mods_active())
        for (auto& [rel, path] : files_under(m->dir / sub)) {
            const auto [it, fresh] = winner.emplace(rel, m);
            if (!fresh) {
                REF_EPRINTF("[mods] conflict: %s/%s from %s (priority %d) over %s (priority %d)\n", sub, rel.c_str(), it->second->folder.c_str(),
                            it->second->priority, m->folder.c_str(), m->priority);
                continue;
            }
            out.emplace_back(rel, path);
        }
    return out;
}

inline uint64_t files_stamp(std::vector<std::pair<std::string, std::filesystem::path>> files) {
    uint64_t h = 1469598103934665603ull;  // (FNV-1a, 64 bits)
    auto mix = [&h](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    std::sort(files.begin(), files.end());
    std::vector<char> buf(1 << 16);
    for (const auto& [rel, path] : files) {
        mix(rel.data(), rel.size() + 1);
        std::ifstream f(path, std::ios::binary);
        uint64_t n = 0;
        while (f) {
            f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            const auto got = static_cast<size_t>(f.gcount());
            mix(buf.data(), got);
            n += got;
        }
        mix(&n, sizeof n);
    }
    return h;
}

inline uint64_t mods_level_inputs_stamp(const std::filesystem::path& mod_dir) {
    std::vector<std::pair<std::string, std::filesystem::path>> files = files_under(mod_dir / "level");
    for (auto& f : files) f.first = "level/" + f.first;
    files.emplace_back("mod.json", mod_dir / "mod.json");
    return files_stamp(std::move(files));
}

inline uint64_t mods_plugin_inputs_stamp(const std::filesystem::path& mod_dir) {
    std::vector<std::pair<std::string, std::filesystem::path>> files = files_under(mod_dir / "plugin");
    for (auto& f : files) f.first = "plugin/" + f.first;
    return files_stamp(std::move(files));
}

}  // namespace rac1ref
