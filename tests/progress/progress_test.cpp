// rac::progress: the file the launcher reads, over a game's levels, a new game, a restart and a damaged file.
#include <rac/progress/progress.h>

#include <check.h>

#include <fstream>
#include <sstream>
#include <string>
#include <cstdio>

namespace fs = std::filesystem;
using rac::progress::Config;
using rac::progress::Planet;
using rac::progress::Progress;

namespace {
// level 0 has no planet, 1 starts the story, 4 is planet a's second level, 5 is not counted
constexpr Planet kLevels[] = {{}, {"a", "Planet A"}, {"b", "B's Moon"}, {"c", "C"}, {"a", "Planet A"}, {"museum", "Museum", false}, {}};

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
bool holds(const fs::path& p, const std::string& part) {
    const std::string s = slurp(p);
    if (s.find(part) != std::string::npos) return true;
    std::fprintf(stderr, "not in the file: %s\n%s", part.c_str(), s.c_str());
    return false;
}
void run(Progress& p, int level, double seconds) {
    for (int i = 0; i < static_cast<int>(seconds * 8.0); ++i) p.frame(level, false, 0.125);
}
}  // namespace

int main(int argc, char** argv) {
    const fs::path dir = argc > 1 ? fs::path(argv[1]) : fs::path("scratch");
    fs::remove_all(dir);
    for (const bool threaded : {false, true}) {
        // (a folder not there yet, with a name no code page holds)
        const fs::path file = dir / (threaded ? "t" : "s") / fs::path(u8"Città ギア") / "progress.json";
        const Config config{file, kLevels, 1, threaded};
        {
            Progress p(config);
            p.frame(1, true, 0.1);   // the title
            p.frame(-1, false, 0.1);  // a loading screen
            p.frame(7, false, 0.1);   // past the table
            p.finish();
            CHECK(!fs::exists(file));
            run(p, 1, 30.0);
            p.finish();
            CHECK(holds(file, "{\"planet\": \"a\", \"planet_name\": \"Planet A\", \"level\": 1, \"visited\": [\"a\"], \"percent\": 33, \"playtime_s\": 30, \"updated\": \"20"));
            run(p, 2, 10.0);
            run(p, 4, 10.0);  // the same planet again
            p.finish();
            CHECK(holds(file, "\"level\": 4, \"visited\": [\"a\", \"b\"], \"percent\": 66, \"playtime_s\": 50"));
            run(p, 5, 1.0);  // reached, not counted
            run(p, 6, 1.0);  // no planet: the one before stays, the time counts
            p.finish();
            CHECK(holds(file, "\"planet\": \"museum\", \"planet_name\": \"Museum\", \"level\": 6, \"visited\": [\"a\", \"b\", \"museum\"], \"percent\": 66, \"playtime_s\": 52"));
            p.frame(3, false, 3600.0);  // a load, or the computer asleep
            p.frame(3, false, -5.0);
            p.finish();
            CHECK(holds(file, "\"percent\": 100, \"playtime_s\": 52"));
        }
        {
            Progress p(config);  // started again, a loaded save
            p.frame(0, true, 0.1);
            run(p, 2, 8.0);
        }  // (the destructor writes)
        CHECK(holds(file, "\"visited\": [\"a\", \"b\", \"museum\", \"c\"], \"percent\": 100, \"playtime_s\": 60"));
        {
            Progress p(config);  // once a minute without a change of level
            p.frame(2, false, 0.0);
            p.finish();
            run(p, 2, 59.0);
            p.frame(2, false, 0.0);
            const bool early = slurp(file).find("\"playtime_s\": 60,") != std::string::npos;
            CHECK(early);
            run(p, 2, 1.5);
            if (!threaded) CHECK(holds(file, "\"playtime_s\": 120"));
        }
        {
            Progress p(config);  // a new game
            p.frame(0, true, 0.1);
            run(p, 1, 5.0);
        }
        CHECK(holds(file, "\"visited\": [\"a\"], \"percent\": 33, \"playtime_s\": 5,"));
        {
            Config told = config;  // a game that says itself when a new one starts
            told.first_level = -1;
            Progress p(told);
            p.frame(0, true, 0.1);
            run(p, 1, 5.0);  // (a loaded save, in the first level)
            p.finish();
            CHECK(holds(file, "\"visited\": [\"a\"], \"percent\": 33, \"playtime_s\": 10,"));
            run(p, 2, 5.0);
            p.restart();
            run(p, 1, 2.0);
        }
        CHECK(holds(file, "\"planet\": \"a\", \"planet_name\": \"Planet A\", \"level\": 1, \"visited\": [\"a\"], \"percent\": 33, \"playtime_s\": 2,"));
        for (const char* bad : {"", "{\"visited\": [\"a", "{\"visited\": ]\"x\"[, \"playtime_s\": nan}", "\"playtime_s\": 1e999", "\"playtime_s\"", "\"visited\""}) {
            std::ofstream(file, std::ios::binary) << bad;
            Progress p(config);
            p.frame(2, false, 0.1);
            p.finish();
            CHECK(holds(file, "\"playtime_s\": 0,"));
        }
        CHECK(!fs::exists(fs::path(file) += ".tmp"));
    }
    return finish("progress_test");
}
