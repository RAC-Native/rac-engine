// The player's progress for the RAC Native launcher (docs/progress.md): progress.json in the game's data folder, rewritten
// when the game goes to another level and once a minute in a level. The launcher shows the planet played, the planets
// reached and the time played.
//
//   {"planet": "novalis", "planet_name": "Novalis", "level": 1, "visited": ["veldin", "novalis"], "percent": 11,
//    "playtime_s": 1234, "updated": "2026-10-25T10:00:00Z"}
//
// The planets reached and the time are counted here, not read from the memory card: they follow the last game played, and
// start again with a new game (the title going to the story's first level: a loaded save goes to its own planet).
// From rac1-native-game's src/host/progress.cpp, which rac2-native-game had a copy of.
#ifndef RAC_PROGRESS_PROGRESS_H
#define RAC_PROGRESS_PROGRESS_H

#include <filesystem>
#include <memory>
#include <span>

namespace rac::progress {

// A level's planet. `id` is the launcher's (games/<game>.json's planets), the same for the levels of one planet; null: no
// planet of its own (a mission, a comic): the planet before stays, the time counts. `counted`: in the percentage.
// The two texts are written as they are: no quote, backslash or control character.
struct Planet {
    const char* id = nullptr;
    const char* name = nullptr;
    bool counted = true;
};

struct Config {
    std::filesystem::path path;       // the file
    std::span<const Planet> levels;   // by the game's level number; kept by the caller
    int first_level = 0;              // the level a new game starts in; -1: not told by the level, the game calls restart()
    bool threaded = true;             // false: written on the caller's thread (testing)
};

class Progress {
public:
    // Reads the planets and the time of the file there is.
    explicit Progress(Config config);
    ~Progress();  // finish()
    Progress(const Progress&) = delete;
    Progress& operator=(const Progress&) = delete;

    // Once a host frame, on one thread: the level played (negative or past the table: none now, a loading screen), whether the
    // title runs, and the seconds since the last call (a frame held long, a load or a sleep, counts a quarter second at most).
    // The file is written on a thread of its own.
    void frame(int level, bool title, double seconds);
    // The same, the seconds measured here.
    void frame(int level, bool title);
    // A new game: the planets and the time from zero, as from the title to `first_level`. For a game whose loaded saves start in
    // that level too (Deadlocked's station), which knows a new game by something else. The next frame() in a level writes.
    void restart();
    // The time since the last write, on the disk when it returns: before a game ends with std::_Exit.
    void finish();

private:
    struct State;
    std::unique_ptr<State> s_;
};

}  // namespace rac::progress

#endif
