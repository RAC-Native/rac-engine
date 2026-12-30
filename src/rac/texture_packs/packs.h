#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rac::packs {
using Bytes = std::vector<std::uint8_t>;
struct Pack {
    std::string id, name;
    std::filesystem::path source; // replacements or a serial archive
};
struct Image {
    std::uint32_t w = 0, h = 0;
    std::vector<std::vector<std::uint32_t>> mips; // little endian RGBA, original GS alpha
    bool generated = false, opaque = true;
};
using Picture = std::shared_ptr<const Image>;

// One immediate entry of mods/. An empty game accepts all known serials (setup only).
std::vector<Pack> discover(const std::filesystem::path& entry, std::string_view game);
inline constexpr std::string_view external_prefix = "pcsx2@";
Pack external(std::string_view choice, std::string_view game);
void start(const std::vector<Pack>& ordered); // once, before rendering
bool enabled();
// Pick a complete mip range within the remaining allocation of a level or object table.
Picture fit(Picture picture, size_t& budget);
// One level upload. Register stable texture addresses before resolving any of them.
// The first pass hashes only. It never retains a level of decoded 4K images.
class Batch {
    struct State;
    std::unique_ptr<State> state;
    void note(const void*, unsigned, unsigned, std::span<const std::uint32_t, 256>, std::span<const Bytes>, unsigned);
    Picture choose(const void*);
public:
    Batch(const char* kind, int level, size_t fallback, unsigned percent);
    ~Batch();
    explicit operator bool() const { return bool(state); }
    template<class T> void add(const T& t, unsigned levels = 4) {
        if (state) note(&t, t.width, t.height, t.palette, t.mips, levels);
    }
    template<class T> Picture get(const T& t) { return state ? choose(&t) : Picture{}; }
};

std::string normalize(std::string_view stem);

// T8 rows with a CT32 CSM1 palette. Only levels belonging to this texture may be supplied.
Picture find(std::uint32_t w, std::uint32_t h, std::span<const std::uint32_t, 256> palette, std::span<const Bytes> levels, unsigned limit = 4,
             unsigned psm = 19);
template <class T> Picture lookup(const T& t, unsigned levels = 4) {
    return enabled() ? find(t.width, t.height, t.palette, t.mips, levels) : Picture{};
}
// A sky arrives one draw at a time. Start remaining at SIZE_MAX for a new level.
Picture sky(unsigned w, unsigned h, std::span<const std::uint32_t, 256> palette, const Bytes& rows, size_t& remaining);

// Pixels for a fixed-size consumer. Native scene shaders use 255 for opaque, the GS uses 128.
void copy(const Image& image, unsigned mip, unsigned w, unsigned h, std::uint32_t* dest, bool native);
bool decode(std::span<const std::uint8_t> file, Image& image);
} // namespace rac::packs
