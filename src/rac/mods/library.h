#pragma once
// rac/mods/library.h — the mods folder (docs/modding.md, section 4 "L1"): one subfolder per mod with its manifest (mod.json: name,
// author, version, description, priority), and the player's choices, kept in the game's config folder:
//   mods.txt    "<folder> on|off|on-code" lines, '#' a comment; a mod not listed is on, unless it contains code or is a texture pack
// From rac1-native-game's runtime/kernel/mods.cpp (dev 447ec65a), whose file, order and rules these are, so a mod and a choices
// file mean the same in every game. A change applies at the next start: `active` is this run's, `enabled` the player's choice.
//
// What a mod can hold is the game's: it says why one cannot be on (Config::check: no build, something it needs is missing).
// Read once, before the first read of the disc; afterwards only set_enabled changes it (the game's thread).

#include <rac/mods/choices.h>
#include <rac/net/json.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rac::mods {

struct Mod {
    std::string folder;          // its folder's name in mods/, UTF-8 (its key in the choices)
    std::filesystem::path dir;   // empty for a build whose folder is gone
    std::string name, author, version, description;  // the manifest's (name: the folder's when it has none)
    int priority = 0;            // higher wins a conflict
    bool code = false;           // it contains code: off until the player turns it on and confirms it
    bool enabled = true;         // the player's choice (applies at the next start)
    bool active = false;         // on in this run
    std::string error;           // its manifest cannot be read, or it is for another game: never active
    bool other_game = false;     // that is why: its manifest names another game
    std::string wait;            // why it is not on although chosen ("" when it is): no build, an old one, something missing
    bool needs_game = false;     // that is why: it needs another game's disc (set by Config::check)
    std::string run_error;       // it is on, but a part of it failed to start
    std::filesystem::path texture_pack; // data-only, no builds or code
};

struct Config {
    std::filesystem::path mods;     // the mods folder
    std::filesystem::path builds;   // the mods' builds: a build whose mod's folder is gone is a mod too (its dir empty); empty: not looked at
    std::filesystem::path choices;  // mods.txt; empty: not read, not written (a test run)
    std::string about;              // the first line of mods.txt's comment
    std::string game;               // the game's id: a manifest whose "game" is another's is refused; "" none is
    bool manifest_needed = true;    // false: a folder without mod.json is a mod too, named after its folder
    std::string code_subtree;       // the subfolder that makes a mod one with code; "" none does
    // why the mod, chosen, cannot be on ("" when it can); `manifest` its mod.json (null without one). What is
    // missing is another game, not a build: it sets mod.needs_game too, and the row says so instead of "Needs setup"
    std::function<std::string(Mod& mod, const net::Json& manifest)> check;
    std::function<void(const std::string& line)> log;
};

class Library {
public:
    // The mods found in `config.mods`, in load order: the highest priority first, then by folder. Folders whose names start with
    // '.' or '_' are not mods.
    void find(Config config);
    const std::vector<Mod>& list() const { return mods_; }
    std::size_t active_count() const;
    bool any_active() const { return active_count() != 0; }
    // The player's choice, written to the choices file; the lines of mods not found are kept
    void set_enabled(std::size_t i, bool on);
    bool restart_pending() const;  // some choice differs from what this run uses
    void failed(std::size_t i, std::string why);  // (Mod::run_error)

private:
    void write() const;
    void say(const std::string& line) const {
        if (config_.log) config_.log(line);
    }
    Config config_;
    std::vector<Mod> mods_;
};

// mod.json read into `mod` (folder and dir set by the caller) and `manifest`; false, mod.error said, when it cannot be
bool read_manifest(Mod& mod, net::Json& manifest);

}  // namespace rac::mods
