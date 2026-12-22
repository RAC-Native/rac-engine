// The cooker interface (see cook.h).
#include <rac/content/cook.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <system_error>

namespace rac::content {

namespace fs = std::filesystem;

FileList files_under(const fs::path& dir) {
    FileList out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return out;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        // (lexically: the iterator's paths are dir's own followed by the file's; fs::relative went through weakly_canonical,
        // which fails on rac1's Wii U SD card - every name came out empty, so no build stamped on the PC matched there)
        out.emplace_back(it->path().lexically_relative(dir).generic_string(), it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::uint64_t files_stamp(FileList files) {
    std::uint64_t h = 1469598103934665603ull;  // (FNV-1a, 64 bits)
    auto mix = [&h](const void* p, size_t n) {
        const auto* b = static_cast<const std::uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    std::sort(files.begin(), files.end());
    std::vector<char> buf(1 << 16);
    for (const auto& [rel, path] : files) {
        mix(rel.data(), rel.size() + 1);
        std::ifstream f(path, std::ios::binary);
        std::uint64_t n = 0;
        while (f) {
            f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            const auto got = static_cast<size_t>(f.gcount());
            mix(buf.data(), got);
            n += got;
        }
#if defined(__WIIU__)
        std::uint8_t nb[8];  // (the size little-endian whatever the host's order: a build stamped on the PC checked on rac1's Wii U)
        for (int i = 0; i < 8; ++i) nb[i] = static_cast<std::uint8_t>(n >> (8 * i));
        mix(nb, sizeof nb);
#else
        mix(&n, sizeof n);
#endif
    }
    return h;
}

std::uint64_t inputs_stamp(const fs::path& mod_dir, const std::vector<std::string>& subtrees, const std::vector<std::string>& files) {
    FileList all;
    for (const std::string& sub : subtrees)
        for (auto& [rel, path] : files_under(mod_dir / sub)) all.emplace_back(sub + "/" + rel, path);
    for (const std::string& f : files) all.emplace_back(f, mod_dir / f);
    return files_stamp(std::move(all));
}

std::string stamp_text(std::uint64_t stamp) {
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(stamp));
    return b;
}

namespace {
std::string fill(std::string s, const char* key, const std::string& value) {
    // (the search goes on past what was put in: a value that holds the key, a file named "{file}", does not loop)
    const size_t k = std::char_traits<char>::length(key);
    for (size_t at = 0; (at = s.find(key, at)) != std::string::npos; at += value.size()) s.replace(at, k, value);
    return s;
}
}  // namespace

std::string build_check(const fs::path& dir, const std::optional<BuildRecord>& record, std::int64_t version, std::uint64_t inputs,
                        const std::vector<std::string>& outputs, const BuildWords& words) {
    auto say = [&](const std::string& w, const std::string& file = {}) {
        return fill(fill(fill(w, "{dir}", dir.generic_string()), "{record}", words.record), "{file}", file);
    };
    if (!record) return say(words.none);
    if (record->damaged) return say(words.damaged);
    if (words.versioned && (!record->version || *record->version != version)) return say(words.old_version);
    if (record->inputs != stamp_text(inputs)) return say(words.changed);
    for (const std::string& file : outputs) {
        std::error_code ec;
        if (!fs::is_regular_file(dir / file, ec)) return say(words.missing, file);
    }
    return "";
}

}  // namespace rac::content
