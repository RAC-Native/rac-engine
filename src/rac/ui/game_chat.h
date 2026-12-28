#pragma once
// rac/ui/game_chat.h - the game chat: the players of a session as tiles beside the game, with their screens in them, and what the
// player does with them (docs/game-chat.md). The same for every game; no drawing, no text and no network of its own: it goes over a
// net::ScreenShare, and says where the game's picture, the menus and each tile are. A game draws them its own way.
//
// One per window, on one thread, the one with the session's lock when it calls update(). What the player chooses is kept and done by
// the next update(), so that a menu needs no lock. The thread that draws is given a copy of view().
//
//   GameChat chat;                          chat.set_settings(line_of_the_settings_file);
//   each frame:   chat.update(people, share.get(), now);                 // null: no session
//                 chat.lay(448 * aspect, 448, window_rows, 16.0f / 9);   // the canvas; the window's height in pixels
//   its menu:     chat.open(true);  chat.move(dx, dy);  chat.press();    // or chat.act(item) from a mouse or another navigation
//   draw:         const auto& v = chat.view();   v.game: the game's picture; v.page: the menus; v.tiles[i].box ..
//   to keep:      if (chat.settings_changed()) write(chat.settings());
#include <rac/net/screen_share.h>
#include <rac/screen/windows.h>
#include <rac/ui/mp.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rac::ui::mp {

// Where the tiles are while a game is played
enum class ChatLayout : uint8_t {
    kBeside,  // in a strip beside the game's picture, which gets smaller to leave it room and keeps its shape
    kOver,    // the game as large as ever; the screens watched in windows over it, each where the player puts it
    kHidden,  // nothing but the game: the tiles are there while a menu is open
};
enum class ChatSide : uint8_t { kBottom, kRight, kLeft };

struct ChatPerson {  // who is in the session, as the game knows them. Those who share a machine: the first of them
    uint8_t member = net::kNoMember;
    int colour = 0;  // 0 .. 3
    std::string name;
    bool self = false, host = false, relay = false;
    bool removable = false;  // this player may send them away
    std::optional<uint64_t> ping_ms;
};

// What can be done. Those marked (game) are the game's to carry out: act() and press() give them back
enum class ChatAct : uint8_t {
    kNone,
    kShare,         // this machine's screen, on or off
    kShareQuality,  // how good, at most
    kShareSmooth,   // 60 pictures a second where the quality has them
    kWatchQuality,  // the others', at most
    kWatchAll,      // whoever shares is watched by itself
    kLayout,        // ChatLayout
    kSide,          // ChatSide
    kText,          // (game) the written chat's editor
    kWatch,         // that player's screen, on or off
    kLarge,         // it takes the game's place, and the game goes in this player's own tile; again: back
    kQuality,       // that screen's alone: as the others', or one of its own
    kPlace,         // (game) its window moved with the pad: only with ChatLayout::kOver
    kRemove,        // (game) that player sent away: ask first
};
struct ChatItem {
    ChatAct act = ChatAct::kNone;
    uint8_t member = net::kNoMember;  // whose, for a tile's
    bool operator==(const ChatItem&) const = default;
};

struct ChatTile {
    ChatPerson who;
    Box box{};              // on the canvas; w 0: not shown now
    Box picture{};          // the screen's, inside it, its own shape kept
    bool shares = false;
    bool watched = false;   // the picture is ScreenFeed::picture(who.member); none yet: it is on its way
    bool large = false;     // it has the game's place (box is that)
    bool game = false;      // the game's picture is in it (this player's own, while another is large)
    int watchers = 0;       // of its screen
    float aspect = 16.0f / 9;
    net::ScreenQuality gives = net::ScreenQuality::kAuto;            // what they share at most
    std::optional<net::ScreenQuality> takes;                        // this player's choice for it alone
    net::ScreenFlow flow;                                           // what goes, or comes, now
    std::string said;       // their last words, while they are fresh
    float said_opacity = 0;
};

struct ChatView {
    bool session = false;    // somebody to be with
    bool available = false;  // screens can be shared
    bool open = false;       // the menu is
    float shown = 0;         // the strip, 0 .. 1: it slides in and out
    bool over = false;       // the strip is drawn over the game's picture, which stays as large
    bool windows = false;    // the screens watched are in windows() now: their tiles' boxes are those
    Box canvas{};
    Box game{};              // the game's picture, its shape kept: the canvas, unless the strip is beside it
    Box page{};              // room for the menus: all that the strip leaves, whatever its shape
    Box strip{};             // the tiles' place. w 0: none
    std::vector<ChatTile> tiles;  // this player's first, then the others in the session's order
    ChatItem focus;
};

class GameChat {
public:
    struct Settings {
        ChatLayout layout = ChatLayout::kBeside;
        ChatSide side = ChatSide::kRight;  // (upright, a 4:3 menu keeps its size beside it on a wide screen)
        int size = 24;  // a row's height, of 100 of the canvas's; a column's tiles are as large
        bool watch_all = false;
        net::ScreenQuality share = net::ScreenQuality::kAuto, watch = net::ScreenQuality::kAuto;
        bool smooth = false;
        int upload_kbps = net::kHostUploadKbps;  // a host's
        bool operator==(const Settings&) const = default;
    };
    static constexpr int kSmallest = 16, kLargest = 40;

    // ---- each frame ----
    void update(const std::vector<ChatPerson>& people, net::ScreenShare* share, uint64_t now_us);
    // `aspect`: the game's picture's. `feed`: the pictures' shapes
    void lay(float width, float height, int window_rows, float aspect, const net::ScreenFeed* feed = nullptr);
    const ChatView& view() const { return view_; }
    void say(uint8_t member, std::string text, uint64_t now_us);  // a line of the written chat, for its author's tile
    bool take_news(std::string& name);                            // a player who has begun to share, once each

    // ---- the player ----
    void open(bool on);
    bool is_open() const { return view_.open; }
    void accompany(bool on) { beside_ = on; }           // a multiplayer page of the game's is open: the tiles are beside it
    std::vector<ChatItem> bar() const;                  // this player's own choices, in order
    std::vector<ChatItem> choices(uint8_t member) const;  // a tile's, in order
    ChatItem focus() const { return view_.focus; }
    void focus(ChatItem item);                          // (a mouse on it)
    void move(int dx, int dy);                          // the bar, then a row per player with something to choose
    std::optional<ChatItem> press(int step = 1) { return act(view_.focus, step); }
    // done by the next update(); a choice with values goes on by `step`. What is given back is the game's to do
    std::optional<ChatItem> act(ChatItem item, int step = 1);
    int large() const { return large_; }                // the member whose screen has the game's place, or -1

    // ---- its choices ----
    const Settings& settings_now() const { return settings_; }
    void set(const Settings& s);
    std::string settings() const;                       // one line, for the game's settings file
    void set_settings(std::string_view line);           // what it does not know stays as it is
    bool settings_changed();                            // since the last call

    screen::Windows& windows() { return windows_; }     // ChatLayout::kOver's: the mouse, the pad, their places (layout())
    const screen::Windows& windows() const { return windows_; }

private:
    struct Said {
        std::string text;
        uint64_t at = 0;
    };
    struct Kept {  // of a member, while they are here
        uint8_t member = 0;
        bool shares = false;
        bool put_away = false;  // closed by the player: not watched by itself again before they share anew
        std::optional<net::ScreenQuality> takes;
        Said said;
    };
    Kept& kept(uint8_t member);
    const Kept* find(uint8_t member) const;
    ChatTile* tile(uint8_t member);
    const ChatTile* tile(uint8_t member) const;
    std::vector<ChatItem> all() const;
    void check_focus();
    void lay_strip(const net::ScreenFeed* feed);
    bool wants_strip() const;

    Settings settings_, told_;
    ChatView view_;
    std::vector<Kept> kept_;
    std::vector<std::pair<uint8_t, bool>> asked_;  // watch or not, for the next update()
    std::optional<bool> offer_;
    std::vector<uint8_t> chosen_;                  // members whose `takes` is to be told
    std::vector<std::string> news_;
    std::vector<std::pair<uint8_t, int>> rows_;    // of the window, by member: for the next update()
    screen::Windows windows_;
    int large_ = -1;
    bool smooth_can_ = false, beside_ = false;
    uint64_t now_ = 0;
};

}  // namespace rac::ui::mp
