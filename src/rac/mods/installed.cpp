#ifdef RAC_TEXTURE_PACKS
#include <rac/texture_packs/packs.h>
#endif
// The player's mods in the game's folder (installed.h).
#include <rac/mods/installed.h>

#include <rac/core/env.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <system_error>
#include <utility>

namespace rac::mods {

namespace fs = std::filesystem;

namespace {
bool has_inputs(const fs::path& mod, const content::ToolStep& s) {
    std::error_code ec;
    return fs::is_directory(mod / s.inputs, ec);
}

fs::path choices_file() {
    if (const char* f = std::getenv(RAC_ENV("MODS_FILE"))) return f;
    if (std::getenv(RAC_ENV("HEADLESS")) != nullptr) return {};
    const fs::path d = platform::config_dir();
    return d.empty() ? fs::path("mods.txt") : d / "mods.txt";
}
}  // namespace

Step texture_step() { return {content::tool_step("textures"), "textures"}; }

void Installed::find() {
    std::call_once(once_, [this] {
        const char* off = std::getenv(RAC_ENV("MODS"));
        if (off != nullptr && std::string(off) == "0") return;
        const char* d = std::getenv(RAC_ENV("MODS_DIR"));
        const fs::path dir = d != nullptr ? d : "assets/generated/mods";
        const auto log = [](const std::string& s) { std::fprintf(stderr, "[mods] %s\n", s.c_str()); };
        Config c;
        if (d == nullptr) c.mods = "mods";
        c.builds = dir;
        c.choices = choices_file();
        c.about = setup_.program + ": the mods on and off (main menu > Options > Mods); unlisted texture packs are off";
        c.game = setup_.game;
        c.manifest_needed = false;
        c.check = [this, dir](const Mod& m, const net::Json&) -> std::string {
            if (m.dir.empty()) return "";  // (its folder is gone, its build is still there: read until the next setup removes it)
            for (const Step& s : setup_.steps) {
                if (!has_inputs(m.dir, s.tool)) continue;  // (a mod with nothing to cook needs no build)
                // (the check runs nothing: no Python looked for)
                const std::string why = content::ToolCooker(s.tool, {}, "python3").check(m.dir, dir / m.dir.filename());
                if (!why.empty()) return why;
            }
            return "";
        };
        c.log = log;
        library_.find(std::move(c));
#ifdef RAC_TEXTURE_PACKS
        std::vector<rac::packs::Pack> active;
        for (const auto& m : library_.list())
            if (m.active && !m.texture_pack.empty()) active.push_back({m.folder, m.name, m.texture_pack});
        rac::packs::start(active);
#endif
        const auto native = [](const Mod& m) { return m.active && m.texture_pack.empty(); };
        if (std::any_of(library_.list().begin(), library_.list().end(), native))
            builds_.set(library_, dir, setup_.disc ? setup_.disc() : Builds::Disc{}, log);
    });
}

int cook_all(const std::vector<Step>& steps, const fs::path& mods, const fs::path& builds, const fs::path& data, const fs::path& tools) {
    std::error_code ec;
    std::vector<fs::path> names;
    if (fs::is_directory(mods, ec))
        for (const fs::directory_entry& e : fs::directory_iterator(mods, ec)) {
#ifdef RAC_TEXTURE_PACKS
            if (!rac::packs::discover(e.path(), {}).empty()) continue;
#endif
            const char first = e.path().filename().string()[0];
            if (e.is_directory() && first != '.' && first != '_') names.push_back(e.path().filename());
        }
    std::sort(names.begin(), names.end());
    if (fs::is_directory(builds, ec)) {
        std::vector<fs::path> gone;
        for (const fs::directory_entry& e : fs::directory_iterator(builds, ec))
            if (e.is_directory() && std::find(names.begin(), names.end(), e.path().filename()) == names.end()) gone.push_back(e.path());
        for (const fs::path& p : gone) {
            fs::remove_all(p, ec);
            std::printf("[mods] %s: its folder is gone: its build removed\n", p.filename().string().c_str());
        }
    }
    int bad = 0;
    for (const fs::path& name : names) {
        const fs::path mod = mods / name, build = builds / name;
        const std::string n = name.string();
        int cooked = 0, kept = 0;
        for (const Step& s : steps) {
            const auto clear = [&] {
                fs::remove(build / (s.tool.name + ".json"), ec);
                fs::remove_all(build / s.part, ec);
            };
            if (!has_inputs(mod, s.tool)) {  // (nothing for this step: an earlier cook's files of it removed)
                clear();
                continue;
            }
            content::ToolCooker c(s.tool, tools);
            if (c.check(mod, build).empty()) {
                ++kept;
                continue;
            }
            fs::create_directories(build, ec);
            clear();
            const content::CookResult r = c.cook(content::CookRequest{mod, build, data});
            std::printf("[mods] %s: %s: %s\n", n.c_str(), s.tool.name.c_str(), r.ok ? "cooked" : "FAILED");
            if (!r.log.empty()) {
                std::string log = r.log;
                for (std::size_t at = 0; (at = log.find('\n', at)) != std::string::npos && at + 1 < log.size(); at += 2) log.insert(at + 1, "  ");
                std::printf("  %s%s", log.c_str(), log.back() == '\n' ? "" : "\n");
            }
            if (!r.ok || !c.check(mod, build).empty()) {
                ++bad;
                clear();
                continue;
            }
            ++cooked;
        }
        std::printf("[mods] %s: %d step(s) cooked, %d up to date\n", n.c_str(), cooked, kept);
    }
    if (names.empty()) std::printf("[mods] no mods in %s\n", mods.string().c_str());
    return bad;
}

}  // namespace rac::mods
