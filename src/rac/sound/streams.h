// rac/sound/streams.h: the games' music and speech, played from their files (docs/native-engine.md, N7): 989snd's streams without
// its IOP, its disc and its SPU2's memory. One for the four games; what they differ in is StreamRules.
//
// A stream plays VAGs (a 0x30-byte header, then SPU2 ADPCM), one after another or round and round, on a voice of a snd::Player,
// two when it is stereo. A Reader's thread has the bytes ready: the one who plays does not wait for the disc but at a start, or
// when the disc is late, and then he waits: what a stream answers and sounds like never depends on how fast the disc was.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_map>
#include <vector>

namespace snd {
class Player;
class Voice;
}  // namespace snd

namespace rac::sound {

// Where the bytes are: a disc's image, a file, the game's own reader. `read` is called from the Reader's thread alone
struct StreamSource {
    std::function<bool(std::uint64_t at, void* to, std::size_t bytes)> read;
    std::uint64_t bytes = 0;
};

// The source, read ahead in pages, and kept a while: the streams of every player of a game may share one
class Reader {
public:
    static constexpr std::size_t kPage = 32 * 1024;
    struct Page {
        std::vector<std::uint8_t> bytes;  // (fewer than kPage: the source's last)
    };
    explicit Reader(StreamSource source, std::size_t pages_kept = 128);
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    void will_need(std::uint64_t at, std::uint64_t bytes);       // asked for, not waited for
    std::shared_ptr<const Page> page(std::uint64_t at);          // the one with byte `at`, waited for. Null: not to be read
    std::uint64_t waits() const { return waits_.load(); }        // times `page` had to

private:
    struct Entry {
        std::shared_ptr<const Page> page;  // null: asked for
        std::uint64_t used = 0;
    };
    void run();
    void ask(std::uint64_t number, bool first);  // (lock_ held)

    StreamSource source_;
    std::size_t kept_;
    std::mutex lock_;
    std::condition_variable asked_, read_;
    std::unordered_map<std::uint64_t, Entry> pages_;  // by number. One that could not be read goes: asked again, it is read again
    std::deque<std::uint64_t> queue_;
    std::uint64_t clock_ = 0;
    std::atomic<std::uint64_t> waits_{0};
    bool stop_ = false;
    std::thread thread_;
};

struct StreamRules {
    std::uint32_t centre = 1u << 2;  // the groups that speak: on the centre speaker where there is one
    bool started_at_once = true;     // started() from the play on; false: from the vsync() after it
    bool time_by_halves = true;      // played() by whole halves of the buffer; false: by where the voice is
    bool interleaved = false;        // a VAG whose header says two channels (+0x1e) has both, in turns of 0x800 bytes (RAC1's mods)
};
inline constexpr StreamRules kRac1Streams{.interleaved = true};
inline constexpr StreamRules kRac2Streams{};
inline constexpr StreamRules kRac3Streams{.centre = 1u << 2 | 1u << 6, .started_at_once = false, .time_by_halves = false};  // Deadlocked's too

struct Vag {
    std::uint64_t at = 0;
    std::uint64_t right = 0;  // another VAG, the right channel's; 0: none
    bool loop = false;
};

// Whoever calls holds the lock its player's mix is made under. Volumes: 0..0x7f; pans: degrees, 90 the right
class Streams {
public:
    Streams(std::shared_ptr<Reader> reader, snd::Player& player, StreamRules rules = {});
    ~Streams();
    Streams(const Streams&) = delete;
    Streams& operator=(const Streams&) = delete;

    void init(std::uint32_t count, std::uint32_t buffer_bytes);  // all stopped; `count` may play at once. 0: none may
    void restart();                                              // all stopped, the handles from the first again

    // A handle, 0 when it cannot play
    std::uint32_t play(const Vag& vag, int volume, int pan, int group, bool paused = false, bool reverb = false);
    bool queue(std::uint32_t handle, const Vag& vag);  // after those it has
    void stop(std::uint32_t handle);
    void stop_all();
    void pause(std::uint32_t handle, bool paused);
    void pause_groups(std::uint32_t groups, bool paused);  // a bit each
    void set_volume(std::uint32_t handle, int volume);
    void set_pan(std::uint32_t handle, int pan);
    bool playing(std::uint32_t handle) const { return find(handle) != nullptr; }
    bool started(std::uint32_t handle) const;
    struct Time {
        std::int32_t played = 0, length = 0;  // 1/1024 s, of the VAG playing
    };
    Time time(std::uint32_t handle) const;

    void group_volume(std::uint32_t groups);  // the player's volumes or duckers of these changed
    void update();                            // after every command, and every mix of no more than a quarter of the buffer
    void vsync();

    // What a voice at this volume is multiplied by, the player's group volume in it: a movie's sound (127, 0, 5)
    void gain(int volume, int pan, int group, float& left, float& right) const;

    struct Playing {
        std::uint32_t handle = 0;
        int group = 0;
        std::uint64_t at = 0;
        bool paused = false;
    };
    std::vector<Playing> list() const;

    // The same by 989snd's command numbers and words, as a game's library sends them. False: not a stream's, or not only (0x16 and
    // 0x17 pause the player's sounds too). Its reads for the game (0x00, 0x36, 0x37, 0x38) and volumes (0x09, 0x60: then
    // group_volume) are the game's
    bool command(std::uint32_t id, const std::uint32_t* words, std::int32_t& result);

private:
    struct Part {
        std::uint64_t at = 0;
        int channel = 0;
        bool loop = false;
    };
    struct Side {  // a channel: its VAGs, its voice and the voice's buffer
        Part part;
        std::deque<Part> queue;
        std::uint32_t rate = 0, pitch = 0, size = 0;
        bool interleaved = false;
        bool silent = false;  // no VAG there: silence of that length
        std::uint32_t cursor = 0;
        bool over = false;
        std::uint64_t copied = 0, part_base = 0;
        std::span<std::uint16_t> buffer;  // (the voice's)
        std::shared_ptr<snd::Voice> voice;
        std::shared_ptr<const Reader::Page> page;
        std::uint64_t page_at = ~0ull;
    };
    struct Stream {
        std::uint32_t handle = 0;  // 0: free
        std::uint16_t serial = 0;
        bool paused = false, group_paused = false, started = false;
        int volume = 0, pan = 0, group = 0, half = 0;
        std::uint64_t played = 0;  // bytes, whole halves
        Side left;
        std::unique_ptr<Side> right;
    };
    const Stream* find(std::uint32_t handle) const;
    Stream* find(std::uint32_t handle) { return const_cast<Stream*>(static_cast<const Streams*>(this)->find(handle)); }
    bool bytes(Side& s, std::uint64_t at, void* to, std::size_t n);
    bool open(Side& s, const Part& part);
    std::uint64_t data_at(const Side& s, std::uint32_t byte) const;
    std::uint32_t start(const Vag& vag, int volume, int pan, int group, bool paused, bool reverb, bool or_silent);  // (`or_silent`: no VAG there, half a second of silence)
    void fill(Side& s, int half);
    void look_ahead(const Side& s);
    void apply(Stream& s);
    void free(Stream& s);

    std::shared_ptr<Reader> reader_;
    snd::Player& player_;
    StreamRules rules_;
    std::uint32_t buffer_ = 0;
    std::vector<Stream> streams_;
};

}  // namespace rac::sound
