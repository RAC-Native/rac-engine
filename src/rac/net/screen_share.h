#pragma once
// rac/net/screen_share.h - a member's screen shown to the others of a session (docs/screen-share.md): who shares, who watches, and
// the pictures' way, with no drawing (rac/screen/windows.h has the windows) and no way to read the screen (grab_vk.h, grab_gl.h).
//
//   - Nothing is shared until the player says so (offer()), and it ends when they say so. Everyone sees who shares; who shares sees
//     who watches. The screen is only read and coded while somebody watches.
//   - Both sides choose how good it is (ScreenQuality): who shares the most they give (share_as), who watches the most they take
//     (watch_as), for all or for one member. What goes is the lower of the two. kAuto follows the window's size and what the
//     machine and the line can do.
//   - The pictures go through the session's host, encrypted with the rest of its traffic, as unreliable messages: nothing waits for
//     them. As soon as one of the two ways goes through a relay server they are small ones, and the session as a whole never asks
//     the relay for more than kRelayKbps, whatever was chosen.
//   - The rate goes down by itself when a watcher loses packets or their round trip grows: the game's own messages come first. The
//     picture then gets smaller before it gets coarse.
// Behind the capability engine.screen, not required: a member without it plays on and is not sent anything, and with a host without
// it available() stays false. A member with the first version of it (engine 0.1.29) has its two sizes and no choice.
//
//   cfg.hello.capabilities: {kCapabilityScreen, 1, false}
//   auto screens = std::make_shared<ScreenFeed>();      // the game's, one for good: also the drawing thread's end
//   ScreenShare share(session, screens);
//   each frame, with the session's events: if (share.on_event(e)) continue;   share.update(now);
//   drawing thread:  if (screens->size(w, h, tw, th) && screens->claim(now)) ..the screen on its way, made tw x th..
//                    ..when it has come..  screens->give(pixels, tw, th, stride, now);      screens->picture(member)
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <vector>

#include "../screen/codec.h"
#include "session.h"
#include "wire.h"

namespace rac::net {

enum class ScreenQuality : uint8_t { kAuto = 0, kSaver, kLow, kMedium, kHigh, kBest };
inline constexpr int kScreenQualities = 6;
const char* screen_quality_name(ScreenQuality q);              // "auto", "saver" ..: a settings file's word
ScreenQuality screen_quality_from(std::string_view name);      // kAuto when it is none

// A layer: one coding of a screen, for all who watch it at that quality. The first two are the first version's
inline constexpr uint8_t kScreenMain = 0, kScreenSmall = 1, kScreenLow = 2, kScreenMedium = 3, kScreenHigh = 4, kScreenBest = 5, kScreenRelayed = 6,
                         kScreenSaver = 7;
inline constexpr size_t kScreenLayerCount = 8;
struct ScreenLayer {
    int area;       // pixels at most, about (the shape is the window's)
    int rows;       // the same as a 16:9 picture's height
    int per_second;
    int kbps;       // at most
    int least;      // a rate goes no lower
    bool smooth;    // twice as often, and half as much again, when who shares wants it so
};
inline constexpr ScreenLayer kScreenLayers[kScreenLayerCount] = {
    {480 * 270, 270, 15, 600, 90, false},  {320 * 180, 180, 6, 110, 40, false},    {480 * 270, 270, 30, 900, 120, false},   {640 * 360, 360, 30, 1500, 180, true},
    {960 * 540, 540, 30, 3000, 250, true}, {1280 * 720, 720, 30, 6000, 400, true}, {480 * 270, 270, 10, 384, 40, false},    {320 * 180, 180, 15, 250, 60, false},
};
inline constexpr int kRelayKbps = 384;      // what a session's screens may ask of the relay server, all together
inline constexpr int kHostUploadKbps = 8000;  // what the host sends over the internet of the others' and its own screens (upload_limit)
inline constexpr size_t kMaxWatched = 3;    // screens a member watches at once
inline constexpr size_t kMaxRelayedLegs = 8;  // ways through the relay a session's screens may use
inline constexpr size_t kMaxCodedLayers = 2;  // of one screen for those near, at once: a third quality is given the lower one's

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
    // the same, and that picture is on its way: false until the next one's time. For a reader whose pictures come some frames later
    bool claim(uint64_t now_us);
    // the size worth reading of a screen w x h now, the coder's own: a picture given at it is not scaled again. false: none
    bool size(int w, int h, int& out_w, int& out_h) const;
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
        bool bgra = false;
    };
    mutable std::mutex lock_;
    std::condition_variable wake_;
    int per_second_ = 0;  // 0: nobody watches
    int area_ = 0;        // of the largest picture made of it now
    bool claimed_ = false;
    uint64_t next_ = 0;
    bool fresh_ = false;
    Raw raw_;
    uint64_t numbers_ = 0;
    std::map<uint8_t, std::shared_ptr<const ScreenPicture>> pictures_;
};

struct ScreenShared {  // a member that shares
    uint8_t member = kNoMember;
    std::vector<uint8_t> watchers;
    ScreenQuality most = ScreenQuality::kLow;  // what they give at most
    bool smooth = false;
    bool adjustable = false;  // false: the first version's, which has no choice
};

// a screen on its way, over the last second
struct ScreenFlow {
    ScreenQuality quality = ScreenQuality::kAuto;  // the layer it goes in (kAuto: nothing goes; a relayed one is kLow)
    int w = 0, h = 0;
    int per_second = 0;
    int kbps = 0;
    int loss = 0;          // of 100 packets
    double ms = 0;         // what a picture takes this machine, on a thread of its own
    bool relayed = false;  // through a relay: small, whatever was chosen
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

    // ---- how good (any time: before a screen is shared or watched, or while it is) ----
    void share_as(ScreenQuality most, bool smooth = false);  // this machine's screen, at most. kAuto: kHigh, or what its processor can do
    ScreenQuality shared_as() const { return most_; }
    bool shared_smooth() const { return smooth_; }
    void watch_as(ScreenQuality most);                       // the others', at most
    ScreenQuality watched_as() const { return take_; }
    void watch_as(uint8_t member, std::optional<ScreenQuality> most);  // that member's alone; none: as the others'. Kept while they are here
    std::optional<ScreenQuality> watched_as(uint8_t member) const;
    // how many of the display's rows that member's picture covers now: what kAuto goes by
    void shown(uint8_t member, int rows);
    void upload_limit(int kbps);     // the host's: what it sends over the internet of everyone's screens (not on its own network)
    bool adjustable() const { return session_.is_host() || host_version_ >= 2; }  // false: the host has the first version, which has no choice
    ScreenFlow sending() const;      // this machine's screen, its best layer now
    ScreenFlow coming(uint8_t member) const;  // a watched one's

    // the pictures of that member come through a relay, small ones (known once one came)
    bool small_pictures(uint8_t member) const;

    bool on_event(const SessionEvent& e);  // true when it was the share's own
    void update(uint64_t now_us);
    const ScreenStats& stats() const { return stats_; }
    bool coding() const;  // a screen given is still being coded, or one that came decoded (tests: their time stands still meanwhile)

    // whether a member's connection goes through a relay server now, or stays on this machine's own network (the host's questions, and
    // the second one that shares asks of its host). A test may answer
    std::function<bool(uint8_t)> relayed, local;

private:
    struct Want {  // what the host asks of a member that shares
        std::array<int, kScreenLayerCount> kbps{};
        bool operator==(const Want&) const = default;
    };
    struct Say {  // a kSay's words
        uint8_t whom = 0;
        bool on = false;
        uint8_t version = 1;
        ScreenQuality quality = ScreenQuality::kLow;
        bool smooth = false;
    };
    struct Watch {
        uint8_t whom = kNoMember;
        ScreenQuality most = ScreenQuality::kLow;
    };
    struct Guest {  // the host's: a member that has the share
        uint8_t member = kNoMember;
        uint8_t version = 1;
        std::vector<Watch> watches;
        bool offers = false;
        ScreenQuality most = ScreenQuality::kLow;
        bool smooth = false;
        Want asked;
        double room = 0;   // bytes it may still send now
        double notes = 0;  // and messages
        uint64_t filled = 0;
        const Watch* watch(uint8_t whom) const;
    };
    struct Out {  // a layer of this machine's own screen: the session's thread's side
        int cap = 0;           // the host's word, kbit/s; 0: not wanted
        double rate = 0;       // now
        double room = 0;       // bytes that may leave now
        uint64_t filled = 0, raised = 0, lowered = 0, renewed = 0, sized = 0;
        bool sure = false;     // it has met its line's limit: it rises slowly from now on
        int area = 0;          // of the pictures now
        int loss = 0;
        std::deque<std::vector<uint8_t>> queue;
        size_t queued = 0;
        uint64_t bytes = 0, pictures = 0;             // since `counted`
        int kbps = 0, per_second = 0;                 // the last second's
    };
    struct Order {  // to the coder's thread, under lock_
        bool on = false;
        size_t bytes = 0;  // a picture's
        int area = 0;
        int per_second = 1;
        bool hold = false;  // the last one has not left yet
        bool all_anew = false;
        std::vector<std::pair<std::vector<uint8_t>, uint16_t>> wrong;
        double ms = 0;      // the coder's word: what a picture took, and its size
        int w = 0, h = 0;
    };
    struct Reading {  // a member's pictures being put together, on the reader's thread: under read_lock_, but for `decoder`, its own
        uint8_t member = 0;
        std::atomic<bool> closed{false};
        std::deque<std::vector<uint8_t>> packets;
        screen::Decoder decoder;
        bool busy = false;
        bool any = false;
        uint16_t frame = 0;
        std::vector<uint8_t> bits;
        int wrong = 0;
        uint64_t lost = 0, received = 0, pictures = 0;
        int w = 0, h = 0;
        double ms = 0;
    };
    struct Seen {  // a member watched
        std::shared_ptr<Reading> reading;
        uint8_t layer = 0;
        uint64_t since = 0;         // of this size
        uint64_t told = 0, counted = 0, shown = 0;
        uint64_t lost = 0, received = 0, pictures = 0;  // when last counted
        uint64_t pictures_seen = 0;
        uint8_t loss = 0;           // of 100, the last second
        double notes = 60;          // packets it takes now
        double shows = 8;           // and new pictures
        int newest = -1;            // the last one taken up
        uint64_t filled = 0;
        uint64_t bytes = 0;         // since `counted`
        int kbps = 0, per_second = 0;
    };
    struct Taste {  // what this machine wants of a member's screen
        std::optional<ScreenQuality> most;
        int rows = 0;
        int back = 0;               // kAuto: steps below what the window asks for, the line or the processor not keeping up
        int bad = 0;                // seconds in a row
        uint64_t changed = 0, wait = 0;
        bool tried = false;
        ScreenQuality said = ScreenQuality::kAuto;
    };

    struct Route {  // the host's: whose screen goes to whom, and which size
        uint8_t from = 0, to = 0, layer = 0;
    };

    Guest* guest(uint8_t member);
    void host_take(uint8_t member, uint8_t what, const Say& say);
    uint8_t layer_near(const Guest& from, const Guest& to, const Watch& w) const;
    void host_plan();
    void host_forget(uint8_t member);
    void say(uint8_t what, uint8_t whom, bool on);
    void say_offer();
    ScreenQuality wanted(uint8_t member) const;  // of theirs, kAuto worked out
    void follow(uint8_t member);
    void judge_coder();
    void state_changed();
    std::vector<uint8_t> state_body() const;
    std::shared_ptr<Reading> read_anew(uint8_t member);
    bool read_state(Reader& r);
    void want(const Want& w);
    bool may_pass(Guest& g, size_t bytes);
    void pass_on(uint8_t from, uint8_t layer, const std::vector<uint8_t>& body);
    void take_picture(uint8_t from, uint8_t layer, const uint8_t* packet, size_t size);
    void take_report(Reader& r, uint8_t layer);
    void tell(uint8_t whom, Seen& s);
    void send_own();
    void lower_rate(Out& o, size_t i);
    void drop(uint8_t member);
    bool slow(uint8_t member);
    void work();
    void read();

    Session& session_;
    std::shared_ptr<ScreenFeed> feed_;
    uint64_t now_ = 0;
    std::atomic<uint64_t> clock_{0};  // now_, for the reader
    bool offering_ = false, said_hello_ = false, host_has_it_ = false;
    uint8_t host_version_ = 1;
    ScreenQuality most_ = ScreenQuality::kAuto, take_ = ScreenQuality::kAuto;
    bool smooth_ = false;
    ScreenQuality able_ = ScreenQuality::kHigh;  // kAuto's, for this machine's screen: lowered when coding it takes too long
    int strained_ = 0;
    uint64_t judged_ = 0, counted_ = 0;
    int upload_kbps_ = kHostUploadKbps;
    std::map<uint8_t, Taste> taste_;
    std::vector<uint8_t> watches_;
    std::vector<ScreenShared> shared_;
    std::vector<Guest> guests_;  // the host's, itself the first
    std::vector<Route> routes_;
    uint64_t planned_ = 0;
    std::map<uint8_t, Seen> seen_;
    std::map<uint8_t, uint64_t> best_rtt_;
    std::array<Out, kScreenLayerCount> out_;
    ScreenStats stats_;

    std::thread worker_;
    mutable std::mutex lock_;  // orders_, made_, quit_ (feed_->lock_ is never taken inside it)
    std::array<Order, kScreenLayerCount> orders_;
    std::array<std::vector<screen::Packets>, kScreenLayerCount> made_;
    uint64_t coded_us_ = 0;  // what the coder has worked
    std::atomic<bool> quit_{false};
    bool busy_ = false;  // under the feed's lock

    std::thread reader_;
    mutable std::mutex read_lock_;  // readings_ and what is in them (neither of the other locks is ever taken inside it)
    std::condition_variable read_wake_;
    std::vector<std::shared_ptr<Reading>> readings_;
};

}  // namespace rac::net
