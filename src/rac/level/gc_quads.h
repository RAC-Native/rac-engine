// rac/level/gc_quads.h: the flat things RAC3's code draws besides its particles, as the native effect renderer's quads: the round shadows
// under things (a list the game fills every frame) and whatever it hands its drawer of one quad. Their textures are those of
// the effects, after the particles' (particle_textures): draw them with a ParticleDrawer, the shadows before the particles. Only RAC3's have been read.
#pragma once

#include <rac/level/gc_particles.h>

#include <cstdint>
#include <span>
#include <vector>

namespace rac::level {

struct QuadTables {
    std::uint32_t shadow_count = 0;  // how many this frame (at most 32)
    std::uint32_t shadows = 0;       // the list itself: 32 bytes each, where (and how wide, to each side), the ground's normal
    std::uint32_t textures = 0;      // the game's records of the effects' textures, 16 bytes each: its TEX0 once it was used, or 0
    std::uint32_t texture_count = 0, first_texture = 0;  // how many there are, and the first's number (set_textures)
    void set_textures(const ParticleTextures& t) { first_texture = t.effects, texture_count = static_cast<std::uint32_t>(t.all.size()) - t.effects; }
};
// The frame's round shadows, added to `out`: after the mobys are done, before the game's next frame empties the list
void read_shadows(std::span<const std::uint8_t> memory, const QuadTables& t, const scene::View& view, std::vector<scene::EffectQuad>& out);

// What the game hands its drawer of one quad: its record, 0x90 bytes (four corners of 16 bytes, their colours, their texture coordinates,
// the GS's CLAMP, TEX0, TEX1 and ALPHA), and where it is placed (four rows of 16 bytes; 0: its corners are the world's). For a hook on
// that call. False: its texture is not one of the effects', or it mixes in a way that is neither of the two known: the game's to draw
bool read_quad(std::span<const std::uint8_t> memory, const QuadTables& t, std::uint32_t record, std::uint32_t place, const scene::View& view, scene::EffectQuad& out);

}  // namespace rac::level
