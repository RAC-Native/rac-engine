#pragma once
// rac/borrow/borrow.h - another installed game's content in this one (docs/other-games.md): read from the player's own disc, kept on the
// player's computer, never in a mod or a release. Textures, and the samples of its sounds.
//
//   std::vector<borrow::Want> wants;
//   if (!borrow::read_wants(mod_json, wants, error)) ...                       the mod's "borrows"
//   borrow::Store store(platform::data_dir() / "borrowed");
//   for (const borrow::Answer& a : store.get(wants))                           in the wants' order
//       if (a) ... a.texture, or a.sound ...  else ... a.why, a.said ("Needs Going Commando") ...
//
// Not there is an ordinary answer. A first use reads a level from a disc image: call get() from a thread of its own or while a level
// loads, never in a frame. A Store is one thread's.
#include <rac/borrow/level_disc.h>
#include <rac/formats/level_core.h>
#include <rac/formats/sound_bank.h>
#include <rac/games/installed.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rac::borrow {

// "<game>:<level>:texture:<kind>.<number>", as "rac2:5:texture:moby.12": a texture of a kind's table in a level's core
// "<game>:<level>:sound:<bank>.<number>", as "rac2:5:sound:bank.12": a sample (formats::SoundBank::samples) of the level's bank, or of
// "chunk0" to "chunk2", its chunks', or of "mission0" to "mission127", Deadlocked's
enum class What : std::uint8_t { kTexture, kSound };
struct Id {
    games::Game game = games::Game::kRac1;
    int level = 0;
    What what = What::kTexture;
    formats::TextureKind kind = formats::TextureKind::Moby;  // a texture's
    int bank = 0;                                            // a sound's (LevelDisc::read_bank)
    std::uint32_t number = 0;
    bool operator==(const Id&) const = default;
};
std::optional<Id> parse_id(std::string_view text);  // none: not of that form, or a kind of content this cannot read
std::string to_string(const Id& id);

struct Want {
    std::string name;      // what the mod calls it
    std::vector<Id> from;  // tried in order
    std::string is;        // the content's print (print() below), 32 hexadecimal digits; "": whatever is there
    bool required = false; // the mod cannot do without
};
// A mod.json's "borrows" (none: no wants, true). False, with why, when it is written wrong: the mod's author's to fix
bool read_wants(std::string_view mod_json, std::vector<Want>& out, std::string& error);

// What a texture is, wherever it is from: its size, palette and texels, not its number
std::string print(const formats::Texture& t);
// A sample: its rate, envelope and blocks
std::string print(const formats::Vag& s);

// The last that applies of the places tried, the nearest to an answer: a disc read in vain says more than a game not installed
enum class Why : std::uint8_t {
    kThere,
    kNoGame,     // none of the games is installed
    kNoDisc,     // installed, its disc image is gone
    kNotOnDisc,  // the disc has no such level or number
    kUnread,     // the disc's data could not be read
    kAnother,    // there is something at that place, and it is not what `is` says
};

struct Answer {
    std::string name;  // the want's
    Why why = Why::kNoGame;
    std::string said;  // for the player, when it is not there
    Id id;             // which of `from`, when it is
    formats::Texture texture;      // for a texture's id
    formats::Vag sound;            // for a sound's
    explicit operator bool() const { return why == Why::kThere; }
};

class Store {
public:
    // `folder`: the cache's own, made when something is put in it. An empty path: none is kept
    explicit Store(std::filesystem::path folder, games::Places places = games::Places::here());
    ~Store();
    std::vector<Answer> get(const std::vector<Want>& wants);
    std::size_t levels_read() const { return levels_read_; }  // from discs, not the cache, a bank of sounds as a level: what a get() cost

private:
    struct Open;  // a disc
    std::vector<std::unique_ptr<Open>>& discs_of(games::Game g);
    Why try_disc(Open& disc, const Id& id, const std::string& is, Answer& out);
    Why read(Open& disc, const Id& id, Answer& out);
    std::filesystem::path file_of(const Open& disc, const Id& id) const;

    std::filesystem::path folder_;
    games::Places places_;
    std::vector<std::unique_ptr<Open>> discs_[4];
    bool looked_[4] = {};
    bool unread_[4] = {};  // an image is there and could not be read as the game's
    const Open* core_of_ = nullptr;  // the last level read, kept while get() runs
    std::unique_ptr<formats::LevelCore> core_;
    const Open* bank_of_ = nullptr;  // and the last bank
    int bank_level_ = 0, bank_number_ = 0;
    std::unique_ptr<formats::SoundBank> bank_;
    std::size_t levels_read_ = 0;
};

}  // namespace rac::borrow
