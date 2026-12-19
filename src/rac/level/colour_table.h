// rac/level/colour_table.h: the level's table of colours (scene::WorldMeshes::colours, WorldInstance::colours), kept up with the
// game's lighting, and what changed in it as a frame's Relit. One thread's; what take() gives is its own and may go to another.
//
// Runs of it are copies of the game's memory (the ground's, the shrubs': watch, then update once a frame) or a tie's mixes
// (formats::TieClass::mixes) of the colours the game gives it: light() with the instance's own, or light_detail() with a detail's as they were
// left for its packets.
#pragma once

#include <rac/facade/scene.h>
#include <rac/formats/tie_class.h>

#include <cstdint>
#include <span>
#include <vector>

namespace rac::level {

class ColourTable {
public:
    struct Changes {
        std::vector<std::uint32_t> rgba;
        std::vector<scene::Relit> relit;  // (into rgba: moved with it, not copied)
        Changes() = default;
        Changes(Changes&&) = default;
        Changes& operator=(Changes&&) = default;
        Changes(const Changes&) = delete;
        Changes& operator=(const Changes&) = delete;
    };
    void clear() { *this = {}; }
    // ---- ties: instances numbered as they are added ----
    std::uint32_t add_tie(const formats::TieClass& c);  // (kept by the caller) -> its first colour
    // False: not as many as its class has. `special`: formats::mixed
    bool light(std::uint32_t tie, std::span<const std::uint32_t> own, const std::uint32_t* special);
    // `words`: as TieClass::colour_of of that detail. Only that detail's are set by it
    bool light_detail(std::uint32_t tie, std::uint32_t detail, std::span<const std::uint32_t> words);
    bool lit(std::uint32_t tie, std::uint32_t detail) const { return tie < ties_.size() && (ties_[tie].lit >> detail & 1) != 0; }  // ever
    // ---- copies ----
    // `count` colours at `at` of the memory; `solid`: with an alpha of 1 whatever it says
    std::uint32_t watch(std::span<const std::uint8_t> memory, std::uint32_t at, std::uint32_t count, bool solid);
    void update(std::span<const std::uint8_t> memory);

    const std::vector<std::uint32_t>& table() const { return table_; }
    Changes take();  // since the last one

private:
    struct Run {  // of the table
        std::uint32_t first = 0, count = 0;
        bool changed = false;
    };
    struct Tie {
        const formats::TieClass* of;
        std::uint32_t run;
        std::uint8_t lit = 0;
    };
    struct Copy {
        std::uint32_t at, run;
        bool solid;
    };
    std::vector<Run> runs_;
    std::vector<Tie> ties_;
    std::vector<Copy> copies_;
    std::vector<std::uint32_t> table_, changed_;
    std::uint32_t add(std::uint32_t count);
    void change(std::uint32_t run);
    bool copy(const Copy& c, std::span<const std::uint8_t> memory);
};

}  // namespace rac::level
