#pragma once
// rac/content/cook.h — the cooker interface: a mod's sources plus the player's disc make a build, on the player's machine,
// stamped with what it was made from (docs/modding.md, section 4 "L2", step M4). What rac1-native-game's setup does for its
// level mods and plugins (runtime/kernel/mods.cpp at native/1.0 39677a71: files_stamp, mods_level_inputs_stamp,
// mods_plugin_inputs_stamp, mods_level_build_check), made general:
//   - inputs_stamp(): FNV-1a 64 over the inputs' paths, bytes and sizes, sorted by path: rac1's stamp, bit for bit
//     (tests/content compares it with rac1's code);
//   - Cooker: what a game's cooker answers (its name, its version, its inputs, its outputs) and the call that cooks;
//   - build_check(): why a build cannot be used ("" when it can), in rac1's words, from what the build's record holds.
// Reading and writing the record (rac1: build.json, plugin.json) stays the game's (it has its JSON library); the engine
// compares. Called at the setup and at the game's start, never per frame.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rac::content {

using FileList = std::vector<std::pair<std::string, std::filesystem::path>>;  // (relative path with '/', the file)

// A folder's files, recursively, relative to it, sorted (rac1's files_under)
FileList files_under(const std::filesystem::path& dir);

// The stamp of `files` (their relative paths, sizes and bytes; sorted here): rac1's files_stamp
std::uint64_t files_stamp(FileList files);

// The stamp of a mod's inputs: every file under each of `subtrees` (named "<subtree>/<rel>") and each of `files` (named as
// given), all of them relative to `mod_dir`. rac1's level: ({"level"}, {"mod.json"}); its plugin: ({"plugin"}, {}).
std::uint64_t inputs_stamp(const std::filesystem::path& mod_dir, const std::vector<std::string>& subtrees,
                           const std::vector<std::string>& files);

// The stamp as a build's record writes it: 16 lower-case hexadecimal digits
std::string stamp_text(std::uint64_t stamp);

// What a build's record holds, as the game read it (std::nullopt: no record; damaged: it could not be parsed)
struct BuildRecord {
    bool damaged = false;
    std::optional<std::int64_t> version;  // the cooker's version it was made by (rac1: "composer")
    std::string inputs;                   // the stamp it was made from (rac1: "inputs")
};

// The words of the checks (rac1's level build's by default)
struct BuildWords {
    std::string record = "build.json";
    bool versioned = true;  // the record names the cooker's version (rac1's plugins' does not)
    std::string none = "needs setup (no build in {dir}: run the setup)";
    std::string damaged = "needs setup (its {record} is damaged)";
    std::string old_version = "needs setup (built by another version)";
    std::string changed = "needs setup (the mod's files changed since its build)";
    std::string missing = "needs setup (its build has no {file})";
};

// Why the build in `dir` cannot be used ("" when it can): no record, a damaged one, another cooker version, other inputs,
// a missing output. `{dir}`, `{record}` and `{file}` in the words are replaced.
std::string build_check(const std::filesystem::path& dir, const std::optional<BuildRecord>& record, std::int64_t version,
                        std::uint64_t inputs, const std::vector<std::string>& outputs, const BuildWords& words = {});

// A game's cooker (rac1: its level composer, its plugin builder). The setup and the editor call it through this.
struct CookRequest {
    std::filesystem::path mod_dir;    // the mod's folder (its sources)
    std::filesystem::path build_dir;  // where its build goes (rac1: assets/generated/mods/<folder>)
    std::filesystem::path data_root;  // the game's data made from the player's disc (rac1: assets/)
};
struct CookResult {
    bool ok = false;
    std::string log;                  // what it made of each input (rac1: compose.log's text)
};
class Cooker {
public:
    virtual ~Cooker() = default;
    virtual const char* name() const = 0;                 // "level", "plugin"
    virtual std::int64_t version() const = 0;             // a build of another version is made again
    virtual std::uint64_t inputs(const std::filesystem::path& mod_dir) const = 0;  // the stamp of what it reads of the mod
    virtual std::vector<std::string> outputs() const = 0; // the files a usable build has
    virtual CookResult cook(const CookRequest& r) = 0;    // makes the build and its record
};

}  // namespace rac::content
