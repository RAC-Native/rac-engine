// The other games on this computer (installed.h).
#include <rac/games/installed.h>

#include <rac/io/iso9660.h>
#include <rac/net/json.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <array>
#include <system_error>

namespace rac::games {

namespace fs = std::filesystem;

namespace {

struct Boot {
    const char* file;
    const char* region;
};
struct About {
    Game game;
    const char* id;
    const char* launcher;  // in launcher.json
    const char* title;
    const char* project;
    const char* prefix;    // of its variables
    // what its setup leaves in the folder: a text file whose lines are images' paths, or an image (or a link to it)
    std::array<const char*, 5> images;
    std::array<Boot, 4> boots;
};
constexpr About kAbout[] = {
    {Game::kRac1, "rac1", "rac1", "Ratchet & Clank", "rac1-native", "RAC1_",
     {"assets/iso/disc-path.txt", "assets/iso/rac1-ntsc-u.iso", "assets/iso/rac1-pal.iso", "assets/iso/more-discs.txt"},
     {{{"SCUS_971.99", "NTSC-U"}, {"SCES_509.16", "PAL"}, {"SCPS_150.37", "NTSC-J"}}}},
    {Game::kRac2, "rac2", "rac2", "Going Commando", "rac2-native", "RAC2_",
     {"assets/iso-path.txt", "assets/iso/disc-path.txt", "assets/iso/rac2-ntsc-u.iso", "assets/iso/rac2-pal.iso", "assets/data-discs.txt"},
     {{{"SCUS_972.68", "NTSC-U"}, {"SCES_516.07", "PAL"}, {"SCPS_150.56", "NTSC-J"}, {"SCKA_200.11", "NTSC-K"}}}},
    {Game::kRac3, "rac3", "rac3", "Up Your Arsenal", "rac3-native", "RAC3_",
     {"assets/iso/disc-path.txt", "assets/iso/rac3-ntsc-u.iso", "assets/iso/rac3-pal.iso"},
     {{{"SCUS_973.53", "NTSC-U"}, {"SCES_524.56", "PAL"}}}},
    {Game::kDeadlocked, "dl", "deadlocked", "Ratchet: Deadlocked", "deadlocked-native", "DL_",
     {"assets/iso/disc-path.txt", "assets/iso/dl-ntsc-u.iso", "assets/iso/dl-pal.iso"},
     {{{"SCUS_974.65", "NTSC-U"}, {"SCES_532.85", "PAL"}}}},
};
const About& about(Game g) { return kAbout[static_cast<std::size_t>(g) - 1]; }

constexpr const char* kLauncher = "RAC Native Launcher";  // (its Electron product name: the folder of its settings)
constexpr std::uintmax_t kMaxText = 4u << 20;             // (a text read here is far smaller)

// A path written in a file by the launcher or a setup: UTF-8 on every system
fs::path from_utf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool is_folder(const fs::path& p) {
    std::error_code ec;
    return !p.empty() && fs::is_directory(p, ec);
}
bool is_file(const fs::path& p) {
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(p, ec);  // (a link's target)
}

bool read_text(const fs::path& path, std::string& out) {
    std::error_code ec;
    const std::uintmax_t size = is_file(path) ? fs::file_size(path, ec) : 0;
    if (ec || size == 0 || size > kMaxText) return false;
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return false;
    out.resize(static_cast<std::size_t>(size));
    out.resize(std::fread(out.data(), 1, out.size(), f));
    std::fclose(f);
    if (out.starts_with("\xef\xbb\xbf")) out.erase(0, 3);
    return !out.empty();
}

std::optional<fs::path> variable(const Places& p, const std::string& name) { return p.variable != nullptr ? p.variable(name.c_str()) : std::nullopt; }
bool none(const fs::path& given) { return given == "none"; }

// Its setup has run there: `assets` holds what it made (a clone without it has nothing for another game to read)
bool looks_installed(const fs::path& folder) { return is_folder(folder / "assets"); }

fs::path launcher_folder(const Places& p, const About& a) {
    const fs::path settings = variable(p, "LAUNCHER_USER_DATA").value_or(p.config.empty() ? fs::path() : p.config / kLauncher);
    std::string text;
    net::Json list;
    if (settings.empty() || !read_text(settings / "launcher.json", text) || !net::Json::parse(text, list)) return {};
    return from_utf8(list["games"][a.launcher]["dir"].text());
}

bool same(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return a == b || fs::equivalent(a, b, ec);
}

// False when `image` is no disc image, or is another game's
bool read_disc(Game g, const fs::path& image, Disc& out) {
    if (!is_file(image)) return false;
    io::IsoImage iso;
    if (!iso.open(image)) return false;
    out = Disc{g, image, iso.boot_file(), iso.version(), {}};
    if (out.boot.empty()) return false;
    for (const About& a : kAbout)
        for (const Boot& b : a.boots)
            if (b.file != nullptr && out.boot == b.file) {
                if (a.game != g) return false;
                out.region = b.region;
            }
    return true;
}

}  // namespace

const char* id(Game g) { return about(g).id; }
const char* title(Game g) { return about(g).title; }
const char* project(Game g) { return about(g).project; }
std::optional<Game> from_id(std::string_view s) {
    for (const About& a : kAbout)
        if (s == a.id || s == a.launcher) return a.game;
    return std::nullopt;
}

Places Places::here() {
    Places p;
    p.variable = &platform::environment_path;
    // (the platform's folders are this game's own: what holds them holds the other programs')
    p.config = platform::config_dir().parent_path();
    p.data = platform::data_dir().parent_path();
#if defined(_WIN32)
    p.home = platform::environment_path("USERPROFILE").value_or(fs::path());
#else
    p.home = platform::environment_path("HOME").value_or(fs::path());
#endif
    std::error_code ec;
    p.working = fs::current_path(ec);
    return p;
}

std::optional<Installed> installed(Game g, const Places& p) {
    const About& a = about(g);
    if (const auto given = variable(p, std::string(a.prefix) + "GAME_DIR")) {
        if (none(*given) || !is_folder(*given)) return std::nullopt;
        return Installed{g, *given, From::kGiven};
    }
    if (const fs::path d = launcher_folder(p, a); looks_installed(d)) return Installed{g, d, From::kLauncher};
    // beside this game: its folder may be up to three above the one it is played from (a build folder)
    fs::path at = p.working;
    for (int up = 0; up < 4 && !at.empty(); ++up) {
        for (const char* end : {"", "-game", "-game-main"})
            if (const fs::path d = at / (std::string(a.project) + end); looks_installed(d)) return Installed{g, d, From::kBeside};
        const fs::path parent = at.parent_path();
        if (parent == at) break;
        at = parent;
    }
    if (!p.home.empty())
        if (const fs::path d = p.home / "RAC-Native" / a.project; looks_installed(d)) return Installed{g, d, From::kDefault};
    return std::nullopt;
}

std::vector<Disc> discs(Game g, const Places& p) {
    const About& a = about(g);
    std::vector<Disc> out;
    const auto add = [&](const fs::path& image) {
        if (std::any_of(out.begin(), out.end(), [&](const Disc& d) { return same(d.image, image); })) return;
        if (Disc d; read_disc(g, image, d)) out.push_back(std::move(d));
    };
    if (const auto given = variable(p, std::string(a.prefix) + "ISO")) {
        if (!none(*given)) add(*given);
        return out;
    }
    const auto game = installed(g, p);
    if (!game) return out;
    for (const char* name : a.images) {
        if (name == nullptr) continue;
        const fs::path file = game->folder / name;
        if (file.extension() == ".iso") {
            add(file);
            continue;
        }
        std::string text;
        if (!read_text(file, text)) continue;
        for (std::size_t b = 0; b < text.size();) {
            const std::size_t e = std::min(text.find_first_of("\r\n", b), text.size());
            std::string_view line(text.data() + b, e - b);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
            if (!line.empty()) add(game->folder / from_utf8(line));  // (an absolute path stays as it is)
            b = e + 1;
        }
    }
    return out;
}

std::vector<fs::path> card_places(Game g, const Places& p) {
    const About& a = about(g);
    if (g == Game::kRac2)
        if (const auto given = variable(p, "RAC2_SAVE_DIR")) return none(*given) ? std::vector<fs::path>{} : std::vector<fs::path>{*given / "mc0"};
    if (const auto given = variable(p, std::string(a.prefix) + "MEMCARD_DIR"))
        return none(*given) ? std::vector<fs::path>{} : std::vector<fs::path>{*given};
    std::vector<fs::path> out;
    const auto add = [&](const fs::path& d) {
        if (std::find(out.begin(), out.end(), d) == out.end()) out.push_back(d);
    };
    if (!p.data.empty()) add(p.data / a.project / "memcard");
    if (g == Game::kRac2) {  // (its first releases kept the card in the folder they were played from)
        if (const auto game = installed(g, p)) {
            add(game->folder / "saves" / "mc0");
            add(game->folder / "build" / "saves" / "mc0");
        }
        if (!p.working.empty()) add(p.working / "saves" / "mc0");
    }
    return out;
}

}  // namespace rac::games
