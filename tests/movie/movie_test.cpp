// tests/movie: a movie made up here (pictures each of one grey, sound tracks each of one level) played as the games play theirs
// (rac/movie/movie.h): whole, cut short, damaged, by its clock and by its sound. movie_test <scratch file>
#include <rac/movie/movie.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#if PICTURES
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
}
#endif

using namespace rac::movie;
using Bytes = std::vector<std::uint8_t>;

namespace {
int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))

void le32(Bytes& b, std::uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i))); }

// a sound track as the files have it: `turns` turns of `turn` bytes a channel, each channel at one level (of 8)
Bytes track(std::uint32_t rate, std::uint32_t channels, int left, int right, int turns, std::uint32_t turn = 512) {
    Bytes b;
    for (const char c : {'S', 'S', 'h', 'd'}) b.push_back(static_cast<std::uint8_t>(c));
    le32(b, 0x18), le32(b, 0x10), le32(b, rate), le32(b, channels), le32(b, turn), le32(b, 0), le32(b, 0xffffffff);
    for (const char c : {'S', 'S', 'b', 'd'}) b.push_back(static_cast<std::uint8_t>(c));
    le32(b, static_cast<std::uint32_t>(turns) * turn * channels);
    for (int t = 0; t < turns; ++t)
        for (std::uint32_t c = 0; c < channels; ++c)
            for (std::uint32_t i = 0; i < turn; ++i) b.push_back(i % 16 < 2 ? 0 : static_cast<std::uint8_t>(((c == 0 ? left : right) & 15) * 0x11));
    return b;
}

// a PSS: packs of a video packet and one of each track's, at 2048 bytes' starts where `sectors`
struct Pss {
    std::mt19937 rng{5};
    Bytes d;
    void packet(std::uint8_t id, int tr, const std::uint8_t* p, std::size_t n) {
        const std::size_t extra = rng() % 6, whole = 3 + extra + (tr >= 0 ? 4 : 0) + n;
        d.insert(d.end(), {0, 0, 1, id, static_cast<std::uint8_t>(whole >> 8), static_cast<std::uint8_t>(whole), 0x80, 0, static_cast<std::uint8_t>(extra)});
        d.insert(d.end(), extra, 0xff);
        if (tr >= 0) d.insert(d.end(), {0xff, 0xa0, 0, static_cast<std::uint8_t>(tr)});
        d.insert(d.end(), p, p + n);
    }
    void pack() {
        d.resize((d.size() + 2047) / 2048 * 2048);  // (zeros between: skipped)
        d.insert(d.end(), {0, 0, 1, 0xba, 0x44, 0, 4, 0, 4, 1, 1, 0x89, 0xc3, 0xf8});
    }
    void make(const Bytes& video, const std::vector<std::pair<int, Bytes>>& tracks, bool end = true) {
        std::size_t v = 0;
        std::vector<std::size_t> at(tracks.size());
        for (bool more = true; more;) {
            more = false;
            pack();
            const std::size_t n = std::min<std::size_t>(video.size() - v, 1 + rng() % 9000);
            if (n != 0) packet(0xe0, -1, &video[v], n), v += n;
            more |= v < video.size();
            for (std::size_t t = 0; t < tracks.size(); ++t) {
                const std::size_t k = std::min<std::size_t>(tracks[t].second.size() - at[t], 1 + rng() % 5000);
                if (k != 0) packet(0xbd, tracks[t].first, &tracks[t].second[at[t]], k), at[t] += k;
                more |= at[t] < tracks[t].second.size();
            }
            const std::uint8_t other[20] = {0, 0, 1, 0xe0};
            if (rng() % 4 == 0) packet(0xbe, -1, other, sizeof other);  // (a padding packet, whatever is in it)
        }
        if (end) d.insert(d.end(), {0, 0, 1, 0xb9});
    }
};
Source of(const Bytes& b) {
    Source s;
    s.bytes = b.size();
    s.read = [b](std::uint64_t at, void* to, std::size_t n) { return at + n <= b.size() && (std::memcpy(to, b.data() + at, n), true); };
    return s;
}
bool level(const std::vector<std::int16_t>& x, int left, int right) {
    for (std::size_t i = 0; i + 1 < x.size(); i += 2)
        if (x[i] != left * 4096 || x[i + 1] != right * 4096) return false;
    return true;
}

void sound(const char* scratch) {
    Pss p;
    p.make({}, {{0, track(48000, 2, 3, -4, 40)}, {2, track(48000, 1, 5, 0, 30)}, {5, track(24000, 2, 2, 1, 50)}, {7, track(48000, 7, 1, 1, 3)}});
    const Source s = of(p.d);
    CHECK((sound_tracks(s) == std::vector<int>{0, 2, 5, 7}));
    const auto stereo = sound_track(s, 0), mono = sound_track(s, 2), half = sound_track(s, 5);
    CHECK(stereo.size() == 40 * 32 * 28 * 2 && level(stereo, 3, -4));
    CHECK(mono.size() == 30 * 32 * 28 * 2 && level(mono, 5, 5));
    CHECK(half.size() == 50 * 32 * 28 * 2 * 2 && level(half, 2, 1));  // (24 kHz: made twice as many)
    CHECK(sound_track(s, 7).empty() && sound_track(s, 1).empty() && sound_track(s, -1).empty() && sound_tracks({}).empty() && sound_track({}, 0).empty());

    // the same from a file, and from a part of one (a disc's image)
    Bytes disc(5000, 0xaa);
    disc.insert(disc.end(), p.d.begin(), p.d.end()), disc.insert(disc.end(), 9999, 0xbb);
    std::ofstream(scratch, std::ios::binary).write(reinterpret_cast<const char*>(disc.data()), static_cast<std::streamsize>(disc.size()));
    CHECK(sound_track(file_source(scratch, 5000, p.d.size()), 0) == stereo && sound_track(file_source(scratch, 5000), 5) == half);
    CHECK(file_source(scratch, disc.size()).bytes == 0 && file_source(scratch, 5000, ~0ull).bytes == disc.size() - 5000 && file_source("no such file").bytes == 0);
    std::remove(scratch);

    // cut anywhere: what is there, and no more; bytes changed: an end, whatever is heard
    for (int k = 0; k < 40; ++k) {
        Bytes cut = p.d;
        cut.resize(p.rng() % cut.size());
        const auto x = sound_track(of(cut), 0);
        CHECK(x.size() <= stereo.size() && std::equal(x.begin(), x.end(), stereo.begin()));
        Bytes hurt = p.d;
        for (int i = 0; i < 60; ++i) hurt[p.rng() % (k < 20 ? 6000 : hurt.size())] = static_cast<std::uint8_t>(p.rng());
        (void)sound_tracks(of(hurt)), (void)sound_track(of(hurt), 5), (void)last_time_code(of(hurt));
    }
    // a disc that cannot be read half way
    Source bad = s;
    bad.bytes = 3 << 20;
    CHECK(sound_track(bad, 0).empty() && last_time_code(bad) == -1);

    CHECK(last_time_code(s) == -1);
    Pss q;
    Bytes video(300000, 0x55);
    const std::uint8_t gop[2][8] = {{0, 0, 1, 0xb8, 0, 0x08, 0, 0}, {0, 0, 1, 0xb8, 0x12, 0x34, 0x56, 0x80}};
    std::memcpy(&video[100], gop[0], 8), std::memcpy(&video[4000], gop[1], 8);  // (far from the end: looked for further back)
    q.make(video, {{0, track(48000, 2, 1, 1, 100)}});
    CHECK(last_time_code(of(q.d)) == 0x12345680 >> 7);
}

void colours() {
    Picture p;
    p.width = 3, p.height = 3;  // (odd: the colours' last column and row are half used)
    p.planes = {16, 235, 126, 0, 255, 126, 16, 16, 235, 128, 128, 128, 240, 128, 128, 128, 240};
    CHECK(p.half_width() == 2 && p.cb() == 9 && p.cr() == 13 && p.planes.size() == 17);
    Bytes o(36);
    to_rgba(p, o);
    const auto px = [&o](int i) { return (o[static_cast<std::size_t>(i * 4)] << 16) | (o[static_cast<std::size_t>(i * 4 + 1)] << 8) | o[static_cast<std::size_t>(i * 4 + 2)]; };
    CHECK(px(0) == 0 && px(1) == 0xffffff - 0x010101 * (255 - (px(1) & 255)) && (px(1) & 255) >= 254 && px(3) == 0 && (px(4) & 255) == 255);
    CHECK((px(8) >> 16) == 255 && (px(8) & 255) == 255 && (px(8) >> 8 & 255) < 150 && o[35] == 255);
    Bytes small(35, 7);
    to_rgba(p, small);
    CHECK(small == Bytes(35, 7));  // (no room: nothing)
}

#if PICTURES
constexpr int kW = 160, kH = 96, kPictures = 90;
int grey(int n) { return 30 + n * 2; }
// kPictures pictures at 30 a second, picture n all of grey(n), with B pictures as a disc's
Bytes encoded() {
    Bytes out;
    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_MPEG2VIDEO);
    if (codec == nullptr) return out;
    AVCodecContext* c = avcodec_alloc_context3(codec);
    c->width = kW, c->height = kH, c->time_base = {1, 30}, c->framerate = {30, 1}, c->pix_fmt = AV_PIX_FMT_YUV420P, c->gop_size = 12, c->max_b_frames = 2, c->bit_rate = 2000000;
    if (avcodec_open2(c, codec, nullptr) < 0) return out;
    AVFrame* f = av_frame_alloc();
    f->format = c->pix_fmt, f->width = kW, f->height = kH;
    av_frame_get_buffer(f, 0);
    AVPacket* k = av_packet_alloc();
    for (int n = 0; n <= kPictures; ++n) {
        av_frame_make_writable(f);
        for (int y = 0; y < kH; ++y) std::memset(f->data[0] + y * f->linesize[0], grey(n), kW);
        for (int y = 0; y < kH / 2; ++y) std::memset(f->data[1] + y * f->linesize[1], 128, kW / 2), std::memset(f->data[2] + y * f->linesize[2], 128, kW / 2);
        f->pts = n;
        avcodec_send_frame(c, n < kPictures ? f : nullptr);
        while (avcodec_receive_packet(c, k) == 0) out.insert(out.end(), k->data, k->data + k->size), av_packet_unref(k);
    }
    av_packet_free(&k), av_frame_free(&f), avcodec_free_context(&c);
    out.insert(out.end(), {0, 0, 1, 0xb7});
    return out;
}
bool is_picture(const Picture* p, int n) {
    if (p == nullptr || p->number != n || p->width != kW || p->height != kH) return false;
    long sum = 0;
    for (std::size_t i = 0; i < p->cb(); ++i) sum += p->planes[i];
    return std::abs(static_cast<int>(sum / static_cast<long>(p->cb())) - grey(n)) <= 2 && std::abs(p->planes[p->cb()] - 128) <= 2;
}

void pictures() {
    av_log_set_level(AV_LOG_QUIET);  // (it says each thing damaged)
    const Bytes video = encoded();
    CHECK(!video.empty());
    if (video.empty()) return;
    Pss p;
    p.make(video, {{1, track(48000, 2, 3, -4, 160)}, {3, track(48000, 2, 6, 6, 160)}});
    const Source s = of(p.d);
    std::string why;
    {
        const auto m = Movie::open(s, {}, why);
        CHECK(m != nullptr && m->width() == kW && m->height() == kH && m->rate() == 30.0);
        if (m == nullptr) return;
        for (int n = 0; n < kPictures; ++n) CHECK(is_picture(m->next(), n));
        CHECK(!m->over() && m->next() == nullptr && m->over() && m->next() == nullptr && m->at(0) == nullptr);
        std::vector<std::int16_t> x(2 * 200000);
        const int n = m->sound(x.data(), 200000);  // (track 0 is not there: the first that is)
        x.resize(static_cast<std::size_t>(n) * 2);
        CHECK(n == 160 * 32 * 28 && level(x, 3, -4) && m->sound(x.data(), 1) == 0 && m->sound_seconds() == n / 48000.0);
    }
    {  // by its clock, the sound taken by another thread, one picture ahead at most
        const auto m = Movie::open(s, {.track = 3, .sound = {}, .ahead = 1}, why);
        std::atomic<bool> right{true};
        std::thread device([&] {
            std::int16_t x[2 * 480];
            for (int n; (n = m->sound(x, 480)) != 0;)
                for (int i = 0; i < n * 2; ++i) right = right && x[i] == 6 * 4096;
        });
        CHECK(is_picture(m->at(-1.0), 0) && is_picture(m->at(0.0), 0) && is_picture(m->at(0.99 / 30), 0) && is_picture(m->at(1.0 / 30), 1) && is_picture(m->at(1.0), 30));
        CHECK(is_picture(m->at(0.5), 30));  // (never back)
        CHECK(is_picture(m->at((kPictures - 0.5) / 30), kPictures - 1) && m->at(kPictures / 30.0) == nullptr && m->over());
        device.join();
        CHECK(right);
    }
    {  // the sound of another release's
        Pss other;
        other.make({}, {{4, track(48000, 1, 7, 0, 100)}});
        const auto m = Movie::open(s, {.track = 4, .sound = of(other.d), .ahead = 4}, why);
        std::vector<std::int16_t> x(2 * 4800);
        CHECK(m->sound(x.data(), 4800) == 4800 && level(x, 7, 7));
        for (int n = 0; n < kPictures; ++n) CHECK(is_picture(m->next(), n));
    }
    for (int k = 0; k < 20; ++k) {  // skipped: let go at any moment
        const auto m = Movie::open(s, {}, why);
        for (int n = k; n > 0; --n) m->next();
    }
    // cut short: the pictures that are there (the last may not be whole), then over
    Pss alone;
    alone.make(video, {});
    Bytes cut = alone.d;
    cut.resize(cut.size() / 2);
    int n = 0;
    {
        const auto m = Movie::open(of(cut), {}, why);
        while (m->next() != nullptr) ++n;
        CHECK(n > kPictures / 5 && n < kPictures);
    }
    // damaged here and there: played to its end, most of its pictures
    for (int k = 0; k < 30; ++k) {
        Bytes hurt = video;
        for (int i = 0; i < 1 + k / 3; ++i) hurt[200 + p.rng() % (hurt.size() - 200)] ^= static_cast<std::uint8_t>(1u << p.rng() % 8);
        Pss q;
        q.make(hurt, {{0, track(48000, 2, 1, 1, 160)}});
        const auto m = Movie::open(of(q.d), {}, why);
        CHECK(m != nullptr);
        if (m == nullptr) continue;
        for (n = 0; m->next() != nullptr; ++n) {}
        if (n < kPictures - 12 - k) std::fprintf(stderr, "(%d places damaged: %d pictures of %d)\n", 1 + k / 3, n, kPictures);
        CHECK(n >= kPictures - 12 - k && n <= kPictures + 12);
        std::vector<std::int16_t> x(2 * 200000);
        CHECK(m->sound(x.data(), 200000) == 160 * 32 * 28);
    }
    // none in it; not to be read
    Pss none;
    none.make({}, {{0, track(48000, 2, 1, 1, 9)}});
    CHECK(Movie::open(of(none.d), {}, why) == nullptr && why == "no pictures in it" && Movie::open({}, {}, why) == nullptr);
    Source bad = s;
    bad.read = [](std::uint64_t, void*, std::size_t) { return false; };
    CHECK(Movie::open(bad, {}, why) == nullptr && why == "the movie cannot be read");
    bad = s;
    bad.bytes += 1 << 20;  // (the disc fails near the end)
    const auto m = Movie::open(bad, {}, why);
    for (n = 0; m != nullptr && m->next() != nullptr; ++n) {}
    CHECK(m == nullptr || n <= kPictures);
}
#else
void pictures() {
    std::string why;
    Pss p;
    p.make({0, 0, 1, 0xb3, 0x0a, 0, 0x60, 0x15}, {});
    CHECK(Movie::open(of(p.d), {}, why) == nullptr && why.find("decoder") != std::string::npos);  // (the game goes on as if it had been skipped)
}
#endif
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::printf("movie_test <scratch file>\n"), 2;
    sound(argv[1]);
    colours();
    pictures();
    std::printf("movie: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}
