// tests/movie/compare.cpp: compare <iso> <GPU index, or -> [<movies at most>]: every movie of a game's disc played by
// rac/movie and by the games' own stand-in (rac::ps2's group movie, rac1's form): the same pictures, sound, tracks and end. With a GPU,
// scene::MovieRenderer's colours too. Exit 0: pass
#include <rac/movie/movie.h>
#include <rac/ps2/movie_hw.h>
#include <rac/scene/shaders.h>
#include <rac/vk/gpu_vk_device.h>

#include "../gpu_vk/headless.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>

using namespace rac;

namespace {
std::ifstream g_disc;
int g_bad = 0;
void bad(const char* what, long long at) {
    if (++g_bad <= 20) std::printf("BAD: %s (%lld)\n", what, at);
}
double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Found {
    std::uint64_t at, bytes;
};
// The movies on a disc: from a pack with a system header after it, at a sector's start, to the stream's end
std::vector<Found> movies(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::vector<Found> out;
    std::vector<std::uint8_t> d(4 << 20);
    std::uint64_t at = 0;
    bool in = false;
    while (f) {
        f.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(d.size()));
        const auto n = static_cast<std::size_t>(f.gcount()) / 2048 * 2048;
        for (std::size_t s = 0; s < n; s += 2048) {
            const std::uint8_t* p = &d[s];
            const std::uint8_t kPack[4] = {0, 0, 1, 0xba}, kSystem[4] = {0, 0, 1, 0xbb}, kEnd[4] = {0, 0, 1, 0xb9};
            if (!in && std::memcmp(p, kPack, 4) == 0 && (p[4] & 0xc0) == 0x40 && std::memcmp(p + 14 + (p[13] & 7), kSystem, 4) == 0) out.push_back({at + s, 0}), in = true;
            if (in)
                for (std::size_t i = 0; i + 4 <= 2048 && in; ++i)
                    if (std::memcmp(p + i, kEnd, 4) == 0 && (i + 4 == 2048 || std::all_of(p + i + 4, p + 2048, [](std::uint8_t b) { return b == 0 || b == 0xff; })))
                        out.back().bytes = at + s + i + 4 - out.back().at, in = false;
        }
        at += n;
        if (n == 0) break;
    }
    if (!out.empty() && out.back().bytes == 0) out.pop_back();
    return out;
}
}  // namespace

namespace GAME_NS {  // (the stand-in's disc)
bool disc_open(const std::string&) { return true; }
bool disc_is_open() { return true; }
bool disc_read(std::uint32_t lba, std::uint32_t sectors, void* to) {
    g_disc.clear();
    g_disc.seekg(static_cast<std::streamoff>(lba) * 2048);
    return static_cast<bool>(g_disc.read(static_cast<char*>(to), static_cast<std::streamsize>(sectors) * 2048));
}
}  // namespace GAME_NS
namespace old = GAME_NS;

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string iso = argv[1];
    g_disc.open(iso, std::ios::binary);
    if (!g_disc) return std::printf("no disc %s\n", argv[1]), 2;
    gpu_test::Headless headless;
    std::unique_ptr<gpu::Device> dev;
    std::unique_ptr<scene::MovieRenderer> renderer;
    const scene::SceneShaders ids = scene::scene_shader_ids(1);
    const std::vector<gpu::ShaderBlob> blobs = scene::scene_shaders(1);
    gpu::Buffer* back = nullptr;
    gpu::Image* view = nullptr;
    constexpr std::uint32_t kW = 1280, kH = 720;
    if (argv[2][0] != '-') {
        std::string why;
        if (!headless.init(std::atoi(argv[2]), why)) return std::printf("no GPU: %s\n", why.c_str()), 2;
        dev = vk::create_gpu_device(headless.c);
        gpu::ShaderTable table;
        table.blobs = blobs.data(), table.count = static_cast<std::uint32_t>(blobs.size());
        if (dev == nullptr || !dev->init(table, 2, why)) return std::printf("no GPU: %s\n", why.c_str()), 2;
        std::printf("on %s\n", headless.name.c_str());
        renderer = std::make_unique<scene::MovieRenderer>(*dev, ids.movie, 2);
        view = dev->make_image(gpu::ImageKind::Target, kW, kH, 1, 1);
        back = dev->make_buffer(gpu::BufferKind::Readback, std::uint64_t{kW} * kH * 4);
    }
    const std::vector<Found> all = movies(iso);
    std::printf("%zu movies\n", all.size());
    const std::size_t most = argc > 3 ? static_cast<std::size_t>(std::atoi(argv[3])) : all.size();
    long long pictures = 0, samples = 0, drawn = 0;
    double old_ms = 0, seconds = 0;
    std::vector<double> gpu_ms;
    std::vector<std::uint8_t> theirs, ours;
    for (std::size_t m = 0; m < std::min(most, all.size()); ++m) {
        const Found& f = all[m];
        const auto lba = static_cast<std::uint32_t>(f.at / 2048), bytes = static_cast<std::uint32_t>(f.bytes);
        const movie::Source from = movie::file_source(iso, f.at, f.bytes);
        const int track = m % 3 == 2 ? 9 : static_cast<int>(m % 3) * 2;  // (9: one it has not)
        movie::Options o;
        o.track = track;
        std::string why;
        const bool opened = old::movie_hw_open(lba, bytes, track);
        auto mine = movie::Movie::open(from, o, why);
        if (opened != (mine != nullptr)) bad(("opened by one alone: " + why).c_str(), static_cast<long long>(m));
        if (!opened || mine == nullptr) {
            old::movie_hw_close();
            continue;
        }
        if (mine->width() != old::movie_hw_width() || mine->height() != old::movie_hw_height() || std::abs(mine->rate() - old::movie_hw_fps()) > 0.01) bad("another size or rate", static_cast<long long>(m));
        long long count = 0, sound = 0;
        bool sound_over = false;
        for (;; ++count) {
            const double t0 = now_ms();
            const bool more = old::movie_hw_next_picture(theirs);
            if (more) old::movie_hw_show(theirs, old::movie_hw_width(), old::movie_hw_height());
            old_ms += now_ms() - t0;
            const movie::Picture* p = mine->next();
            if (more != (p != nullptr)) {
                bad("one is over before the other, at picture", count);
                break;
            }
            if (!more) break;
            ours.resize(theirs.size());
            movie::to_rgba(*p, ours);
            for (std::size_t i = 3; i < theirs.size(); i += 4) theirs[i] = 0xff;
            if (p->number != count || ours != theirs) bad("another picture", count);
            if (dev != nullptr && count % 97 == 0) {
                const int slot = static_cast<int>(count % 2);
                dev->wait_slot(slot);
                dev->begin_slot(slot);
                const double t1 = now_ms();
                renderer->begin_frame(slot);
                if (!renderer->picture(p->planes, p->width, p->height)) bad("not converted", count);
                gpu_ms.push_back(now_ms() - t1);
                // (as large as it is, then over a view)
                const gpu::Rect as_is{8, 4, static_cast<std::uint32_t>(p->width), static_cast<std::uint32_t>(p->height)};
                const float black[4] = {0, 0, 0, 1};
                dev->begin_rendering(view, nullptr, black, nullptr);
                if (!renderer->draw(as_is)) bad("not drawn", count);
                dev->end_rendering();
                dev->read_image(view, back, 0);
                dev->submit_slot(slot);
                dev->wait_slot(slot);
                bool same = true;
                for (std::uint32_t y = 0; y < as_is.h; ++y) same = same && std::memcmp(back->ptr + ((y + 4) * std::size_t{kW} + 8) * 4, &ours[y * std::size_t{as_is.w} * 4], as_is.w * 4) == 0;
                if (!same) bad("other colours on the GPU, at picture", count);
                ++drawn;
            }
            std::int16_t a[1601 * 2], b[1601 * 2];
            const int na = old::movie_hw_audio_take(a, 1601), nb = mine->sound(b, 1601);
            if (na != nb || std::memcmp(a, b, static_cast<std::size_t>(na) * 4) != 0) bad("another sound, at picture", count);
            sound += na, sound_over = na < 1601;
        }
        while (!sound_over) {
            std::int16_t a[4096 * 2], b[4096 * 2];
            const int na = old::movie_hw_audio_take(a, 4096), nb = mine->sound(b, 4096);
            if (na != nb || std::memcmp(a, b, static_cast<std::size_t>(na) * 4) != 0) bad("another end of the sound, movie", static_cast<long long>(m));
            sound += na, sound_over = na < 4096 || nb < 4096;
        }
        if (static_cast<int>(old::movie_hw_last_time_code(lba, bytes)) != movie::last_time_code(from)) bad("another time code, movie", static_cast<long long>(m));
        std::printf("%zu: sector %u, %.1f MB, %d x %d, %.2f a second: %lld pictures, %.1f s of sound (track %d)\n", m, lba, static_cast<double>(bytes) / 1e6, mine->width(), mine->height(), mine->rate(), count,
                    static_cast<double>(sound) / 48000, track);
        std::fflush(stdout);
        pictures += count, samples += sound, seconds += static_cast<double>(count) / mine->rate();
        // (a movie left halfway, and by the time)
        mine = movie::Movie::open(from, o, why);
        if (const movie::Picture* p = mine != nullptr ? mine->at(1.0) : nullptr; p != nullptr) {
            if (p->number != static_cast<std::int64_t>(mine->rate() + 1e-6) || mine->at(1.0) != p || mine->at(0.5) != p) bad("not the picture due, movie", static_cast<long long>(m));
            if (mine->at(static_cast<double>(count) / mine->rate() + 0.01) != nullptr || !mine->over()) bad("not over at its end, movie", static_cast<long long>(m));
        } else if (count > 40) {
            bad("nothing at a second, movie", static_cast<long long>(m));
        }
        old::movie_hw_close();
        if (m == 0) {  // (the setup's)
            std::vector<std::uint8_t> whole(bytes);
            from.read(0, whole.data(), whole.size());
            const std::vector<int> tracks = old::movie_hw_file_tracks(whole.data(), whole.size());
            if (tracks != movie::sound_tracks(from)) bad("other tracks", 0);
            for (const int t : tracks) {
                std::vector<std::int16_t> pcm;
                old::movie_hw_file_track(whole.data(), whole.size(), t, pcm);
                if (pcm != movie::sound_track(from, t)) bad("another whole track", t);
            }
            std::printf("its tracks:");
            for (const int t : tracks) std::printf(" %d", t);
            std::printf("\n");
        }
    }
    std::printf("%lld pictures (%.0f s), %.0f s of sound, %lld drawn; on the game's thread %.2f ms a picture before", pictures, seconds, static_cast<double>(samples) / 48000, drawn, old_ms / static_cast<double>(std::max(pictures, 1LL)));
    if (!gpu_ms.empty()) {
        const double first = gpu_ms[0];  // (its pipeline is made then)
        std::sort(gpu_ms.begin(), gpu_ms.end());
        std::printf("; to the GPU now %.3f in the middle, %.3f the ninth of ten, %.3f the first", gpu_ms[gpu_ms.size() / 2], gpu_ms[gpu_ms.size() * 9 / 10], first);
    }
    std::printf("\n%s\n", g_bad == 0 && pictures != 0 ? "good" : "bad");
    if (dev != nullptr) {
        renderer.reset();
        dev->destroy(view), dev->destroy(back);
    }
    return g_bad != 0 || pictures == 0;
}
