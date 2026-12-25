#pragma once
// rac/net/screen_share.h - a member's screen shown to the others of a session (docs/screen-share.md): who shares, who watches, and
// the pictures' way, with no drawing (rac/screen/windows.h has the windows) and no way to read the screen (grab_vk.h, grab_gl.h).
//
//   - Nothing is shared until the player says so (offer()), and it ends when they say so. Everyone sees who shares; who shares sees
//     who watches. The screen is only read and coded while somebody watches.
//   - The pictures go through the session's host, encrypted with the rest of its traffic, as unreliable messages: nothing waits for
//     them. They are small ones (rac/screen/codec.h) in one of two sizes: kMain where both ways are direct, kSmall as soon as one of
//     them goes through a relay server, whose session as a whole is never asked for more than kRelayKbps.
//   - The rate goes down by itself when a watcher loses packets or their round trip grows: the game's own messages come first.
// Behind the capability engine.screen, not required: a member without it plays on and is not sent anything, and with a host without
// it available() stays false.
//
//   cfg.hello.capabilities: {kCapabilityScreen, 1, false}
//   auto screens = std::make_shared<ScreenFeed>();      // the game's, one for good: also the drawing thread's end
//   ScreenShare share(session, screens);
//   each frame, with the session's events: if (share.on_event(e)) continue;   share.update(now);
//   drawing thread:  if (screens->due(now)) screens->give(pixels, w, h, stride, now);    screens->picture(member)
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "../screen/codec.h"
#include "session.h"
#include "wire.h"

namespace rac::net {

inline constexpr uint8_t kScreenMain = 0, kScreenSmall = 1;
struct ScreenLayer {
    int area;       // pixels, about (the shape is the window's)
    int per_second;
    int kbps;       // at most
};
inline constexpr ScreenLayer kScreenLayers[2] = {{480 * 270, 15, 600}, {320 * 180, 6, 110}};
inline constexpr int kRelayKbps = 384;      // what a session's screens may ask of the relay server, all together
inline constexpr int kHostUploadKbps = 2500;  // what the host sends of the others' and its own screens
inline constexpr size_t kMaxWatched = 3;    // screens a member watches at once
inline constexpr size_t kMaxRelayedLegs = 8;  // ways through the relay a session's screens may use

struct ScreenPicture {
    int w = 0, h = 0;
    float aspect = 1;           // the shape to show it in
    std::vector<uint8_t> rgba;  // the first row the top
    uint64_t number = 0;        // another one each time, for good (a texture's name)
    uint64_t at = 0;            // when it was put together (update()'s clock)
};

// Between the session's thread and the one that draws: the screen read there on its way out, the others' on their way in. Every
// function may be called from any thread.
class ScreenFeed {
public:
    // the drawing thread, each frame: somebody watches and it is time for a picture. `now_us`: any steady clock, the same in give()
    bool due(uint64_t now_us) const;
    // the screen, or it made smaller already (large ones only cost time): RGBA or, `bgra`, BGRA; `upside_down`: the first row the
    // bottom one. It is copied. `aspect`: the shape it is shown in, 0: w / h
    void give(const uint8_t* pixels, int w, int h, int stride, uint64_t now_us, bool bgra = false, bool upside_down = false, float aspect = 0);
    std::shared_ptr<const ScreenPicture> picture(uint8_t member) const;  // the last one of a member watched, or none

private:
    friend class ScreenShare;
    struct Raw {
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        float aspect = 1;
        uint64_t at = 0;
    };
    mutable std::mutex lock_;
    std::condition_variable wake_;
    int per_second_ = 0;  // 0: nobody watches
    uint64_t next_ = 0;
    bool fresh_ = false;
    Raw raw_;
    uint64_t numbers_ = 0;
    std::map<uint8_t, std::shared_ptr<const ScreenPicture>> pictures_;
};

struct ScreenShared {  // a member that shares
    uint8_t member = kNoMember;
    std::vector<uint8_t> watchers;
};

struct ScreenStats {
    uint64_t pictures_sent = 0, bytes_sent = 0;  // this machine's own screen, by layer together
    uint64_t passed_on = 0;                      // the host's: bytes of screens sent to watchers
    uint64_t dropped = 0;                        // the host's: more than a member may send
    uint64_t refused = 0;                        // malformed, or from a member with no right to send it
};

class ScreenShare {
public:
    ScreenShare(Session& session, std::shared_ptr<ScreenFeed> feed);
    ~ScreenShare();
    ScreenShare(const ScreenShare&) = delete;
    ScreenShare& operator=(const ScreenShare&) = delete;

    bool available() const;          // the host has it too
    void offer(bool on);             // share this machine's screen, or stop
    bool offering() const { return offering_; }
    void watch(uint8_t member, bool on);
    bool watching(uint8_t member) const;
    const std::vector<ScreenShared>& shared() const { return shared_; }  // everyone who shares, as the host says
    const ScreenShared* shared_by(uint8_t member) const;
    int kbps() const;                // this machine's screen now, all it sends
    // the pictures of that member come through a relay, small ones (known once one came)
    bool small_pictures(uint8_t member) const;

    bool on_event(const SessionEvent& e);  // true when it was the share's own
    void update(uint64_t now_us);
    const ScreenStats& stats() const { return stats_; }
    bool coding() const;  // a screen given is still being coded (tests: their time stands still meanwhile)

    // whether a member's connection goes through a relay server now (the host's question). A test may answer
    std::function<bool(uint8_t)> relayed;

private:
    struct Want {  // what the host asks of a member that shares
        int kbps[2] = {0, 0};
        bool operator==(const Want&) const = default;
    };
    struct Guest {  // the host's: a member that has the share
        uint8_t member = kNoMember;
        std::vector<uint8_t> watches;
        bool offers = false;
        Want asked;
        double room = 0;   // bytes it may still send now
        double notes = 0;  // and messages
        uint64_t filled = 0;
    };
    struct Out {  // a layer of this machine's own screen: the session's thread's side
        int cap = 0;           // the host's word, kbit/s; 0: not wanted
        double rate = 0;       // now
        double room = 0;       // bytes that may leave now
        uint64_t filled = 0, raised = 0, lowered = 0, renewed = 0;
        std::deque<std::vector<uint8_t>> queue;
        size_t queued = 0;
    };
    struct Order {  // to the coder's thread, under lock_
        bool on = false;
        size_t bytes = 0;  // a picture's
        bool hold = false;  // the last one has not left yet
        bool all_anew = false;
        std::vector<std::pair<std::vector<uint8_t>, uint16_t>> wrong;
    };
    struct Seen {  // a member watched
        screen::Decoder decoder;
        uint8_t layer = 0;
        uint64_t since = 0;         // of this size
        uint64_t told = 0, counted = 0, shown = 0;
        uint64_t lost = 0, received = 0;  // when last counted
        uint8_t loss = 0;           // of 100, the last second
        double notes = 60;          // packets it takes now
        double pictures = 8;        // and new pictures
        int newest = -1;            // the last one taken up
        uint64_t filled = 0;
    };

    struct Route {  // the host's: whose screen goes to whom, and which size
        uint8_t from = 0, to = 0, layer = 0;
    };

    Guest* guest(uint8_t member);
    void host_take(uint8_t member, uint8_t what, uint8_t whom, bool on);
    void host_plan();
    void host_forget(uint8_t member);
    void say(uint8_t what, uint8_t whom, bool on);
    void state_changed();
    std::vector<uint8_t> state_body() const;
    bool read_state(Reader& r);
    void want(const Want& w);
    bool may_pass(Guest& g, size_t bytes);
    void pass_on(uint8_t from, uint8_t layer, const std::vector<uint8_t>& body);
    void take_picture(uint8_t from, uint8_t layer, const uint8_t* packet, size_t size);
    void take_report(Reader& r, uint8_t layer);
    void tell(uint8_t whom, Seen& s);
    void send_own();
    void drop(uint8_t member);
    bool slow(uint8_t member);
    void work();

    Session& session_;
    std::shared_ptr<ScreenFeed> feed_;
    uint64_t now_ = 0;
    bool offering_ = false, said_hello_ = false, host_has_it_ = false;
    std::vector<uint8_t> watches_;
    std::vector<ScreenShared> shared_;
    std::vector<Guest> guests_;  // the host's, itself the first
    std::vector<Route> routes_;
    uint64_t planned_ = 0;
    std::map<uint8_t, Seen> seen_;
    std::map<uint8_t, uint64_t> best_rtt_;
    std::array<Out, 2> out_;
    ScreenStats stats_;

    std::thread worker_;
    std::mutex lock_;  // orders_, made_, quit_ (feed_->lock_ is never taken inside it)
    std::array<Order, 2> orders_;
    std::array<std::vector<screen::Packets>, 2> made_;
    std::atomic<bool> quit_{false};
    bool busy_ = false;  // under the feed's lock
};

}  // namespace rac::net
