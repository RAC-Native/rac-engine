#pragma once
// rac/mods/installed.h — the player's mods as a game started from its folder has them: the library and the builds with the folders,
// the variables and the checks every game shares, and the setup's cook of the same steps. A game gives its id, its steps and its disc:
//   mods/<mod>/                     the sources (mod.json optional)
//   assets/generated/mods/<mod>/    their builds
//   <config folder>/mods.txt        the player's choices
//   <PREFIX>MODS=0 none; <PREFIX>MODS_DIR=<folder> every build of that folder, mods/ not looked at; <PREFIX>MODS_FILE=<file> the
//   choices from there; with <PREFIX>HEADLESS and no MODS_FILE no choices: every mod is on, as in the tests
// From rac3-native-game's runtime/kernel/mods.cpp and src/setup/mod_cook.cpp.

#include <rac/content/cook_tools.h>
#include <rac/mods/builds.h>
#include <rac/mods/library.h>

#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace rac::mods {

// A cook step and the part of the build it writes, a folder the game reads whole ("textures", "sectors")
struct Step {
    content::ToolStep tool;
    std::string part;
};
Step texture_step();  // textures/<path>/ (tools/cook/textures.py's export) -> textures/<path>.mrpt

struct Setup {
    std::string game;     // the id in mod.json's "game": rac1, rac2, rac3, dl
    std::string program;  // for mods.txt's first line: "rac3-native"
    std::vector<Step> steps;
    std::function<Builds::Disc()> disc;  // asked once, only when a mod is on
};

// Found at the first use, once, by any thread. The builds do not change after; the library's choices are the game thread's (the page).
class Installed {
public:
    explicit Installed(Setup setup) : setup_(std::move(setup)) {}
    Library& library() {
        find();
        return library_;
    }
    const Builds& builds() {
        find();
        return builds_;
    }

private:
    void find();
    Setup setup_;
    std::once_flag once_;
    Library library_;
    Builds builds_;
};

// The setup's side: each mod of `mods` cooked into <builds>/<mod>/, said on stdout. A step whose build is usable is not run again; one
// whose inputs are gone, or that fails, leaves its part empty (the game reads every file there); a build whose mod is gone is removed.
// `data`: the game's data root; `tools`: the engine's tools/. The number of steps that failed.
int cook_all(const std::vector<Step>& steps, const std::filesystem::path& mods, const std::filesystem::path& builds,
             const std::filesystem::path& data, const std::filesystem::path& tools);

}  // namespace rac::mods
