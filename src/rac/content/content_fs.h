#pragma once
// rac/content/content_fs.h — the content file system: which file a relative content path means once mods are mounted
// (docs/modding.md, section 4, "L0"). A first form of what rac1-native-game's runtime/kernel/mods.cpp does for its disc
// files and textures (mods_disc_file, mods_files; native/1.0 39677a71), made general, with the same order (its log's
// wording and its index of the disc files differ: docs/modding.md section 4, "M0 against rac1"):
//   - the mounts in load order: the higher priority first, equal priorities by name (alphabetical); the first one that gives
//     a path wins, and a conflict (a later mount giving the same path) is logged once;
//   - a policy per subtree: kReplace (any file), kSameSize (only a file of the size the caller expects: a disc's file found by
//     its sectors), kDeny (no mount may give it);
//   - nothing mounted, nothing changed: resolve() then gives the base's own path, string for string.
// A new module, opt-in (no game builds it until its description names it in RAC_GAME_MODULES), used by no game yet.
// Not thread-safe: set it up once at the start, then resolve where files are opened (never per frame).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rac::content {

enum class Policy {
    kReplace,   // a mount's file stands in for the base's, whatever its size
    kSameSize,  // only of the size the caller expects (resolve's expected_size); another size is not used and is logged
    kDeny,      // never from a mount: always the base's
};

struct Mount {
    std::string name;            // its key and the name in the log (a mod's folder name)
    std::filesystem::path dir;   // the folder a relative path is looked up in
    int priority = 0;            // higher first
};

struct Resolved {
    std::filesystem::path path;  // the file to open (the base's when no mount gives it)
    const Mount* from = nullptr; // the mount that gave it, or null for the base
};

class ContentFs {
public:
    using LogFn = std::function<void(const std::string&)>;

    // The base folder (the game's data root, "assets" as the games have it); relative paths are joined to it.
    void set_base(std::filesystem::path dir) { base_ = std::move(dir); }
    const std::filesystem::path& base() const { return base_; }

    // Adds a mount; the mounts are kept in load order (priority high to low, then name). A second mount of the same name
    // replaces the first.
    void add_mount(Mount m);
    const std::vector<Mount>& mounts() const { return mounts_; }
    void clear_mounts();

    // The policy of every path under `prefix` ("disc/", "textures/"; "" for every path). The longest matching prefix wins;
    // without one, kReplace.
    void set_policy(std::string prefix, Policy p);
    Policy policy_of(const std::string& rel) const;

    // Where the log lines go (none by default). Lines start with the prefix given here ("[mods] " as rac1 has it).
    void set_log(LogFn fn, std::string prefix = "[mods] ") {
        log_ = std::move(fn);
        log_prefix_ = std::move(prefix);
    }

    // The file of relative path `rel` ("disc/levels/level03/data.wad"): the first mount in load order that has it and whose
    // policy lets it, else the base's. `expected_size` is the size kSameSize compares with (unused by the other policies;
    // without it a kSameSize path is the base's). A path that is absolute or climbs out (".." parts) is never looked up in
    // the mounts. The base's path is returned even when the base has no such file (the caller's open then fails, as before).
    Resolved resolve(const std::string& rel, std::optional<std::uint64_t> expected_size = std::nullopt) const;

    // Every file under the relative folder `sub` ("textures") of the mounts, by its path relative to `sub` ('/' separators),
    // each with its winner (the first mount in load order; later ones logged as conflicts). The base's files are not listed.
    std::vector<std::pair<std::string, Resolved>> list(const std::string& sub) const;

private:
    void log(const std::string& line) const;
    bool safe(const std::string& rel) const;

    std::filesystem::path base_ = "assets";
    std::vector<Mount> mounts_;
    std::vector<std::pair<std::string, Policy>> policies_;
    LogFn log_;
    std::string log_prefix_ = "[mods] ";
    mutable std::set<std::string> logged_;  // (each conflict or refusal said once)
};

// Whether a run looks at mods at all: the game's MODS variable (RAC_ENV("MODS"): "0" never, "1" always), else not in a
// headless run (the tests, the goldens: vanilla) and yes otherwise. rac1's rule (runtime/kernel/mods.cpp).
bool mods_wanted(bool headless);

}  // namespace rac::content
