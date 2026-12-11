// What rac2's GPU core reached outside the GS (docs/gs.md section 10), as the engine's core reaches it.
//   - The MRP (rac2's runtime/mrp): the core's MRP code is kept, compiled with RAC_GS_GPU_MRP (G4: rac2's MRP headers and code
//     behind these hooks); without it, the default, the ties' and tfrags' paths are left out and the rest of the MRP stays off
//     (its switches, RAC2_RENDERER=mrp's, never on: caps().mrp is false on a device without init_mrp).
//   - What the game reads from a primitive's marks (rac2: moby, wide, sub, fx, fx_id; the replica keeps them as Primitive::marks).
//   - The VU1 program that kicked a primitive (its code's hash), the HUD's squeeze, the race checker (testing).
// Each null answer is what rac2's core sees with the MRP off (tests/gs/rac2_core_stubs.cpp's), so G2b compares like with like.
#pragma once

#include <rac/gs/gs_replica.h>

#include <atomic>
#include <cstdint>

#ifndef RAC_GS_GPU_MRP
#define RAC_GS_GPU_MRP 0
#endif
#if RAC_GS_GPU_MRP
// (the game's header: its MRP's records' types and the functions that read them, as rac::gs_gpu::mrp:: and
// rac::gs_gpu::formats:: -- rac2's: tests/gs/g4/rac_gs_gpu_mrp.h)
#include <rac_gs_gpu_mrp.h>
#endif

namespace rac::gs_gpu {

// A primitive's marks, as the game reads them (rac2's gs_emu Primitive fields)
struct PrimMarks {
    bool moby = false;  // kicked by the moby VU1 program
    bool wide = false;  // from a substituted chain: drawn past the frame's sides
    std::uint8_t sub = 0;  // 1 from a substitute, 2 from the real range it stands for
    std::uint8_t fx = 0;   // kicked inside an effects range: its kind
    std::uint32_t fx_id = 0;
};

struct Hooks {
    virtual ~Hooks() = default;
    virtual PrimMarks marks(const gs::Primitive& p) { (void)p; return {}; }
    // the VU1 program at micro page `page` (its code's hash; 0 unknown)
    virtual std::uint64_t program_hash(std::uint32_t page) { (void)page; return 0; }
    // the HUD's horizontal squeeze (rac2's widescreen HUD: 1 none)
    virtual float hud_squeeze() { return 1.0f; }
    // (testing) the local memory's bytes [lo, hi) read or written by the drawing (rac2's RAC2_RACE_CHECK); null: none
    virtual bool race_checking() { return false; }
    virtual void race_check(std::uint32_t lo, std::uint32_t hi, bool write, const char* what) { (void)lo, (void)hi, (void)write, (void)what; }
    // ---- the MRP (null: off) ----
    virtual int chain_2d_mode() { return 0; }
    virtual int moby_draw_mode() { return 0; }
    virtual bool texture_assets_start() { return false; }
    virtual bool texture_assets_ready() { return false; }
    virtual bool world_native_on() { return false; }
    virtual bool world_assets_start() { return false; }
    // the view's tangents (the MRP's ambient occlusion's projection; 0: unknown)
    virtual float view_tan_x() { return 0.0f; }
    virtual float view_tan_y() { return 0.0f; }
};

// The game's hooks (null: the defaults above). Set before the core is made, kept for its life.
void set_hooks(Hooks* h);
Hooks& hooks();

// The names rac2's core calls them by
namespace mrp {
#if !RAC_GS_GPU_MRP
struct Texture;  // (an exported texture: the game's, RAC_GS_GPU_MRP's)
#endif
inline int chain_2d_mode() { return hooks().chain_2d_mode(); }
inline int moby_draw_mode() { return hooks().moby_draw_mode(); }
inline bool texture_assets_start() { return hooks().texture_assets_start(); }
inline bool texture_assets_ready() { return hooks().texture_assets_ready(); }
inline bool world_native_on() { return hooks().world_native_on(); }
inline bool world_assets_start() { return hooks().world_assets_start(); }
}  // namespace mrp
namespace vu1 {
inline std::uint64_t program_hash(std::uint32_t page) { return hooks().program_hash(page); }
}  // namespace vu1

}  // namespace rac::gs_gpu

#define RAC2_PROF_ZONE(stage) ((void)0)
