// rac/movie/movie.h: a game's movie played natively (docs/native-engine.md, N8): from a file, or a part of one, to pictures and
// 48 kHz sound. No IPU, no disc, no SPU2: what the games' files are is all that is left of them.
//
// The files are PSS: an MPEG-2 program stream whose private stream 1 carries a sound track per language, SPU2 ADPCM.
// A thread of the movie's own reads, decodes a few pictures ahead and keeps no more than it needs: the game's takes what is ready.
// scene::MovieRenderer (rac/scene/movie_renderer.h) draws a Picture.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rac::movie {

// Where a movie's bytes are. `read` is called from the movie's thread (and from open's caller, never both at once)
struct Source {
    std::function<bool(std::uint64_t at, void* to, std::size_t bytes)> read;
    std::uint64_t bytes = 0;  // 0: nothing
};
// A file, or `bytes` of it from `at` on (a disc's image); bytes 0: to its end. An empty Source when it cannot be opened
Source file_source(const std::string& path, std::uint64_t at = 0, std::uint64_t bytes = 0);

// 4:2:0, studio range, no padding: the rows of y, then those of cb, then cr
struct Picture {
    int width = 0, height = 0;
    std::int64_t number = -1;  // from 0
    std::vector<std::uint8_t> planes;
    int half_width() const { return (width + 1) / 2; }
    int half_height() const { return (height + 1) / 2; }
    std::size_t cb() const { return static_cast<std::size_t>(width) * static_cast<std::size_t>(height); }
    std::size_t cr() const { return cb() + static_cast<std::size_t>(half_width()) * static_cast<std::size_t>(half_height()); }
};
// The picture as the console's IPU gives it (BT.601 in its integers), alpha 0xff: for what draws on it, or without MovieRenderer, which does
// the same on the GPU. `out`: width * height * 4 bytes
void to_rgba(const Picture& picture, std::span<std::uint8_t> out);

struct Options {
    int track = 0;        // the sound's; one the movie does not have: the first it has
    Source sound;         // (when it has bytes) the sound from this PSS instead: the same movie of another release
    int ahead = 4;        // pictures decoded before they are asked for
};

class Movie {
public:
    // Null when it cannot be played, `why` says it. Reads as far as the first picture's header
    static std::unique_ptr<Movie> open(Source source, Options options, std::string& why);
    ~Movie();
    Movie(const Movie&) = delete;
    Movie& operator=(const Movie&) = delete;

    int width() const;
    int height() const;
    double rate() const;  // pictures a second

    // The next picture, or the one due `seconds` after the start (those before it are let go; asked again, the same). Valid until the next
    // call of either. Null: the movie is over, the last one's time included. They wait when the decoder is behind
    const Picture* next();
    const Picture* at(double seconds);
    bool over() const;

    // Takes the sound's next `frames`, stereo at 48 kHz: how many there were (less: its end). From any one thread. It waits as they do
    int sound(std::int16_t* to, int frames);
    double sound_seconds() const;  // how much was taken: the clock of a game that goes by its sound

private:
    struct Impl;
    explicit Movie(std::unique_ptr<Impl> p);
    std::unique_ptr<Impl> p_;
};

// For a game's setup, with no movie playing. The tracks a PSS has; one of them whole, 48 kHz stereo (empty: it has none such)
std::vector<int> sound_tracks(const Source& source);
std::vector<std::int16_t> sound_track(const Source& source, int track);
// The time code of its last group of pictures (the 25 bits of MPEG-2's); -1: none. Two releases' movies with the same one are the same cut
std::int32_t last_time_code(const Source& source);

}  // namespace rac::movie
