#pragma once
// rac/mods/menu.h — the Mods page without its picture (docs/mods-menu.md): each mod's row (its name, On / Off or why not), the help
// under the rows, the window over a long list, and the second press that turns on a mod with code. The game draws it with its
// own menu's widgets and gives the presses. From rac1-native-game's src/game/enhance/mods_menu.cpp (dev 447ec65a).
//
// The texts are UTF-8 with their accents; a game whose font has none passes them through ascii() (rac1's words, letter for letter).

#include <string>
#include <string_view>

namespace rac::mods {

class Library;

enum class Lang { kEn, kFr, kDe, kEs, kIt };
// The games' own language byte: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian; any other English
Lang lang_of_game(int code);

enum class Word {
    kTitle, kOptionsHelp, kOn, kOff, kOnNext, kOffNext, kBroken, kBy, kVersion, kNextStart, kBrokenHelp, kNotice, kSetup, kCode, kConfirm,
    kConfirmHelp, kOtherGame, kNeedsGame, kCount
};
const char* word(Word w, Lang lang);
// Without accents, for a font of plain ASCII: a letter with an accent its letter, German's as two (ae, oe, ue, ss), ¿ and ¡ left out
std::string ascii(std::string_view utf8);

// A mod as its row shows it (Mod's fields, library.h)
struct Item {
    std::string_view folder, name, author, version, description, error, wait, run_error;
    bool code = false, enabled = false, active = false;
    bool other_game = false;  // `error` is that it is another game's
    bool needs_game = false;  // `wait` is that another game (its disc) is missing, not a build
};
// The mods the page is over
class Source {
public:
    virtual ~Source() = default;
    virtual int count() const = 0;
    virtual Item item(int i) const = 0;
    virtual void set_enabled(int i, bool on) = 0;
};
class LibrarySource final : public Source {
public:
    explicit LibrarySource(Library& l) : library_(l) {}
    int count() const override;
    Item item(int i) const override;
    void set_enabled(int i, bool on) override;

private:
    Library& library_;
};

enum class RowState { kNone, kOn, kOff, kOnNext, kOffNext, kSetup, kBroken, kConfirm, kNeedsGame };

class Menu {
public:
    // `rows`: how many the page shows at once. `safe`: a mod's own text made fit for the game's font (null: as it is)
    Menu(Source& source, int rows, std::string (*safe)(std::string_view) = nullptr) : source_(source), rows_(rows), safe_(safe) {}

    // What a page being shown keeps (a game with a menu per player stores one each)
    struct State {
        int top = 0;       // the first mod the window shows
        int confirm = -1;  // the mod with code whose turning on waits for its second press, -1 none
        int last = 0;      // the selected row at the last frame
    };
    const State& state() const { return state_; }
    void set_state(const State& s) { state_ = s; }
    void open() { state_ = {}; }  // (the page made again)

    int top() const { return state_.top; }
    // By the mod's number, not the window's row
    RowState row_state(int i) const;
    std::string name(int i) const;
    std::string value(int i, Lang lang) const;  // UTF-8; "" for no mod
    std::string help(int i, Lang lang) const;

    // Cross, left or right on mod `i`: switched (it applies at the next start); one with code asks first
    void step(int i);
    // The frame's presses with the window's selected row `selected`, before a step: up or down drop a confirmation and, past the
    // window's end, move it. True when it moved (the game's cursor sound)
    bool scroll(bool up, bool down, int selected);
    void drop_confirm() { state_.confirm = -1; }

private:
    std::string safe(std::string_view s) const { return safe_ != nullptr ? safe_(s) : std::string(s); }
    bool there(int i) const { return i >= 0 && i < source_.count(); }
    Source& source_;
    int rows_;
    std::string (*safe_)(std::string_view);
    State state_;
};

// "Mods on: 2", for the title and the pause menu while mods are on
std::string notice(std::size_t active, Lang lang);

}  // namespace rac::mods
