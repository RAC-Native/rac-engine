#pragma once
// rac/kept/kept.h: the settings kept with each saved game (docs/kept-settings.md). A playthrough's settings (how Ratchet is
// moved, the gameplay additions) go with the save they were played with: a small file of ours beside each save, never inside it,
// so the save stays byte for byte the game's own. RAC1's save<N>.pc, for the games that came after it.
//
// - Loading a save puts the values in its file in force. What the file does not say, or a save without one, takes the player's
//   general settings (the game's own settings file).
// - A value the player changes becomes the general one too, and goes with the next save written.
// - Loading a save never changes the general settings.
//
// The game's thread reports the saves (the virtual card's mc_card_on_save, rac/ps2/memcard.h); the host's thread owns the
// settings. Kept stands between the two and may be called from both.

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace rac::kept {

// The settings kept, by id: ids are a game's own, written in its files and never reused.
using Values = std::map<uint16_t, std::vector<uint8_t>>;

// One small number, the usual kind of value, and a text
std::vector<uint8_t> number(uint8_t v);
std::vector<uint8_t> text(std::string_view s);
// An id's number when it is there and below `count`, else `other`; an id's text ("" when it is not there)
int number_of(const Values& v, uint16_t id, int count, int other);
std::string text_of(const Values& v, uint16_t id);

// The file, RAC1's save<N>.pc's form (little-endian): `magic` (4 letters, a game's own: RAC1's "R1PC"), u16 the version (1), u16
// the number of values, then each: u16 id, u16 size, its bytes. A value over 0xffff bytes is left out.
constexpr uint16_t kVersion = 1;
std::vector<uint8_t> to_bytes(const Values& v, std::string_view magic);
// False, and `out` empty, when the bytes are not such a file or are of a later version; one cut short keeps the values before
// the cut.
bool from_bytes(const std::vector<uint8_t>& d, std::string_view magic, Values& out);

// Where a save's file is: beside the folder that holds the card's folders, <parent>/<save's folder>-<save's name>.pc for the save
// <parent>/<card>/<save's folder>/<save's name>.bin. Not in the save's folder: the games list what is in it, and the files
// there use the card's room.
std::filesystem::path beside(const std::filesystem::path& save);

class Kept {
public:
    explicit Kept(std::string magic) : magic_(std::move(magic)) {}

    // ---- the host's thread ----
    // The general settings, read from the game's settings file at the start: in force until a save is loaded.
    void start(const Values& general);
    // The settings in force have changed on the game's thread (a save loaded, a new game): true once for each change, with all of
    // them in `now`, for the host to apply. Called each host frame, before the player's changes are taken.
    bool take(Values& now);
    // What the host made of the values it took (one out of range left as it was, a text of a later build read in part): not the
    // player's choice. Called after each take, once applied.
    void settle(const Values& held);
    // The settings as the host holds them, after the player's changes: those that differ from the last ones taken or given here
    // are the player's choice, in force and general.
    void choose(const Values& now);
    // What the game's settings file is to hold: the general settings, whatever save is loaded.
    Values general() const;

    // ---- the game's thread ---- (`save`: the save's own file on this computer)
    void loaded(const std::filesystem::path& save);
    // False when the file could not be written: the save is whole, and has no settings kept (the ones of the save it replaced go).
    bool written(const std::filesystem::path& save);
    void deleted(const std::filesystem::path& save);
    // A new game: the general settings again.
    void fresh();

private:
    mutable std::mutex m_;
    std::string magic_;
    Values general_;  // the player's, for a new game and the saves that keep none
    Values now_;      // in force: the save's over them
    Values seen_;     // as the host holds them
    bool changed_ = false;  // now_ changed since the host's last take
};

}  // namespace rac::kept
