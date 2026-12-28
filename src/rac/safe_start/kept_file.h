#pragma once
// rac/safe_start/kept_file.h: a game's preferences file ("key value" lines) while it runs in safe mode. The settings in use are not the
// player's, so what the game would write is not either: only the lines the player changed since the start go into the file.
#include <set>
#include <string>
#include <vector>

namespace rac::safe_start {

class KeptFile {
public:
    // `text`: what the game would write at the start, before the player touches anything. `never`: keys that change by themselves (the
    // window's size, which the desktop may choose), left as the file has them
    void begin(const std::string& text, std::vector<std::string> never = {});
    // The file to write: `file`, as it is on the disk, with the lines of `now` that were changed since begin() (put at the end when
    // the file has none of that key), and without those that `now` has no more. A key changed once stays the player's, also when it is put back
    std::string merge(const std::string& file, const std::string& now);

private:
    std::string start_;
    std::set<std::string> never_, changed_;
};

}  // namespace rac::safe_start
