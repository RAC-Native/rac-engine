// rac/movie/movie.cpp: see movie.h. The stream's parsing, the ADPCM and the colours are those of the games' own stand-ins
// (rac::ps2's group movie), which tests/movie compares them with.
#include <rac/movie/movie.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <thread>

#ifdef RAC_MOVIE_AVCODEC
extern "C" {
#include <libavcodec/avcodec.h>
}
#endif

namespace rac::movie {

namespace {

constexpr std::size_t kRead = 256 * 1024;  // bytes at a time
constexpr std::size_t kFeed = 64 * 1024;   // the decoder's parser's
constexpr std::size_t kLook = 4 * 1024 * 1024;  // a track not met in so much of the file is not in it
constexpr std::size_t kSoundAhead = 24000;      // frames

std::uint32_t le32(const std::uint8_t* p) { return p[0] | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24; }
std::uint32_t be32(const std::uint8_t* p) { return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3]; }

// Bytes that come at one end and go at the other
class Queue {
public:
    const std::uint8_t* data() const { return d_.data() + from_; }
    std::size_t size() const { return d_.size() - from_; }
    void add(const std::uint8_t* p, std::size_t n) {
        tidy();
        d_.insert(d_.end(), p, p + n);
    }
    std::uint8_t* grow(std::size_t n) {
        tidy();
        d_.resize(d_.size() + n);
        return d_.data() + d_.size() - n;
    }
    void shrink(std::size_t n) { d_.resize(d_.size() - n); }
    void drop(std::size_t n) { from_ += std::min(n, size()); }

private:
    void tidy() {
        if (from_ > d_.size() / 2) d_.erase(d_.begin(), d_.begin() + static_cast<std::ptrdiff_t>(from_)), from_ = 0;
    }
    std::vector<std::uint8_t> d_;
    std::size_t from_ = 0;
};

// A PSS as it is read: `video(p, n)` and `sound(track, p, n)` for each packet, once all of it is there
class Reader {
public:
    explicit Reader(Source s) : source_(std::move(s)) {}
    bool done() const { return done_; }
    std::uint64_t read() const { return read_; }
    bool failed() const { return failed_; }

    template <class Video, class Sound>
    void step(Video&& video, Sound&& sound) {
        if (done_) return;
        const auto n = static_cast<std::size_t>(std::min<std::uint64_t>(kRead, source_.bytes - read_));
        if (n != 0) {
            if (source_.read(read_, in_.grow(n), n)) read_ += n;
            else in_.shrink(n), failed_ = true;
        }
        const bool all = failed_ || read_ >= source_.bytes;  // (then a packet cut short is taken as it is)
        for (;;) {
            const std::uint8_t* d = in_.data();
            const std::size_t have = in_.size();
            if (have < 4) break;
            if (d[0] != 0 || d[1] != 0 || d[2] != 1) {
                in_.drop(1);
                continue;
            }
            const std::uint8_t id = d[3];
            if (id == 0xb9) {  // the stream's end
                done_ = true;
                return;
            }
            if (id == 0xba) {
                if (have < 14) break;
                const std::size_t pack = 14 + (d[13] & 7u);
                if (pack > have && !all) break;
                in_.drop(pack);
                continue;
            }
            if (have < 9 && !(all && have >= 6)) break;
            const std::size_t whole = 6 + (std::size_t{d[4]} << 8 | d[5]);
            if (whole > have && !all) break;
            const std::size_t end = std::min(whole, have);
            if ((id == 0xe0 || id == 0xbd) && have >= 9) {
                const std::size_t at = 9 + std::size_t{d[8]};
                if (id == 0xe0 && at < end) video(d + at, end - at);
                if (id == 0xbd && at + 4 < end && d[at + 3] < 16) sound(int{d[at + 3]}, d + at + 4, end - at - 4);
            }
            in_.drop(end);
        }
        done_ = all;
    }

private:
    Source source_;
    Queue in_;
    std::uint64_t read_ = 0;
    bool done_ = false, failed_ = false;
};

// 16 bytes to 28 samples, with the channel's two before them
void adpcm(const std::uint8_t* block, std::int16_t* out, std::size_t step, std::int32_t (&last)[2]) {
    constexpr std::int32_t kFilter[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    const int shift = std::min(block[0] & 15, 12), filter = std::min(block[0] >> 4, 4);
    for (std::size_t i = 0; i < 28; ++i) {
        const int four = block[2 + i / 2] >> (i % 2 * 4) & 15;
        std::int32_t s = static_cast<std::int16_t>(static_cast<std::uint16_t>(four << 12)) >> shift;
        s = std::clamp(s + ((last[0] * kFilter[filter][0] + last[1] * kFilter[filter][1] + 32) >> 6), -32768, 32767);
        last[1] = last[0], last[0] = s;
        out[i * step] = static_cast<std::int16_t>(s);
    }
}

// A track as its bytes come: "SShd" (what it is), "SSbd" (its length), then so many bytes of each channel in turn
class Track {
public:
    Queue in;
    // `all`: no more will come. What it makes goes to the end of `out`, stereo at 48 kHz
    void step(bool all, std::vector<std::int16_t>& out) {
        if (state_ == State::Header && in.size() >= 0x28) {
            const std::uint8_t* d = in.data();
            const std::size_t body = 8 + std::size_t{le32(d + 4)};
            if (std::memcmp(d, "SShd", 4) != 0) {
                state_ = State::Bad;
            } else if (body + 8 <= in.size()) {
                rate_ = le32(d + 12), channels_ = le32(d + 16), turn_ = le32(d + 20), left_ = le32(d + body + 4);
                const bool known = le32(d + 8) == 0x10 && channels_ - 1 < 2 && rate_ != 0 && turn_ != 0 && turn_ % 16 == 0;
                state_ = std::memcmp(d + body, "SSbd", 4) == 0 && known ? State::Plays : State::Bad;
                in.drop(body + 8);
            }
        }
        if (state_ == State::Bad) in.drop(in.size());
        if (state_ != State::Plays) return;
        std::vector<std::int16_t>& to = rate_ == 48000 ? out : own_;
        const std::size_t both = std::size_t{turn_} * channels_, blocks = turn_ / 16;
        while (both <= std::min<std::size_t>(left_, in.size())) {
            const std::size_t at = to.size();
            to.resize(at + blocks * 28 * 2);
            for (std::size_t c = 0; c < channels_; ++c)
                for (std::size_t k = 0; k < blocks; ++k) adpcm(in.data() + c * turn_ + k * 16, &to[at + k * 56 + c], 2, last_[c]);
            if (channels_ == 1)
                for (std::size_t i = at; i < to.size(); i += 2) to[i + 1] = to[i];
            in.drop(both), left_ -= static_cast<std::uint32_t>(both);
        }
        if (left_ < both) in.drop(in.size());
        if (rate_ != 48000) resample(all, out);
    }

private:
    enum class State { Header, Plays, Bad };
    // (straight lines between its samples; own_ starts at the sample own_at_)
    void resample(bool all, std::vector<std::int16_t>& out) {
        const std::uint64_t have = own_at_ + own_.size() / 2;
        for (;; ++made_) {
            const double x = static_cast<double>(made_) * rate_ / 48000.0;
            const auto a = static_cast<std::uint64_t>(x);
            if (all ? made_ >= have * 48000 / rate_ || a >= have : a + 1 >= have) break;
            const std::size_t i = static_cast<std::size_t>(a - own_at_) * 2, j = a + 1 < have ? i + 2 : i;
            for (std::size_t c = 0; c < 2; ++c) out.push_back(static_cast<std::int16_t>(own_[i + c] + (own_[j + c] - own_[i + c]) * (x - static_cast<double>(a))));
        }
        const auto used = std::min(static_cast<std::uint64_t>(static_cast<double>(made_) * rate_ / 48000.0), have);
        if (used - own_at_ > 4096) own_.erase(own_.begin(), own_.begin() + static_cast<std::ptrdiff_t>((used - own_at_) * 2)), own_at_ = used;
    }
    State state_ = State::Header;
    std::uint32_t rate_ = 0, channels_ = 0, turn_ = 0, left_ = 0;
    std::int32_t last_[2][2] = {};
    std::vector<std::int16_t> own_;
    std::uint64_t own_at_ = 0, made_ = 0;
};

// The MPEG-2 pictures of the bytes it is given
class Decoder {
public:
#ifdef RAC_MOVIE_AVCODEC
    Decoder() {
        const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
        if (codec == nullptr) return;
        context_ = avcodec_alloc_context3(codec), parser_ = av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
        packet_ = av_packet_alloc(), frame_ = av_frame_alloc();
        good_ = context_ != nullptr && parser_ != nullptr && packet_ != nullptr && frame_ != nullptr && avcodec_open2(context_, codec, nullptr) >= 0;
    }
    ~Decoder() {
        av_frame_free(&frame_);
        av_packet_free(&packet_);
        if (parser_ != nullptr) av_parser_close(parser_);
        avcodec_free_context(&context_);
    }
    bool good() const { return good_; }
    enum class Got { Picture, Hungry, Over };
    Got take(Picture& out) {
        for (;;) {
            const int r = avcodec_receive_frame(context_, frame_);
            if (r == AVERROR(EAGAIN)) return Got::Hungry;
            if (r < 0) return Got::Over;
            if (frame_->format == AV_PIX_FMT_YUV420P) break;
        }
        out.width = frame_->width, out.height = frame_->height;
        out.planes.resize(out.cr() + (out.cr() - out.cb()));
        std::uint8_t* to = out.planes.data();
        for (int p = 0; p < 3; ++p) {
            const int w = p == 0 ? out.width : out.half_width(), h = p == 0 ? out.height : out.half_height();
            for (int y = 0; y < h; ++y, to += w) std::memcpy(to, frame_->data[p] + std::ptrdiff_t{y} * frame_->linesize[p], static_cast<std::size_t>(w));
        }
        av_frame_unref(frame_);
        return Got::Picture;
    }
    // Some of what is there; `all`: no more will come (call it until take says Over)
    void feed(Queue& in, bool all) {
        std::uint8_t* data = nullptr;
        int size = 0;
        if (in.size() == 0 && all) {
            if (!flushed_) av_parser_parse2(parser_, context_, &data, &size, nullptr, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
            send(data, size);
            avcodec_send_packet(context_, nullptr);
            flushed_ = true;
            return;
        }
        // (the parser may read a little past what it is given)
        const std::size_t n = std::min(in.size(), kFeed);
        padded_.assign(in.data(), in.data() + n);
        padded_.resize(n + AV_INPUT_BUFFER_PADDING_SIZE);
        const int used = av_parser_parse2(parser_, context_, &data, &size, padded_.data(), static_cast<int>(n), AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        send(data, size);
        in.drop(used > 0 || size > 0 ? static_cast<std::size_t>(std::max(used, 0)) : n);
    }

private:
    void send(std::uint8_t* data, int size) {
        if (size <= 0) return;
        packet_->data = data, packet_->size = size;
        avcodec_send_packet(context_, packet_);
    }
    AVCodecContext* context_ = nullptr;
    AVCodecParserContext* parser_ = nullptr;
    AVPacket* packet_ = nullptr;
    AVFrame* frame_ = nullptr;
    std::vector<std::uint8_t> padded_;
    bool good_ = false, flushed_ = false;
#else
    bool good() const { return false; }
    enum class Got { Picture, Hungry, Over };
    Got take(Picture&) { return Got::Over; }
    void feed(Queue& in, bool) { in.drop(in.size()); }
#endif
};

// The whole of a source's sound packets
template <class Sound>
void all_sound(const Source& source, Sound&& sound) {
    if (source.bytes == 0 || !source.read) return;
    Reader r(source);
    while (!r.done()) r.step([](const std::uint8_t*, std::size_t) {}, sound);
}

}  // namespace

Source file_source(const std::string& path, std::uint64_t at, std::uint64_t bytes) {
    auto file = std::make_shared<std::ifstream>(path, std::ios::binary | std::ios::ate);
    if (!*file) return {};
    const auto size = static_cast<std::uint64_t>(file->tellg());
    if (at >= size) return {};
    Source s;
    s.bytes = bytes == 0 ? size - at : std::min(bytes, size - at);
    s.read = [file, at](std::uint64_t from, void* to, std::size_t n) {
        file->clear();
        file->seekg(static_cast<std::streamoff>(at + from));
        return static_cast<bool>(file->read(static_cast<char*>(to), static_cast<std::streamsize>(n)));
    };
    return s;
}

void to_rgba(const Picture& p, std::span<std::uint8_t> out) {
    if (out.size() < p.cb() * 4) return;
    const std::uint8_t* luma = p.planes.data();
    std::uint8_t* o = out.data();
    const auto put = [](int v) { return static_cast<std::uint8_t>(std::clamp(v >> 7, 0, 255)); };
    for (int y = 0; y < p.height; ++y) {
        const std::size_t row = static_cast<std::size_t>(y / 2) * static_cast<std::size_t>(p.half_width());
        const std::uint8_t *cb = p.planes.data() + p.cb() + row, *cr = p.planes.data() + p.cr() + row;
        for (int x = 0; x < p.width; ++x, o += 4) {
            const int l = (*luma++ - 16) * 149 + 64, u = cb[x / 2] - 128, v = cr[x / 2] - 128;
            o[0] = put(l + 204 * v), o[1] = put(l - 50 * u - 104 * v), o[2] = put(l + 258 * u), o[3] = 0xff;
        }
    }
}

struct Movie::Impl {
    // The thread's (and open's, before it starts)
    Reader file, other;  // `other`: Options::sound
    bool has_other;
    Queue video;
    std::vector<Track> tracks;
    int asked, chosen = -1;
    Decoder decoder;
    std::int64_t decoded = 0;
    std::vector<std::int16_t> made;
    // Both sides'
    mutable std::mutex lock;
    std::condition_variable wake, ready;  // the thread's; the game's
    std::deque<Picture> pictures;
    std::vector<Picture> spare;
    std::deque<std::int16_t> sound;
    std::uint64_t sound_taken = 0;
    std::size_t sound_wanted = 0, ahead;
    bool no_more_pictures = false, no_more_sound = false, stop = false;
    // The game's
    Picture now;
    bool over = false;
    int width = 0, height = 0;
    double rate = 30;
    std::thread thread;

    Impl(Source s, Options o)
        : file(std::move(s)), other(o.sound), has_other(o.sound.bytes != 0 && o.sound.read), tracks(16), asked(o.track), ahead(static_cast<std::size_t>(std::max(o.ahead, 1))) {}

    bool read_all() const { return file.done() && (!has_other || other.done()); }
    void read() {
        const auto keep = [this](int t, const std::uint8_t* p, std::size_t n) {
            if (chosen < 0 || chosen == t) tracks[static_cast<std::size_t>(t)].in.add(p, n);
        };
        file.step([this](const std::uint8_t* p, std::size_t n) { video.add(p, n); },
                  [&](int t, const std::uint8_t* p, std::size_t n) {
                      if (!has_other) keep(t, p, n);
                  });
        if (has_other) other.step([](const std::uint8_t*, std::size_t) {}, keep);
        const Reader& from = has_other ? other : file;
        if (chosen < 0) {
            const auto there = [this](int t) { return t >= 0 && t < 16 && tracks[static_cast<std::size_t>(t)].in.size() != 0; };
            if (there(asked)) chosen = asked;
            else if (from.read() >= kLook || from.done())
                for (int t = 0; t < 16 && chosen < 0; ++t)
                    if (there(t)) chosen = t;
            if (chosen >= 0)
                for (int t = 0; t < 16; ++t)
                    if (t != chosen) tracks[static_cast<std::size_t>(t)].in = {};
        }
        if (chosen >= 0) tracks[static_cast<std::size_t>(chosen)].step(from.done(), made);
        const std::scoped_lock hold(lock);
        sound.insert(sound.end(), made.begin(), made.end());
        made.clear();
        no_more_sound = from.done();
        ready.notify_all();
    }

    void run() {
        Picture next;
        for (;;) {
            bool want_picture = false;
            {
                std::unique_lock hold(lock);
                const auto short_of = [this] { return !no_more_sound && sound.size() / 2 < std::max(kSoundAhead, sound_wanted); };
                wake.wait(hold, [&] { return stop || (!no_more_pictures && pictures.size() < ahead) || short_of(); });
                if (stop) return;
                want_picture = !no_more_pictures && pictures.size() < ahead;
                if (want_picture && next.planes.empty() && !spare.empty()) next = std::move(spare.back()), spare.pop_back();
            }
            if (!want_picture) {
                read();
                continue;
            }
            const Decoder::Got got = decoder.take(next);
            if (got == Decoder::Got::Hungry) {
                if (video.size() < kFeed && !file.done()) read();
                else decoder.feed(video, file.done());
                continue;
            }
            const std::scoped_lock hold(lock);
            if (got == Decoder::Got::Over) no_more_pictures = true;
            else next.number = decoded++, pictures.push_back(std::move(next)), next = {};
            ready.notify_all();
        }
    }
};

Movie::Movie(std::unique_ptr<Impl> p) : p_(std::move(p)) {}
Movie::~Movie() {
    {
        const std::scoped_lock hold(p_->lock);
        p_->stop = true;
    }
    p_->wake.notify_all();
    if (p_->thread.joinable()) p_->thread.join();
}

std::unique_ptr<Movie> Movie::open(Source source, Options options, std::string& why) {
    if (source.bytes == 0 || !source.read) {
        why = "no such movie";
        return nullptr;
    }
    auto p = std::make_unique<Impl>(std::move(source), std::move(options));
    if (!p->decoder.good()) {
        why = "no MPEG-2 decoder (built without FFmpeg's libavcodec)";
        return nullptr;
    }
    for (std::size_t from = 0; p->width == 0;) {  // as far as a sequence header: 12 bits of width, 12 of height, 4 of shape, 4 of rate
        if (p->read_all() || p->file.failed()) {
            why = p->file.failed() ? "the movie cannot be read" : "no pictures in it";
            return nullptr;
        }
        p->read();
        const std::uint8_t* d = p->video.data();
        for (; from + 8 <= p->video.size(); ++from) {
            if (be32(d + from) != 0x1b3) continue;
            const std::uint32_t v = be32(d + from + 4);
            constexpr double kRates[9] = {30, 24000 / 1001.0, 24, 25, 30000 / 1001.0, 30, 50, 60000 / 1001.0, 60};
            p->width = static_cast<int>(v >> 20), p->height = static_cast<int>(v >> 8 & 0xfff);
            p->rate = kRates[(v & 15) < 9 ? v & 15 : 0];
            break;
        }
    }
    Impl* i = p.get();
    p->thread = std::thread([i] { i->run(); });
    return std::unique_ptr<Movie>(new Movie(std::move(p)));
}

int Movie::width() const { return p_->width; }
int Movie::height() const { return p_->height; }
double Movie::rate() const { return p_->rate; }
bool Movie::over() const { return p_->over; }

const Picture* Movie::next() {
    Impl& m = *p_;
    if (m.over) return nullptr;
    {
        std::unique_lock hold(m.lock);
        m.ready.wait(hold, [&m] { return !m.pictures.empty() || m.no_more_pictures; });
        if (m.pictures.empty()) {
            m.over = true;
            return nullptr;
        }
        if (!m.now.planes.empty()) m.spare.push_back(std::move(m.now));
        m.now = std::move(m.pictures.front());
        m.pictures.pop_front();
    }
    m.wake.notify_one();
    return &m.now;
}

const Picture* Movie::at(double seconds) {
    const auto due = static_cast<std::int64_t>(std::max(seconds, 0.0) * p_->rate + 1e-6);
    while (!p_->over && p_->now.number < due) next();
    return p_->over ? nullptr : &p_->now;
}

int Movie::sound(std::int16_t* to, int frames) {
    Impl& m = *p_;
    if (frames <= 0) return 0;
    const auto want = static_cast<std::size_t>(frames);
    std::size_t n = 0;
    {
        std::unique_lock hold(m.lock);
        if (m.sound.size() / 2 < want && !m.no_more_sound) {
            m.sound_wanted = want;
            m.wake.notify_one();
            m.ready.wait(hold, [&m, want] { return m.sound.size() / 2 >= want || m.no_more_sound; });
            m.sound_wanted = 0;
        }
        n = std::min(want, m.sound.size() / 2);
        const auto end = m.sound.begin() + static_cast<std::ptrdiff_t>(n * 2);
        std::copy(m.sound.begin(), end, to);
        m.sound.erase(m.sound.begin(), end);
        m.sound_taken += n;
    }
    m.wake.notify_one();
    return static_cast<int>(n);
}
double Movie::sound_seconds() const {
    const std::scoped_lock hold(p_->lock);
    return static_cast<double>(p_->sound_taken) / 48000.0;
}

std::vector<int> sound_tracks(const Source& source) {
    bool there[16] = {};
    all_sound(source, [&there](int t, const std::uint8_t*, std::size_t) { there[t] = true; });
    std::vector<int> out;
    for (int t = 0; t < 16; ++t)
        if (there[t]) out.push_back(t);
    return out;
}

std::vector<std::int16_t> sound_track(const Source& source, int track) {
    std::vector<std::int16_t> out;
    Track one;
    all_sound(source, [&](int t, const std::uint8_t* p, std::size_t n) {
        if (t == track) one.in.add(p, n), one.step(false, out);
    });
    one.step(true, out);
    return out;
}

std::int32_t last_time_code(const Source& source) {
    if (source.bytes == 0 || !source.read) return -1;
    for (std::uint64_t tail = 64 * 2048;; tail *= 4) {  // from a sector's start, more of the file when there is none in so much
        const std::uint64_t sectors = (source.bytes + 2047) / 2048 * 2048, first = sectors > tail ? sectors - tail : 0;
        std::vector<std::uint8_t> d(static_cast<std::size_t>(source.bytes - first));
        if (!source.read(first, d.data(), d.size())) return -1;
        std::size_t at = 0;
        while (at + 4 <= d.size() && be32(&d[at]) != 0x1ba) at += 2048;
        std::int32_t code = -1;
        if (at + 4 <= d.size()) {
            Source part;
            part.bytes = d.size() - at;
            part.read = [&d, at](std::uint64_t from, void* to, std::size_t n) {
                std::memcpy(to, d.data() + at + from, n);
                return true;
            };
            std::vector<std::uint8_t> video;
            Reader r(part);
            while (!r.done()) r.step([&video](const std::uint8_t* p, std::size_t n) { video.insert(video.end(), p, p + n); }, [](int, const std::uint8_t*, std::size_t) {});
            for (std::size_t i = 0; i + 8 <= video.size(); ++i)
                if (be32(&video[i]) == 0x1b8) code = static_cast<std::int32_t>(be32(&video[i + 4]) >> 7);
        }
        if (code >= 0 || first == 0) return code;
    }
}

}  // namespace rac::movie
