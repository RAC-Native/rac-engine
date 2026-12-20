#pragma once
// Shared multiplayer page state. Owned by a local view, never by the session or the simulation.
// See docs/mp-ui.md for the thread boundary and the game's part in drawing and joining.
#include <rac/net/chat.h>
#include <rac/net/game_lobby.h>
#include <rac/net/text_pad.h>

#include <array>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rac::ui::mp {

struct Selection {
    int index = 0, top = 0;
    void select(int wanted, int count, int visible);
    void move(int delta, int count, int visible);
};

enum class Tab { kOnline, kLan, kRecent };
enum class Column { kName, kMode, kMap, kPlayers, kPing };
enum class State { kRows, kSearching, kEmpty, kOffline, kError };
enum class Block { kNone, kBuild, kFull, kClosed };
enum class Route { kListed, kAddress, kCode };

struct Game {
    Route route = Route::kListed;
    // The argument of join_listed, join_address or join_code. Never derive it from a visible name.
    std::string target, name, mode, map, build;
    int players = 0, capacity = 0;
    std::optional<uint64_t> ping_ms;
    bool playing = false, password = false, relay = false;
    Block block = Block::kNone;
};
struct Local {
    net::LanServer server;
    std::string name, tag;  // the game's interpretation of the announcement
};
struct Recent {
    std::string label, target;
    bool code = false;
};
struct Filter {
    std::string mode;
    bool joinable_only = false;
    std::optional<Column> sort;  // unset keeps discovery order, newest first in Recent
};

class Browser {
public:
    void tab(Tab tab);
    Tab tab() const { return tab_; }
    void cycle(int direction);
    void refresh(const net::DirectoryView& online, const std::vector<Local>& lan, const std::vector<Recent>& recent,
                 int visible, const Filter& filter = {});
    void move(int delta);
    void select(int index);
    const Game* current() const;
    const std::vector<Game>& rows() const { return rows_; }
    int top() const { return cursor().top; }
    int index() const { return cursor().index; }
    State state() const { return state_; }
    std::string problem;
private:
    struct Cursor : Selection {
        Route route = Route::kListed;
        std::string target;
    };
    Cursor& cursor() { return cursors_[static_cast<size_t>(tab_)]; }
    const Cursor& cursor() const { return cursors_[static_cast<size_t>(tab_)]; }
    std::array<Cursor, 3> cursors_{};
    std::vector<Game> rows_;
    Tab tab_ = Tab::kOnline;
    int visible_ = 1;
    State state_ = State::kSearching;
};

struct Player {
    net::LobbyRow row;
    bool couch = false;
    bool kickable = false;
};
struct Room {
    std::vector<Player> players;
    int free = 0;
    bool can_start = false;
    std::string archive_server;  // empty when the host has not opted in
    void refresh(const std::vector<net::LobbyRow>& rows, int capacity, bool host, std::string server = {});
    bool confirm_kick(uint8_t member) const;
};

enum class Channel { kPlayer, kSystem, kServer };
struct Message {
    net::ChatLine line;
    Channel channel = Channel::kPlayer;
};
struct Line {
    std::string text;
    uint64_t serial;
    uint8_t member;
    Channel channel;
    bool continuation;
};
using Measure = std::function<float(std::string_view)>;
class ChatPane {
public:
    // Feed only new messages. Sequence numbers are local so system notices can interleave with chat.
    void append(Message message);
    void open(bool on);
    void scroll(int lines);  // positive goes back in history
    bool unread() const { return unread_; }
    float opacity(uint64_t now_us) const;
    float slide(uint64_t now_us) const;
    std::vector<Line> lines(float width, float indent, int visible, const Measure& measure);
private:
    std::deque<Message> messages_;
    uint64_t serial_ = 0;
    int offset_ = 0;
    bool open_ = false, unread_ = false;
    std::optional<std::pair<uint64_t, size_t>> anchor_;
};

class Keyboard {
public:
    enum class Field { kCode, kAddress, kName, kChat };
    Keyboard(Field field, std::string text, size_t max_bytes);
    const std::string& text() const { return value_; }
    size_t caret() const { return caret_; }  // byte offset at a character boundary
    int row() const { return row_; }
    int column() const { return column_; }
    const std::vector<std::vector<std::string>>& keys() const { return keys_; }
    void layer(int direction);
    void move(int dx, int dy);
    void seek(int direction);
    bool press();
    bool insert(std::string_view utf8);
    void erase();
    bool complete() const;
private:
    Field field_;
    size_t limit_, caret_ = 0;
    std::string value_;
    int layer_ = 0, row_ = 0, column_ = 0;
    std::vector<std::vector<std::string>> keys_;
};

struct Toast {
    std::string text;
    uint64_t until_us;
};
class Toasts {
public:
    void push(std::string text, uint64_t now_us, uint64_t duration_us);
    const std::deque<Toast>& visible(uint64_t now_us);
private:
    std::deque<Toast> queue_;
};

// Canvas coordinates and semantic colours only. Each game supplies its own font encoding, art and sounds.
struct Box { float x, y, w, h; };
enum class Ink { kText, kFocus, kMuted, kSystem, kPlayer1, kPlayer2, kPlayer3, kPlayer4 };
enum class Cue { kMove, kOpen, kBack, kError };
class Painter {
public:
    virtual ~Painter() = default;
    virtual void panel(Box bounds) = 0;
    virtual void title(Box bounds, std::string_view title) = 0;
    virtual float measure(std::string_view text) const = 0;
    virtual void text(Box bounds, std::string_view text, Ink ink) = 0;
    virtual void highlight(Box bounds) = 0;
    virtual void icon(Box bounds, int id, Ink ink) = 0;
    virtual void legend(Box bounds, int action, std::string_view caption) = 0;
    virtual void sound(Cue cue) = 0;
};

}  // namespace rac::ui::mp
