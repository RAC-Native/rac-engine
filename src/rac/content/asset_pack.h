#pragma once
// rac/content/asset_pack.h: what a setup makes from the player's disc, in one file that holds every piece of it once. The games' levels
// repeat their models and textures (one of RAC3's models is in 51 of them, the same but for the level's number): in a folder a file each, they
// are there as many times.
//
// A file put in is cut where its content says (a rolling hash), so the same run of bytes is cut the same way wherever it is, and a
// piece already there is not written again. No format is known here: a game's files come back byte for byte.
//
//   a setup      pack_folder(dir, file): the folder's files by their relative names; checked by reading them all back
//   the game     AssetPack pack; pack.open(file); pack.read("moby/level3/112.mrpm", bytes)
//
// The file (little endian): "RACPACK1", the counts and where the tables are (64 bytes), the pieces one after another, then the tables: by
// file its name, its size, its content's hash and its pieces (files sorted by name); by piece where it starts.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rac::content {

// What bytes are, not where they are from: two with the same id are taken to be the same (128 bits)
struct ContentId {
    std::uint64_t a = 0, b = 0;
    bool operator==(const ContentId&) const = default;
};
ContentId content_id(const std::uint8_t* data, std::size_t size);

class AssetPackWriter {
public:
    ~AssetPackWriter();
    // Written beside `file`, which is replaced by finish() alone
    bool open(const std::filesystem::path& file, std::string& error);
    bool add(const std::string& name, const std::uint8_t* data, std::size_t size, std::string& error);  // a name once; '/' between its parts
    bool finish(std::string& error);
    std::uint64_t given() const { return given_; }      // the files' bytes
    std::uint64_t written() const { return starts_.empty() ? 0 : starts_.back(); }  // the pieces'

private:
    struct Entry {
        std::string name;
        std::uint64_t size = 0;
        ContentId id;
        std::uint32_t first = 0, count = 0;  // in pieces_
    };
    struct Hash {
        std::size_t operator()(const ContentId& c) const { return static_cast<std::size_t>(c.a); }
    };
    std::filesystem::path file_, temporary_;
    std::ofstream out_;
    std::vector<Entry> entries_;
    std::vector<std::uint32_t> pieces_;
    std::vector<std::uint64_t> starts_;  // and one more, the end
    std::unordered_map<ContentId, std::uint32_t, Hash> seen_;
    std::unordered_map<std::string, bool> names_;
    std::uint64_t given_ = 0;
};

// Any thread may read it once it is open
class AssetPack {
public:
    AssetPack() = default;
    ~AssetPack();
    AssetPack(const AssetPack&) = delete;
    AssetPack& operator=(const AssetPack&) = delete;
    // False, with why, for a file that is not whole: every table is checked here, none later
    bool open(const std::filesystem::path& file, std::string& error);
    bool is_open() const { return data_ != nullptr; }
    std::size_t count() const { return files_; }
    std::string_view name(std::size_t i) const;
    std::uint64_t size(std::size_t i) const;
    ContentId id(std::size_t i) const;  // the same for two files with the same bytes: what is made from one serves for the other
    static constexpr std::size_t kNone = ~std::size_t{0};
    std::size_t find(std::string_view name) const;
    // The files whose names start with `prefix`, one after another: the first, and how many
    std::pair<std::size_t, std::size_t> under(std::string_view prefix) const;
    void read(std::size_t i, std::vector<std::uint8_t>& out) const;  // (empty when the file can no longer be read)
    bool read(std::string_view name, std::vector<std::uint8_t>& out) const;  // false: it has none of that name

private:
    const std::uint8_t* data_ = nullptr;  // the whole file in memory, or its header and tables alone (file_)
    std::size_t bytes_ = 0, files_ = 0, pieces_ = 0;
    // A system that cannot give a file so large an address (a PS5 app has some 400 MB of them): the pieces read when asked for
    std::vector<std::uint8_t> tables_;
    std::FILE* file_ = nullptr;
    mutable std::mutex file_lock_;
    bool open_by_parts(const std::filesystem::path& file);
    std::size_t entries_at_ = 0, uses_at_ = 0, starts_at_ = 0, names_at_ = 0;
    void close();
};

// `dir`'s files in a pack, each read back from it and compared before the pack takes `file`'s place. `dir` is left as it is
struct PackedFolder {
    std::size_t files = 0;
    std::uint64_t given = 0, written = 0;
};
bool pack_folder(const std::filesystem::path& dir, const std::filesystem::path& file, PackedFolder& made, std::string& error);

}  // namespace rac::content
