#pragma once
// rac/pad/choose.h — which gamepad each player plays with. Host code, not a port: the PS2 had one pad per port, a PC has
// whatever is connected (a DualSense, an Xbox pad left on, a virtual pad of a driver), so the games choose.
//
// Why (2026-12-15, Daino): with two pads connected the games took one on their own (rac3 the first joystick GLFW lists,
// Deadlocked the first added, rac1 and rac2 every pad merged) and the settings only switched between the keyboard and "the
// gamepad"; in a split screen which pad was whose was hard to see and to change. All four games had the problem, so the
// choice is the engine's and each game shows it in its own menus (docs/pad-choose.md).
//
// The rules:
// - Each local player (1 .. kMaxPlayers) has a Choice, kept between runs (save / load: a few text lines, the game writes
//   them where it keeps its controls):
//     Auto   the default. Player 1: every pad no other player has, merged (a pad counts once it has moved from what it read
//            when first seen: a wheel's pedal or a drifting stick does not hold an input for ever, rac1 issue #98); the one
//            pressed last leads (its vibration, its button labels). Players 2..n: the next pad nobody has, in the order
//            they were connected, kept while it stays connected. Unplugged, the player waits for a pad connected after that
//            (the pads present then are player 1's): plugged in again, it comes back to the same player.
//     Pad    one pad, by its GUID and its place among the pads with that GUID (two DualSenses have the same GUID: the
//            first connected is 0; a pad keeps its place while connected, and one connected again takes the first place
//            free: unplugging the first of two does not make the second the first, so two players' choices do not swap). Only that pad drives the player. While it is not connected player 1 falls back to
//            Auto (one player is never left without a pad), the others wait for it; it is taken again when it comes back.
//     None   no gamepad (the keyboard only, or nothing): the game decides what else that player reads.
// - "Press a button to choose" (listen): the next pad pressed becomes the player's Pad. A player that had that pad gets
//   the listener's old choice (a swap). The press that chose is not the game's: the pad is muted until it is let go.
// - A pad chosen by one player is nobody else's, Auto or not.
//
// The game gives the pads present every frame in one layout (GLFW's gamepad state; an SDL game maps its own to it):
//   buttons: 0 A/Cross 1 B/Circle 2 X/Square 3 Y/Triangle 4 LB/L1 5 RB/R1 6 Back/Select 7 Start 8 Guide 9 LS/L3
//            10 RS/R3 11 Up 12 Right 13 Down 14 Left
//   axes:    0 left x 1 left y 2 right x 3 right y (-1 .. 1) 4 left trigger 5 right trigger (-1 released .. 1 pulled)
// and a handle of its own for each (GLFW's joystick slot, SDL's joystick id): the handle names the pad as long as it is
// connected. One thread (the game's input thread) calls everything here.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac::pad {

constexpr int kMaxPlayers = 4;
constexpr int kButtons = 15;
constexpr int kAxes = 6;

// a gamepad present now, as the game read it this frame
struct Present {
    int handle = -1;   // the game's own name for it while connected (GLFW slot, SDL id)
    std::string guid;  // its model (GLFW's or SDL's GUID string: bus, vendor, product, version)
    std::string name;  // as the system names it ("DualSense Wireless Controller", "Xbox Controller")
    bool buttons[kButtons]{};
    float axes[kAxes]{};
};

struct Choice {
    enum class Kind : uint8_t { kAuto, kPad, kNone };
    Kind kind = Kind::kAuto;
    std::string guid;  // kPad: the pad's GUID,
    int nth = 0;       //       its place among the pads with that GUID,
    std::string name;  //       and its name when chosen (shown while it is away)
    bool operator==(const Choice& o) const { return kind == o.kind && (kind != Kind::kPad || (guid == o.guid && nth == o.nth)); }
};

// a row of the game's menu: one pad present
struct Entry {
    int handle = -1;
    std::string guid;
    int nth = 0;
    std::string name;   // the system's name
    std::string label;  // short, numbered when two have the same short name ("DualSense", "Xbox 2"): at most 14 letters
    int player = 0;     // the player that has it now (0 nobody)
};

// a pad's short name, from the system's ("DualSense Wireless Controller" -> "DualSense"; at most 14 letters)
std::string short_name(const std::string& name);

class Chooser {
public:
    Chooser() {
        lead_.fill(-1);
        dealt_.fill(-1);
    }
    // the local players playing now (1 .. kMaxPlayers; a split screen's count)
    void set_players(int n);
    int players() const { return players_; }

    // once a frame, before the game reads any pad: every gamepad present (in any order)
    void update(const std::vector<Present>& pads);

    // the pads player `player` (1..) reads this frame (handles; merged when more than one), and the one that leads (-1 none)
    const std::vector<int>& pads(int player) const;
    int lead(int player) const;
    // a pad whose press chose it (listen): its input is not the game's until all of it is let go
    bool muted(int handle) const;

    Choice choice(int player) const;
    void set_choice(int player, const Choice& c);
    // the choice after `player`'s in the menu's order (dir +1 / -1): Auto, each pad present (the list's order), the chosen
    // pad when it is away, None when `with_none`
    Choice step(int player, int dir, bool with_none = false) const;
    // the choice as the menu shows it: "" for Auto and None (the game's own words), else the pad's label (its name when away)
    std::string label(const Choice& c) const;
    // the chosen pad is connected (Auto and None: true)
    bool present(const Choice& c) const;

    // "press a button": `player` takes the next pad pressed (within `frames` frames; 0 stops)
    void listen(int player, int frames = 600);
    int listening() const { return listen_player_; }
    // the last listen's end, once: 0 none (or still listening), 1 a pad taken, 2 no press in time
    int listen_result();

    // the pads present, in the order they were connected
    std::vector<Entry> list() const;

    // the choices as text ("player 1 pad <guid> <nth> <name>" / "player 2 auto" / "player 3 none", one a line), and back
    // (unknown lines ignored; players not named: Auto)
    std::string save() const;
    void load(const std::string& text);
    // grows at each change of a choice (the game writes its file when it moved)
    uint32_t revision() const { return revision_; }

private:
    struct Seen {
        int handle = -1;
        std::string guid, name;
        int nth = 0;
        uint64_t order = 0;     // when it was first seen (the list's order)
        float first[kAxes]{};   // its axes when first seen
        bool active = false;    // moved from them since
        bool muted = false;     // pressed to choose: not the game's until let go
        bool held = false;      // holds something now
        bool was_held = false;  // held last frame
        uint64_t pressed = 0;   // the frame it was last pressed at (0 never)
    };
    const Seen* find(const Choice& c) const;
    void deal();

    int players_ = 1;
    std::array<Choice, kMaxPlayers + 1> choice_{};
    std::array<std::vector<int>, kMaxPlayers + 1> pads_{};
    std::array<int, kMaxPlayers + 1> lead_{};
    std::array<int, kMaxPlayers + 1> dealt_{};  // Auto players 2..: the pad given (handle; -1 none)
    // Auto players 2..: their pad was unplugged, when (order_ then). They wait for a pad connected after that: a pad present
    // then is player 1's (Auto merges them all), taking it would take it from player 1
    std::array<bool, kMaxPlayers + 1> lost_{};
    std::array<uint64_t, kMaxPlayers + 1> lost_order_{};
    std::vector<Seen> seen_;
    uint64_t frame_ = 0, order_ = 0;
    int listen_player_ = 0, listen_left_ = 0, listen_result_ = 0;
    uint32_t revision_ = 0;
};

}  // namespace rac::pad
