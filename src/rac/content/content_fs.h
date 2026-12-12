#pragma once
// rac/content/content_fs.h — the content file system: which file a relative content path means once mods are mounted
// (docs/modding.md, section 4, "L0"). What rac1-native-game's runtime/kernel/mods.cpp does for its disc files and textures
// (mods_disc_file, mods_files, files_under, disc_index at native/1.0 39677a71), made general, with its behaviour and its log
// lines kept (step M1: a game moves its lookups here with its log unchanged; tests/content compares the two):
//   - the mounts in load order: the higher priority first, equal priorities by name (alphabetical); the first one that gives
//     a path wins, and each later one that gives it too is logged as a conflict (each time, as rac1 does);
//   - a policy per subtree: kReplace (any file), kSameSize (only a file of the size the caller expects: a disc's file found
//     by its sectors; another size is logged and the next mount tried), kDeny (no mount may give it);
//   - each subtree's files are indexed once, at its first lookup (rac1's disc index), until the mounts change;
//   - nothing mounted, nothing changed: resolve() gives the base's own path, string for string.
// A module opt-in: no game builds it until its description names it in RAC_GAME_MODULES. Thread-safe (one lock, as rac1's).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rac::content {

enum class Policy {
    kReplace,   // a mount's file stands in for the base's, whatever its size
    kSameSize,  // only of the size the caller expects (resolve's expected_size); another size is logged, the next mount tried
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

// The log's two streams: rac1 prints what was used on stdout and what was refused or lost on stderr
enum class LogLevel { kInfo, kWarn };

class ContentFs {
public:
    using LogFn = std::function<void(LogLevel, const std::string&)>;

    // The base folder (the game's data root, "assets" as the games have it); relative paths are joined to it.
    void set_base(std::filesystem::path dir) { base_ = std::move(dir); }
    const std::filesystem::path& base() const { return base_; }

    // Adds a mount; the mounts are kept in load order (priority high to low, then name). A second mount of the same name
    // replaces the first. Changing the mounts drops the index.
    void add_mount(Mount m);
    const std::vector<Mount>& mounts() const { return mounts_; }
    void clear_mounts();
    // The mounts' files looked for again at the next lookup: a mount's files are listed once, so one written later (a level
    // cooked while the game runs: the edit mode's reload) is not seen until then.
    void rescan();

    // The policy of the subtree `sub` ("disc", "textures"; "" for the top). A subtree's own policy wins over its parents';
    // without one, kReplace. `use_label`, when not empty, prints "<prefix><use_label> <rel> from <mount>" on the info stream
    // each time a mount's file is used there (rac1: "disc file").
    void set_policy(std::string sub, Policy p, std::string use_label = {});
    Policy policy_of(const std::string& sub, const std::string& rel) const;

    // Where the log lines go (none by default). Each line starts with `prefix` ("[mods] " as rac1 has it).
    void set_log(LogFn fn, std::string prefix = "[mods] ") {
        log_ = std::move(fn);
        log_prefix_ = std::move(prefix);
    }

    // The file of `rel` ("levels/level03/data.wad") under the subtree `sub` ("disc"): the first mount in load order that has
    // it and whose policy lets it, else the base's (base/sub/rel). `expected_size` is what kSameSize compares with (without
    // it a kSameSize path is the base's). A path that is absolute or climbs out (".." parts) is never looked up in the mounts.
    // Log lines as rac1's mods_disc_file: "<rel>: <m>'s file is N bytes, the disc's M: not used (...)",
    // "conflict: <rel> from <a> (priority p) over <b> (priority q)", and the policy's use line.
    Resolved resolve(const std::string& sub, const std::string& rel,
                     std::optional<std::uint64_t> expected_size = std::nullopt) const;

    // Every file under the subtree `sub` ("textures") of the mounts, by its path relative to `sub` ('/' separators), with its
    // winner, in rac1's order (mods_files): the mounts in load order, each one's files sorted, a name kept at its first
    // mount; a later mount's same name logged ("conflict: <sub>/<rel> from <a> (priority p) over <b> (priority q)").
    // The base's files are not listed.
    std::vector<std::pair<std::string, Resolved>> list(const std::string& sub) const;

private:
    struct Entry {
        std::vector<std::pair<size_t, std::filesystem::path>> by_order;  // (mount index, file): the load order
    };
    struct Index {
        std::map<std::string, Entry> files;                                         // rel -> the mounts that have it
        std::vector<std::vector<std::pair<std::string, std::filesystem::path>>> per_mount;  // each mount's files, sorted
    };
    const Index& index_of(const std::string& sub) const;  // (under lock_)
    void log(LogLevel lv, const std::string& line) const;
    static bool safe(const std::string& rel);

    std::filesystem::path base_ = "assets";
    std::vector<Mount> mounts_;
    struct PolicyEntry {
        std::string sub;
        Policy policy;
        std::string use_label;
    };
    std::vector<PolicyEntry> policies_;
    const PolicyEntry* policy_entry(const std::string& sub, const std::string& rel) const;
    LogFn log_;
    std::string log_prefix_ = "[mods] ";
    mutable std::mutex lock_;
    mutable std::map<std::string, Index> index_;
};

// Whether a run looks at mods at all: the game's MODS variable (RAC_ENV("MODS"): "0" never, "1" always), else not in a
// headless run (the tests, the goldens: vanilla) and yes otherwise. rac1's rule (runtime/kernel/mods.cpp).
bool mods_wanted(bool headless);

}  // namespace rac::content
