#pragma once
// rac/io/iso9660.h — the player's disc image: its ISO 9660 file system (ECMA-119), the file table and SYSTEM.CNF.
// One reader for the four games: rac1's setup (src/setup/iso_extract.cpp: the root's files, SYSTEM.CNF's boot file and version),
// rac2's (src/formats/iso9660.cpp: the whole tree, then reads by sector) and Deadlocked's (runtime/kernel/disc.cpp: SYSTEM.CNF's
// boot file) did the same, each in its own way.
//
//   IsoImage iso; iso.open(path) or iso.open(span);  iso.find("G/LEVEL1.WAD"); iso.read_file(...); iso.boot_file(); iso.version()
//
// Names are as on the disc, upper case, '/' between the directories, without the ";1" version. Directories are not files.
// A damaged table is refused (error() says where); nothing is read past the image's end.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "../platform/platform.h"

namespace rac::io {

inline constexpr std::uint32_t kIsoSector = 2048;

struct IsoFile {
    std::uint32_t lba = 0;   // first sector
    std::uint32_t size = 0;  // bytes
    std::uint64_t offset() const { return static_cast<std::uint64_t>(lba) * kIsoSector; }
};

class IsoImage {
public:
    IsoImage() = default;
    IsoImage(const IsoImage&) = delete;
    IsoImage& operator=(const IsoImage&) = delete;
    ~IsoImage() { close(); }

    // A file, read with positional reads (any thread may read once it is open)
    bool open(const std::filesystem::path& path) {
        close();
        file_ = platform::open_file(path, "rb");
        if (file_ == nullptr) return fail("cannot open " + path.string());
        std::error_code ec;
        size_ = std::filesystem::file_size(path, ec);
        if (ec) return fail("cannot read the size of " + path.string());
        return load();
    }
    // Bytes already in memory (a MappedFile's): kept by reference, they must outlive this
    bool open(std::span<const std::byte> image) {
        close();
        mem_ = image;
        size_ = image.size();
        return load();
    }
    void close() {
        if (file_ != nullptr) std::fclose(file_);
        file_ = nullptr;
        mem_ = {};
        size_ = 0;
        files_.clear();
        dirs_.clear();
        root_.clear();
        cnf_.clear();
        error_.clear();
    }

    const std::string& error() const { return error_; }
    std::uint64_t image_size() const { return size_; }
    const std::map<std::string, IsoFile>& files() const { return files_; }
    // The root directory's entries in the disc's order, directories too (rac1's setup lists them)
    const std::vector<std::string>& root_names() const { return root_; }
    // The directories, empty ones too ("G", "G/SUB"); find() answers for files alone
    const std::set<std::string>& directories() const { return dirs_; }
    // By name; upper or lower case, '/' or '\' between directories, with or without ";1"
    const IsoFile* find(std::string_view name) const {
        const auto it = files_.find(normal(name));
        return it == files_.end() ? nullptr : &it->second;
    }

    // `bytes` from `offset` (short at the image's end; false on a failed read)
    bool read_at(std::uint64_t offset, std::uint64_t bytes, std::vector<std::uint8_t>& out) const {
        out.clear();
        if (offset >= size_) return true;
        bytes = std::min<std::uint64_t>(bytes, size_ - offset);
        out.resize(static_cast<std::size_t>(bytes));
        if (!mem_.empty()) {
            std::memcpy(out.data(), mem_.data() + offset, out.size());
            return true;
        }
        std::size_t got = 0;
        while (got < out.size()) {
            const std::int64_t r = platform::read_at(file_, offset + got, out.data() + got, out.size() - got);
            if (r <= 0) return false;
            got += static_cast<std::size_t>(r);
        }
        return true;
    }
    bool read(std::uint32_t lba, std::uint64_t bytes, std::vector<std::uint8_t>& out) const {
        return read_at(static_cast<std::uint64_t>(lba) * kIsoSector, bytes, out);
    }
    // The whole file: false when it is not there or the image ends inside it
    bool read_file(std::string_view name, std::vector<std::uint8_t>& out) const {
        const IsoFile* f = find(name);
        return f != nullptr && read(f->lba, f->size, out) && out.size() == f->size;
    }

    // SYSTEM.CNF's "BOOT2 = cdrom0:\SCUS_971.99;1" -> "SCUS_971.99", and its "VER = 1.00" -> "1.00" ("" when not there)
    std::string boot_file() const {
        std::string v = cnf_value("BOOT2");
        if (const auto at = v.find_last_of("\\:/"); at != std::string::npos) v.erase(0, at + 1);
        if (const auto semi = v.find(';'); semi != std::string::npos) v.resize(semi);
        return v;
    }
    std::string version() const { return cnf_value("VER"); }
    const std::string& system_cnf() const { return cnf_; }

    static std::string normal(std::string_view name) {
        std::string n(name);
        for (char& c : n) c = c == '\\' ? '/' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        while (!n.empty() && n.front() == '/') n.erase(0, 1);
        if (const auto semi = n.find(';'); semi != std::string::npos) n.resize(semi);
        return n;
    }

private:
    static std::uint32_t le32(const std::uint8_t* p) {
        return p[0] | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
    }
    bool fail(std::string why) {
        error_ = std::move(why);
        return false;
    }
    bool load() {
        std::vector<std::uint8_t> pvd;
        if (!read(16, kIsoSector, pvd) || pvd.size() < kIsoSector || pvd[0] != 1 || std::memcmp(&pvd[1], "CD001", 5) != 0)
            return fail("not an ISO 9660 image");
        const std::uint8_t* root = &pvd[156];
        if (!walk(le32(root + 2), le32(root + 10), "", 0)) return false;
        if (const IsoFile* f = find("SYSTEM.CNF"); f != nullptr && f->size <= 4096) {
            std::vector<std::uint8_t> b;
            if (read(f->lba, f->size, b)) cnf_.assign(b.begin(), b.end());
        }
        return true;
    }
    bool walk(std::uint32_t lba, std::uint32_t size, const std::string& prefix, int depth) {
        if (depth > 8) return fail("directories nested past 8 under " + prefix);
        if (static_cast<std::uint64_t>(lba) * kIsoSector + size > size_) return fail("directory " + prefix + " past the image's end");
        std::vector<std::uint8_t> d;
        if (!read(lba, size, d)) return fail("cannot read directory " + prefix);
        std::size_t off = 0;
        while (off < d.size()) {
            const std::uint8_t n = d[off];
            if (n == 0) {  // (records do not cross sectors: the rest of this one is padding)
                off = (off / kIsoSector + 1) * kIsoSector;
                continue;
            }
            if (off + n > d.size() || n < 34) return fail("damaged record in directory " + prefix);
            const std::uint8_t* r = &d[off];
            off += n;
            const std::uint8_t name_len = r[32];
            if (33u + name_len > n) return fail("damaged name in directory " + prefix);
            if (name_len == 1 && (r[33] == 0 || r[33] == 1)) continue;  // . and ..
            std::string name(reinterpret_cast<const char*>(r + 33), name_len);
            if (const auto semi = name.find(';'); semi != std::string::npos) name.resize(semi);
            if (depth == 0) root_.push_back(name);
            if ((r[25] & 2) != 0) {
                dirs_.insert(normal(prefix + name));
                if (!walk(le32(r + 2), le32(r + 10), prefix + name + "/", depth + 1)) return false;
            } else {
                files_[normal(prefix + name)] = IsoFile{le32(r + 2), le32(r + 10)};
            }
        }
        return true;
    }
    std::string cnf_value(std::string_view key) const {
        std::size_t at = 0;
        while ((at = cnf_.find(key, at)) != std::string::npos) {
            const bool starts = at == 0 || cnf_[at - 1] == '\n' || cnf_[at - 1] == '\r';
            std::size_t b = at + key.size();
            while (b < cnf_.size() && cnf_[b] == ' ') ++b;
            if (!starts || b >= cnf_.size() || cnf_[b] != '=') {
                at += key.size();
                continue;
            }
            ++b;
            while (b < cnf_.size() && cnf_[b] == ' ') ++b;
            std::size_t e = b;
            while (e < cnf_.size() && cnf_[e] != '\r' && cnf_[e] != '\n') ++e;
            while (e > b && cnf_[e - 1] == ' ') --e;
            return cnf_.substr(b, e - b);
        }
        return "";
    }

    std::FILE* file_ = nullptr;
    std::span<const std::byte> mem_;
    std::uint64_t size_ = 0;
    std::map<std::string, IsoFile> files_;
    std::set<std::string> dirs_;
    std::vector<std::string> root_;
    std::string cnf_;
    std::string error_;
};

}  // namespace rac::io
