// rac::edit: the game's side of the editor's link (docs/editor.md, "The in-game edit mode").
//
// The game in edit mode (`--edit`) opens a Link, and once a host frame, outside its game frames, polls it: every whole line
// a client sent is handed to the game, which answers it (the protocol's JSON, its kinds of entity, are the game's: the
// link moves lines). The Clock is the edit mode's time: it starts paused, runs `step n` frames one a host frame, plays, or
// plays until a frame; the game asks it how many game frames to run this host frame and tells it how many ran.
//
// Nothing here runs unless the game opens a Link: a game in its normal runs is what it was.
#ifndef RAC_EDIT_EDIT_LINK_H
#define RAC_EDIT_EDIT_LINK_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rac::edit {

// The editor's link: one listening socket on 127.0.0.1 (never another address), its clients, their lines.
class Link {
public:
    Link() = default;
    ~Link();
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    // listen on 127.0.0.1:`port` (0: a free port the system picks; port() says which); false and `why` when it cannot
    bool open(std::uint16_t port, std::string& why);
    bool is_open() const { return listener_ >= 0; }
    bool polling_ = false;  // (in poll: the clients' list stays as it is)
    std::uint16_t port() const { return port_; }
    // the clients connected now
    int clients() const { return static_cast<int>(clients_.size()); }

    // accept the clients waiting, read what they sent, and hand each whole line (without its '\n') to `on_line`, with the
    // client's id; what it returns is sent back as a line to that client (an empty string: nothing). Never blocks.
    void poll(const std::function<std::string(int client, const std::string& line)>& on_line);
    // a line to every client (an event)
    void broadcast(const std::string& line);
    // a line to one client; false when it is gone
    bool send(int client, const std::string& line);
    void close();

private:
    struct Client {
        int fd = -1;
        int id = 0;
        std::string in;
    };
    bool write_all(int fd, const std::string& s);
    int listener_ = -1;
    std::uint16_t port_ = 0;
    int next_id_ = 1;
    std::vector<Client> clients_;
};

// The edit mode's clock. Paused at the start; step(n): n game frames, one a host frame, then paused; play(): every frame
// the game would run; play_until(f): until the game's frame f, then paused.
class Clock {
public:
    explicit Clock(bool start_paused = true) : paused_(start_paused) {}
    void pause() { paused_ = true; pending_ = 0; until_ = 0; }
    void step(std::uint64_t n) { paused_ = true; pending_ += n; until_ = 0; }
    void play() { paused_ = false; pending_ = 0; until_ = 0; }
    void play_until(std::uint64_t frame) { paused_ = false; pending_ = 0; until_ = frame; }

    // the game frames to run this host frame when the game would run `wanted`, its frame now `frame`
    int steps(int wanted, std::uint64_t frame) const;
    // `ran` game frames ran, the game's frame now `frame`; true when this made the clock stop (a step's or a play_until's
    // end): the game says so to the editor (its "paused" event)
    bool ran(int ran, std::uint64_t frame);
    // held: no game frame runs this host frame (the game keeps drawing)
    bool held(std::uint64_t frame) const { return steps(1, frame) == 0; }
    bool paused() const { return paused_; }
    std::uint64_t pending() const { return pending_; }

private:
    bool paused_;
    std::uint64_t pending_ = 0;
    std::uint64_t until_ = 0;  // (0: none)
};

}  // namespace rac::edit

#endif
