#pragma once
// rac/content/sector_overlay.h — a disc read through the mods: the sectors a mod's build gives in place of the disc's
// (docs/modding.md, section 4 "L2", step M8). For a game that reads its disc by sector rather than by file: its cooker
// writes a file per patch, <build>/sectors/<first sector, 8 hexadecimal digits>.bin, whole sectors of the disc's own size,
// and beside it <first>.orig, "fnv1a64 <16 hex digits>": the stamp of the sectors it replaces on the disc it was made from.
// add_build reads those sectors of the player's disc (set_disc_reader) and takes the patch only when they are the same (a
// patch made from another disc, another region's, would land on other data). The game's disc read copies the overlay over
// what it read from the image. Built once before the first read (add_build in
// the mods' load order, then nothing changes it): apply() is const and reads nothing but its own memory, so any thread may
// call it. A patch that overlaps an earlier one (an earlier mod in load order) is not used, and said so: the first wins.
// In place only: a patch past the disc image's end is refused (a larger file goes where the disc had it, or not at all).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace rac::content {

class SectorOverlay {
public:
    using LogFn = std::function<void(const std::string&)>;
    // Reads `sectors` sectors from `lba` of the disc image itself (never through the overlay) into `dst`; false past its end
    using ReadFn = std::function<bool(std::uint64_t lba, std::uint64_t sectors, void* dst)>;
    explicit SectorOverlay(std::uint32_t sector_size = 2048) : sector_(sector_size) {}

    // The disc image's size in sectors (patches past it are refused); 0: unknown, none refused.
    void set_disc_sectors(std::uint64_t sectors) { disc_sectors_ = sectors; }
    void set_log(LogFn fn) { log_ = std::move(fn); }
    void set_disc_reader(ReadFn fn) { read_ = std::move(fn); }

    // FNV-1a 64 of `n` bytes (a .orig file's stamp)
    static std::uint64_t stamp(const void* bytes, std::size_t n);

    // The patches of one mod's build (<build_dir>/sectors/*.bin), `mod` its name in the log lines: each one only with its
    // .orig stamp and the disc's sectors matching it (no reader set: none taken). The number it added.
    std::size_t add_build(const std::filesystem::path& build_dir, const std::string& mod);
    // One patch: `bytes` (whole sectors) from sector `lba`, unchecked against the disc (the caller has). False when refused
    // (not whole sectors, past the end, overlapping).
    bool add(std::uint64_t lba, std::vector<std::uint8_t> bytes, const std::string& mod);

    bool empty() const { return patches_.empty(); }
    std::size_t size() const { return patches_.size(); }
    // The read of `sectors` sectors from `lba` into `dst`, which holds what the image gave: the patches' bytes copied over it.
    // True when a patch covered any of it.
    bool apply(std::uint64_t lba, std::uint64_t sectors, void* dst) const;

private:
    struct Patch {
        std::uint64_t first, count;  // sectors
        std::vector<std::uint8_t> bytes;
        std::string mod;
    };
    std::uint32_t sector_;
    std::uint64_t disc_sectors_ = 0;
    std::vector<Patch> patches_;  // sorted by first sector, none overlapping
    LogFn log_;
    ReadFn read_;
    void say(const std::string& s) const {
        if (log_) log_(s);
    }
};

}  // namespace rac::content
