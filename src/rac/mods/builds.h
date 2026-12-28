#pragma once
// rac/mods/builds.h — what the mods on put over the player's disc, for a game that reads its disc by sector (docs/modding.md,
// section 4 "L2", step M8). A mod's build, made by the setup from the mod's sources and the player's disc:
//   <builds>/<mod>/sectors/<first sector>.bin   the disc's sectors it replaces, with their .orig (rac/content/sector_overlay.h)
//   <builds>/<mod>/<any other subtree>/...      files read in place of the game's own (rac/content/content_fs.h)
// From rac3-native-game's runtime/kernel/mods.cpp (dev 700e5486). Set up once before the first read; then any thread reads.

#include <rac/content/content_fs.h>
#include <rac/content/sector_overlay.h>
#include <rac/mods/library.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace rac::mods {

class Builds {
public:
    struct Disc {
        std::uint64_t sectors = 0;             // the image's size (0: unknown)
        content::SectorOverlay::ReadFn read;   // the image itself, never through the mods
    };
    // The builds of the library's active mods, in its load order; `log` each line, without a prefix
    void set(const Library& library, const std::filesystem::path& builds, Disc disc, std::function<void(const std::string&)> log);
    bool empty() const { return !any_; }

    // The disc's read of `sectors` sectors from `lba` into `dst` (what the image gave): the mods' sectors copied over it
    void disc_sectors(std::uint64_t lba, std::uint64_t sectors, void* dst) const {
        if (!sectors_.empty()) sectors_.apply(lba, sectors, dst);
    }
    // The file for `rel` under the subtree `sub` ("textures"): a mod's when one has it, else `fallback`
    std::string file(const std::string& sub, const std::string& rel, const std::string& fallback) const;

private:
    content::SectorOverlay sectors_;
    content::ContentFs files_;
    bool any_ = false;
};

}  // namespace rac::mods
