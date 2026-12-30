#pragma once
namespace rac::packs { struct Source; }
// rac/gs/gs_replica.h -- the PS2's Graphics Synthesizer as the games' native ports keep it (docs/gs.md): the GS registers, the
// GIF paths' tags (PACKED / REGLIST / IMAGE), the 4 MB local memory with its page / block / column layouts, the host <-> local
// transfers, the textures decoded as the memory holds them at each kick (CLUT, TEXA, the mip levels' TEX0) with a cache by the
// bytes they read, and each drawing kick kept as a primitive with the drawing state it was kicked with. The replica draws no
// pixels: a host (gs_raster.h, or a GPU core) draws its primitives.
//
// From rac2-native-game's runtime/gs/gs_emu (polish 9883cd7), namespace rac2::gs. Left in rac2 (docs/gs.md sections 7, 8): the
// VIF1 chain's substitutes, skip and effects ranges (the walk is here: its policy through Hooks, the VU1 through Vif1), the MRP's
// records (ties, tfrags, the sky), the 2D's reader, the
// wide picture's rules (squeeze_2d), the frame's IMAGE transfers as primitives of type 7. What the game adds reaches the replica
// through Hooks.
//
// Env (RAC_ENV): GS_CHECK (testing: 1 the texture decode's fast loops against texel(), 2 the uploads' against write_pixel),
// NO_TEX_CONTENT (testing: no decode taken by content), TEX_CONTENT_AT (testing: 1 by content only at the addresses it was decoded
// from), TEX_STATS (testing: decode counts on stderr), PACKED_TRIS (testing: 0
// the VU programs' triangle tags read a quadword at a time, 2 both ways, compared).
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac::gs {

constexpr uint32_t kVram = 4u * 1024 * 1024;

struct Vertex {
    float x = 0, y = 0;  // pixels, XYOFFSET removed
    uint32_t z = 0;
    uint8_t r = 0, g = 0, b = 0, a = 0;
    float q = 1.0f, s = 0, t = 0;  // ST / Q
    float u = 0, v = 0;            // UV, texels
    uint8_t fog = 0;
};

// The drawing state a primitive was kicked with (raw GS register values, the context's).
struct DrawState {
    uint64_t prim = 0, tex0 = 0, tex1 = 0, clamp = 0, alpha = 0, test = 0, scissor = 0;
    uint64_t texa = 0, fba = 0, frame = 0, zbuf = 0, colclamp = 0, pabe = 0, fogcol = 0, dthe = 0;
    uint64_t miptbp1 = 0;   // MIPTBP1: the mip levels 1..3's bases / widths
    uint64_t xyoffset = 0;  // XYOFFSET of the context: the kicked X / Y are the vertices' x / y x 16 + its x / y
};

// A texture as the local memory held it when a primitive sampled it (TEX0's size, CLUT and TEXA applied, RGBA with the raw
// alpha): the memory is rewritten during a frame, so a texture is read at its draw, as the GS does.
struct TexImage {
    uint64_t id = 0;    // unique per decode
    uint64_t prev = 0;  // the decode of the same TEX0/TEXA this one replaces (its memory changed), 0 none
    int w = 0, h = 0;
    std::vector<uint32_t> px;
    bool absent = false;  // (Gs::set_absent_levels) a mip level the game did not load, stood in for: not the memory's
    // Keep px unchanged for transfer checks, asset recognition and the host's UI.
    std::shared_ptr<const rac::packs::Source> pack_source{};
    std::vector<uint32_t> replacement{};
    const std::vector<uint32_t>& display() const { return replacement.empty() ? px : replacement; }
};

struct Primitive {
    // 0 point, 1 line, 2 line strip, 3 triangle, 4 strip, 5 fan, 6 sprite (assembled: 1 line, 3 triangle, 6 sprite). The
    // game's own kinds from 7 on (rac2: 7 a frame's picture, 8 the host's 3D, 9 a tie group, 10 a tfrag group): `record`,
    // `group`, `n`, `b0` are theirs.
    int type = 0;
    DrawState st;
    std::vector<Vertex> v;                // 2 (line, sprite) or 3 (triangle); a run of triangles: 3n
    std::shared_ptr<const TexImage> tex;  // textured: its texture at the kick (mipmapped: level mip_lo)
    bool tex_frame = false;               // textured, `tex` not decoded: the host reads it from a frame it holds (Hooks::tex_frame)
    // mipmapped (TEX1 MXL > 0): the levels mip_lo + 1 .. mip_lo + mip_n its pixels may sample, their TEX0
    int mip_lo = 0, mip_n = 0;
    uint64_t mip_tex0[3] = {};
    std::shared_ptr<const TexImage> mip_tex[3];
    bool vu = false;        // kicked by a VU1 program (XGKICK, PATH1)
    uint32_t vu_start = 0;  // the micro address of the VU1 program that kicked it
    bool clip = false;      // (the game's) the vertices in clip space, the GPU clips them (rac2's sky)
    // (the game's, Hooks::kick) its marks: a run of triangles (set_batch_runs) is one primitive only while they are the same
    // (rac2: moby, sub, wide, fx, fx_id)
    uint64_t marks = 0;
    // (the game's kinds) its record, held as long as the primitive; its group; the instances drawn and the first
    std::shared_ptr<const void> record;
    uint32_t group = 0, n = 1, b0 = 0;
};

class Gs;

// The VU1 side of the VIF1 stream: the game's VU1 (or rac::ps2's). The replica walks the VIF1 codes and runs DIRECT itself (PATH2);
// every other code (cycle, masks, UNPACK, MPG, the double buffer, the program starts) goes here, with its data.
struct Vif1 {
    virtual ~Vif1() = default;
    // The bytes of data the code takes after it (0: none)
    virtual uint32_t data_bytes(uint32_t code) = 0;
    // The code run on its data; a program's XGKICKs handed to `kick` (PATH1 GIF data, `start` the program's micro address -- the
    // game may add its own bits above the address: rac2 the program's index << 12)
    using Kick = std::function<void(const uint8_t* d, uint32_t qwc, uint32_t start)>;
    virtual void command(uint32_t code, const uint8_t* data, const Kick& kick) = 0;
};

// What a game adds to the replica. Every call is on the replica's thread, in the GIF data's order. The defaults: nothing.
struct Hooks {
    virtual ~Hooks() = default;
    // A drawing kick's primitive, its state, vertices and textures made, before the sink (`marks` 0): the game's marks and
    // rules; false: not drawn
    virtual bool kick(Gs& gs, Primitive& p) { (void)gs, (void)p; return true; }
    // A register written: by the GIF data (`gif`), or by the game (a record's A+D writes, write_reg outside gif())
    virtual void reg(Gs& gs, uint32_t r, uint64_t v, bool gif) { (void)gs, (void)r, (void)v, (void)gif; }
    // A GIF transfer, before the replica reads it (its path's tag in place, its register writes the data's: `reg`'s gif true);
    // true: the game took it, the replica reads none of it (the open run handed on)
    virtual bool gif(Gs& gs, const uint8_t* p, uint32_t qwc) { (void)gs, (void)p, (void)qwc; return false; }
    // A host -> local transfer starts (TRXDIR 0): its destination rectangle (BITBLTBUF's DBP / DBW / DPSM, TRXPOS's DSAX /
    // DSAY, TRXREG's RRW / RRH); its last pixel written
    virtual void upload(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
        (void)bp, (void)bw, (void)psm, (void)x, (void)y, (void)w, (void)h;
    }
    virtual void upload_done() {}
    // A local -> host transfer reads the memory at block `bp`: the host may put there what the GS would hold (its frame)
    virtual void store_image(uint32_t bp, uint32_t bw, uint32_t psm) { (void)bp, (void)bw, (void)psm; }
    // Whether the host reads TEX0's texture from a frame it holds (not decoded)
    virtual bool tex_frame(uint64_t tex0) { (void)tex0; return false; }
    // An upload changed `n` bytes at `a`, `before` as they were; whether uploads may take the fast loops (false: pixel by pixel,
    // each change seen here)
    virtual void pixel_changed(uint32_t a, uint32_t n, const uint8_t* before) { (void)a, (void)n, (void)before; }
    virtual bool fast_upload() { return true; }
    // (gif_chain_end) path `path`'s IMAGE tag waiting for data dropped by the game's own reader; whether there was one
    virtual bool drop_image(int path) { (void)path; return false; }
    // (testing) a texture decoded anew
    virtual void decoded(uint64_t tex0, const TexImage& img) { (void)tex0, (void)img; }
    // ---- the VIF1 chain (Gs::vif1_chain) ----
    // EE memory: `len` bytes at `addr`, or nullptr (the chain ends there)
    virtual const uint8_t* ee(uint32_t addr, uint32_t len) { (void)addr, (void)len; return nullptr; }
    // Whether the tag at `addr` is skipped: walked, its VIF codes and data not processed, its data not read (rac2: the MRP's
    // skip ranges). Pure: asked by capture_chain as well as by the walk
    virtual bool chain_skip(uint32_t addr) { (void)addr; return false; }
    // The walk at the tag at `addr`, before its codes (skipped: chain_skip's answer): the game's marks for what it kicks, its skip
    // range's program starts (Gs::vif1() and Gs::add_primitive)
    virtual void chain_tag(Gs& gs, uint32_t addr, bool skipped) { (void)gs, (void)addr, (void)skipped; }
    // The walk ended (its ranges cleared, rac2: the frame's picture taken)
    virtual void chain_end(Gs& gs) { (void)gs; }
    // (rac2's G6 step 3, docs/gs-g6.md) the open run about to be handed on (flush_run, whether or not one is open)
    virtual void flush(Gs& gs) { (void)gs; }
    // A drawing kick's primitive about to be made (vertex_kick: before its state and textures)
    virtual void draw_begin(Gs& gs) { (void)gs; }
    // Whether a VU1 program's triangle tags may be made at once (packed_tris; ANDed into Gs::packed_ok)
    virtual bool packed_ok() { return true; }
};

class Gs {
public:
    Gs();
    void set_hooks(Hooks* h) { hooks_ = h; }
    void reset_frame() { prims_.clear(); tag_left_ = 0; }
    // A GS register write (A+D / REGLIST / the PACKED forms' results).
    void write_reg(uint32_t reg, uint64_t value);
    // GIF packets of `qwc` quadwords at `p`, on the path gif_kicked / set_path chose (PATH3 by default).
    void gif(const uint8_t* p, uint32_t qwc);
    // The same from a path: `vu` a VU1 program's kick (PATH1, the program at micro address `start`), else VIF1's DIRECT
    // (PATH2) when `start` is kGifPath2, else the GIF channel (PATH3). Each path keeps its own tag in progress.
    static constexpr uint32_t kGifPath2 = 0xffffffffu;
    void gif_kicked(const uint8_t* p, uint32_t qwc, bool vu, uint32_t start) {
        vu_kick_ = vu;
        vu_start_ = start;
        gif_path_ = !vu && start == kGifPath2 ? 1 : 2;
        gif(p, qwc);
        gif_path_ = 2;
        vu_kick_ = false;
    }
    int gif_tag_path() const { return vu_kick_ ? 0 : gif_path_; }
    // Whether a VU1 program's triangle tags are made at once (packed_tris: with a sink and runs; PACKED_TRIS not 0; the hooks'
    // packed_ok)
    bool packed_ok() const;
    // ---- (rac2's G6 step 3: its own readers on the replica's state, docs/gs-g6.md) ----
    // A register set, nothing else done (no kick, no transfer, no hook)
    void set_reg_raw(uint32_t r, uint64_t v) { regs_[r & 0x7f] = v; }
    // The GIF parse's state: the registers, the vertex in progress and the queue, the transfer in progress, every path's tag
    struct PathTag {
        uint32_t left = 0, flg = 0, nreg = 1, reg = 0;
        uint64_t regs = 0;
    };
    struct ParseState {
        uint64_t regs[0x80] = {};
        Vertex cur;
        std::vector<Vertex> queue;
        bool xfer = false;
        uint32_t xx = 0, xy = 0;
        std::vector<uint8_t> xpend;
        uint32_t tag_left = 0, tag_flg = 0, tag_nreg = 1, tag_reg = 0;
        uint64_t tag_regs = 0;
        PathTag path_tags[3];
        int tag_path = 2;
    };
    void save_parse(ParseState& s) const;
    void restore_parse(const ParseState& s);
    // The local memory's bytes [a, a + n) changed (the textures read from them stale)
    void note_change(uint32_t a, uint32_t n);
    // An IMAGE transfer's data
    void image_data(const uint8_t* p, uint32_t bytes);
    // The open run handed to the sink (Hooks::flush first)
    void flush_run() {
        if (hooks_ != nullptr) hooks_->flush(*this);
        if (!run_open_) return;
        run_open_ = false;
        prim_sink_(run_);
    }
    void clear_queue() { queue_.clear(); }
    // Path `path`'s tag: its data left (quadwords, or REGLIST double words)
    uint32_t path_tag_left(int path) const { return path == tag_path_ ? tag_left_ : path_tags_[path].left; }
    // A new texture image's id (TexImage::id)
    uint64_t new_tex_id() { return ++tex_ids_; }
    // (measuring; any thread) what the texture caches hold: the decodes, their texels, the TEX0s known, the notes of those forgotten
    struct TexHeld {
        size_t images = 0, tex0s = 0, notes = 0;
        uint64_t texels = 0;
    };
    TexHeld textures_held() {
        std::lock_guard<std::recursive_mutex> lock(tex_mu_);
        return {tex_content_.size(), tex_snaps_.size(), tex_notes_.size(), tex_content_px_};
    }
    // (Deadlocked) a mip level whose base is block 0 -- the displayed frame's memory, never a texture's: how that game marks a level
    // it did not stream in -- stood in for by the next level, loaded, its texels repeated (TexImage::absent). Off by default: the
    // memory's, as the GS reads it. RAC_ENV("GS_ABSENT")=0 turns it off again.
    void set_absent_levels(bool on) { absent_on_ = on; }
    // The kicking VU1 program's micro address (gif_kicked's `start`)
    uint32_t vu_start() const { return vu_start_; }
    // A VIF1 chain ended: PATH2's IMAGE tag still waiting for its data is dropped; whether there was one
    bool gif_chain_end();

    // ---- VIF1 ----
    void set_vif1(Vif1* v) { vif1_ = v; }  // (none: the codes other than DIRECT are taken as having no data, and dropped)
    Vif1* vif1() const { return vif1_; }
    // The VIF1 DMA chain (source chain mode, tags with VIF codes) from `tag` (EE address, Hooks::ee), up to `end` (its last
    // tag + 1) when the chain has no END
    void vif1_chain(uint32_t tag, uint32_t end);
    // the same in two steps: the tags and data it reads captured (on the game's thread), then the chain run on the capture (any
    // thread: no EE memory read; Hooks::chain_skip as at the capture)
    struct ChainCapture {
        uint32_t tag = 0, end = 0;
        std::unique_ptr<uint8_t[]> bytes;  // (grown without zeroing: copied over at once)
        size_t size = 0, cap = 0;
        std::vector<std::array<uint32_t, 3>> spans;  // (EE address, offset in bytes, length; 0xffffffff: a null pointer)
    };
    void capture_chain(uint32_t tag, uint32_t end, ChainCapture& c) const;
    void vif1_chain(const ChainCapture& c);
    // VIF1 data as the DMAC hands it over: VIF codes and their data (the codes' DIRECT data quadword-aligned from `p`)
    void vif1_packet(const uint8_t* p, uint32_t bytes) { vif_stream(p, bytes); }
    // vif1_packet of a chain tag's quadword (its codes at 8 and 12) followed by `bytes` of data at `p`, without the two put together.
    // False, nothing done, when the code at 8 has data (it would begin inside the tag's quadword)
    bool vif1_packet_split(const uint8_t* tag16, const uint8_t* p, uint32_t bytes);
    // The GIF data of the VIF1 stream (DIRECT, the programs' XGKICKs) handed to `out` instead of read here: the GS's side on its own
    // thread, the VIF1 / VU1 on the caller's. vu: kicked by a VU1 program started at `start`. gif_kicked reads such data.
    using GifOut = void (*)(const uint8_t* p, uint32_t qwc, bool vu, uint32_t start);
    void set_gif_out(GifOut out) { gif_out_ = out; }
    uint64_t skipped_tags() const { return skipped_tags_; }
    // (the game, Hooks::chain_tag) a primitive into the kept list, in the primitives' order (rac2: type 8, the host's 3D)
    void add_primitive(Primitive&& p) { prims_.push_back(std::move(p)); }
    // The game's own primitive (one it makes from its records, not from GIF data: rac2's 2D calls, particles, sky), handed on
    // where a kick's would be: into the open run of triangles if it draws as the run does (runs), else after the run is closed
    // (!runs: straight to the sink). Its state, vertices, textures and marks are the game's (kick_textures makes the textures).
    void emit(Primitive& p, bool runs = true);

    const std::vector<Primitive>& primitives() const { return prims_; }
    // Each primitive handed to `sink` at its kick instead of kept (drawn there and then: a later texture read sees it). The
    // sink may move its contents out: the replica fills it again at the next kick
    using PrimitiveSink = std::function<void(Primitive&)>;
    void set_primitive_sink(PrimitiveSink sink) { prim_sink_ = std::move(sink); }
    // (with a sink) consecutive triangles of the same state and marks handed on as one primitive (type 3, 3n vertices) within
    // one gif() call
    void set_batch_runs(bool on) { batch_runs_ = on; }

    // A drawing changed the local memory's bytes [lo, hi): the textures read from them are decoded again
    void note_drawn(uint32_t lo, uint32_t hi);
    // A texel of the texture TEX0 `tex0` (CLUT applied, TEXA for 16/24 bit): RGBA, alpha raw (0x80 = 1).
    uint32_t texel(uint64_t tex0, uint64_t texa, int x, int y) const;
    uint8_t* vram() { return vram_.data(); }
    const uint8_t* vram() const { return vram_.data(); }
    uint64_t reg(uint32_t r) const { return regs_[r & 0x7f]; }
    static constexpr uint32_t kRegs = 0x80;
    void regs_get(uint64_t* out) const { std::memcpy(out, regs_, sizeof regs_); }
    void regs_set(const uint64_t* in) { std::memcpy(regs_, in, sizeof regs_); }
    uint64_t generation() const { return gen_; }  // bumped by every upload into the local memory
    // Local memory addressing (bytes; PSMT4: half bytes) of pixel (x, y) in a buffer at block `bp` of width `bw` (x 64).
    static uint32_t addr32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
    static uint32_t addr16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, bool s);
    static uint32_t addr8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
    static uint32_t addr4(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);  // half bytes
    uint32_t read_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const;
    // (another thread's: the drawing's) the same, the read not noted for the texture decode in progress
    uint32_t read_pixel_untracked(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const;
    // n pixels of row y from x0 on, as read_pixel_untracked would read them, the swizzle worked out once a block's row
    void read_row(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t y, uint32_t x0, uint32_t n, uint32_t* out) const;
    // read_row's rows from another copy of the local memory, `mem` (4 MiB: a GPU core's own)
    static void read_row_in(const uint8_t* mem, uint32_t psm, uint32_t bp, uint32_t bw, uint32_t y, uint32_t x0, uint32_t n, uint32_t* out);
    void write_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v);
    void write_pixel_raw(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v);
    // A w x h CT32 picture written at block bp (bw x 64 wide) at once, the memory's change noted once
    void write_ct32_rect(uint32_t bp, uint32_t bw, uint32_t w, uint32_t h, const uint32_t* px);
    std::shared_ptr<const TexImage> texture_at_kick(uint64_t tex0, uint64_t texa);
    bool decode_fast(uint64_t tex0, uint64_t texa, TexImage& img) const;  // (texel()'s loops by format, with the read ranges)
    // A primitive's textures at its kick (mipmapped: its levels'); `frame_hook`: Hooks::tex_frame asked
    void kick_textures(Primitive& p, bool frame_hook = true);
    // The drawing state of context `ctx` for PRIM `prim` and XYOFFSET `off`
    void fill_state(DrawState& s, uint64_t prim, int ctx, uint64_t off) const;
    static bool mipmapped(const DrawState& s);
    static bool mip_two(uint64_t tex1);
    int mip_level(uint64_t tex1, float q);
    // mip_level's arithmetic with TEX1's fields worked out once (for many Qs of one state: no memo)
    struct LodConst {
        uint64_t tex1 = 0;
        uint32_t mxl = 0;
        float k = 0, scale = 1;
        bool two = false, fixed = false;
    };
    static LodConst lod_const(uint64_t tex1);
    static int mip_level_c(const LodConst& c, float q);
    static uint64_t mip_level_tex0(const DrawState& s, int level);
    void mip_textures(Primitive& p, int lo, int hi);

    // The local -> host transfer (TRXDIR 1): the pixels of BITBLTBUF's source rectangle, packed as its format packs them.
    bool image_read_pending() const { return rd_left_ != 0; }
    uint32_t read_image(uint8_t* dst, uint32_t qwc);  // up to `qwc` quadwords of it into `dst`; the quadwords given
    uint64_t finish_count() const { return finish_count_; }  // FINISH's writes so far

private:
    template <bool kTrack>
    uint32_t read_pixel_t(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const;
    void vertex_kick(const Vertex& v, bool draw);
    void sink_prim(Primitive& p);
    // (gif) a PACKED tag of ST, RGBAQ, XYZF2 vertices, whole in this transfer: its triangles made at once (packed_tris_check:
    // both ways, compared: PACKED_TRIS=2)
    void packed_tris(const uint8_t* q, uint32_t nloop);
    void packed_tris_check(const uint8_t* q, uint32_t nloop);
    std::vector<Vertex> fv_;
    std::vector<uint8_t> fadc_;
    std::vector<int8_t> flv_;
    void packed(const uint8_t* q, uint32_t reg);
    bool image_data_fast(const uint8_t* p, uint32_t bytes);  // (image_data's loops by format; false: not one of them)
    void start_image_read();
    void end_upload();
    void vif_stream(const uint8_t* p, uint32_t bytes);
    // (vif_stream's step) the code at p + i (its data from p + i + 4 on, `n` the stream's bytes): the index past it and its data;
    // UINT32_MAX in a skipped tag
    uint32_t vif_code(const uint8_t* p, uint32_t i, uint32_t n);
    void vif_kick(const uint8_t* d, uint32_t q, uint32_t start);
    template <class Mem>
    void chain_walk(uint32_t tag, uint32_t end, Mem&& mem);
    Vif1* vif1_ = nullptr;
    GifOut gif_out_ = nullptr;
    bool dry_ = false;  // the tag in hand is skipped
    uint64_t skipped_tags_ = 0;

    Hooks* hooks_ = nullptr;
    std::vector<uint8_t> vram_;
    uint64_t regs_[0x80] = {};
    Vertex cur_;  // RGBAQ / ST / UV / FOG accumulated
    std::vector<Vertex> queue_;
    // the host -> local transfer in progress
    bool xfer_ = false;
    uint32_t xx_ = 0, xy_ = 0;
    std::vector<uint8_t> xpend_;  // partial pixels between packets (24 bit)
    // the local -> host transfer in progress: its pixels packed, the bytes not yet read
    std::vector<uint8_t> rd_;
    size_t rd_pos_ = 0, rd_left_ = 0;
    uint64_t finish_count_ = 0;
    std::vector<Primitive> prims_;
    PrimitiveSink prim_sink_;
    uint64_t tex_uses_ = 0, draw_uses_ = 0;  // (note_drawn: a texture read since the last drawing starts a new log entry)
    bool draw_open_ = false;
    // the GIF tag in progress (its data left: quadwords, or REGLIST double words)
    uint32_t tag_left_ = 0, tag_flg_ = 0, tag_nreg_ = 1, tag_reg_ = 0;
    uint64_t tag_regs_ = 0;
    // (the tags of the paths not being read: tag_* above are path tag_path_'s; gif() swaps them)
    PathTag path_tags_[3];
    int tag_path_ = 2, gif_path_ = 2;
    void gif_switch_path(int path) {
        if (path == tag_path_) return;
        path_tags_[tag_path_] = {tag_left_, tag_flg_, tag_nreg_, tag_reg_, tag_regs_};
        const PathTag& t = path_tags_[path];
        tag_left_ = t.left, tag_flg_ = t.flg, tag_nreg_ = t.nreg, tag_reg_ = t.reg, tag_regs_ = t.regs;
        tag_path_ = path;
    }
    bool vu_kick_ = false;       // the GIF data being read comes from the VU1 (path 1)
    uint32_t vu_start_ = 0;      // (its program's micro address)
    bool reading_gif_ = false;   // (inside gif(): its register writes are the data's)
    Primitive kick_;             // (vertex_kick's primitive, handed to the sink)
    Primitive run_;              // (batch_runs_: the triangles of one state so far, not handed on yet)
    bool run_open_ = false, batch_runs_ = false;
    static constexpr size_t kRunMax = 3 * 256;  // (a run's vertices at most)
    // (vertex_kick's last LODs, by TEX1 and Q's bits: a strip's vertices come back in the next kicks)
    struct LodMemo {
        uint64_t tex1 = ~0ull;
        uint32_t q = 0;
        int level = 0;  // the level the LOD picks (MMIN 3 / 5: its floor)
    };
    LodMemo lod_memo_[4];
    unsigned lod_next_ = 0;
    uint64_t gen_ = 0;
    // the textures read since the memory last changed (TEX0 without CLD, TEXA) -> image, valid while the local memory it read,
    // [rd_lo, rd_hi), has not changed since `seq`
    struct TexSnap {
        uint64_t gen = ~0ull;
        std::shared_ptr<const TexImage> img;
        uint64_t seq = 0;
        uint32_t rd_lo[2] = {0, 0}, rd_hi[2] = {0, 0};  // the texture's bytes, and its CLUT's
        uint64_t last = 0;  // (tex_uses_ at its last use: snap_take)
        uint64_t id = 0;    // its image's, kept when the image is given back (TexImage::prev of the next decode)
        uint64_t key = 0;   // its image's in tex_content_, 0 none
    };
    struct TexKeyHash {
        size_t operator()(const std::pair<uint64_t, uint64_t>& k) const { return static_cast<size_t>((k.first * 0x9e3779b97f4a7c15ull) ^ (k.second + (k.first >> 29))); }
    };
    std::unordered_map<std::pair<uint64_t, uint64_t>, TexSnap, TexKeyHash> tex_snaps_;
    struct TexNote {  // what is kept of a TexSnap forgotten (snaps_trim)
        uint32_t rd_lo[2], rd_hi[2];
        uint64_t id, key;
    };
    std::unordered_map<std::pair<uint64_t, uint64_t>, TexNote, TexKeyHash> tex_notes_;
    TexSnap* last_snap_ = nullptr;  // (the last lookup's; the map's nodes do not move)
    uint64_t last_snap_tex0_ = 0, last_snap_texa_ = 0;
    uint64_t tex_ids_ = 0;
    // (set_absent_levels) a level not loaded, stood in for by the next one's texels: (that one's id, its size) -> the picture;
    // mip_textures' base when it is one (the caller's p.tex)
    std::shared_ptr<const TexImage> absent_level(const std::shared_ptr<const TexImage>& next, uint64_t tex0, uint64_t texa);
    std::shared_ptr<const TexImage> level_texture(const DrawState& s, int level, int mxl);
    // (an entry of an image decoded again is never asked for again, its id gone: past the budget the least recently used half dropped)
    struct AbsentPic {
        std::shared_ptr<const TexImage> img;
        uint64_t last = 0;  // (absent_uses_ at its last use)
    };
    std::unordered_map<std::pair<uint64_t, uint64_t>, AbsentPic, TexKeyHash> absent_;
    uint64_t absent_px_ = 0, absent_uses_ = 0;  // texels held by absent_; its lookups
    void absent_trim();
    std::shared_ptr<const TexImage> absent_base_;
    bool absent_on_ = false;
    // decodes by content: (TEX0's formats and sizes, TEXA, a hash of the bytes they read) -> image. Not the addresses: a texture loaded
    // again at another place is the same image, held once
    struct TexByContent {
        std::shared_ptr<const TexImage> img;
        uint64_t last = 0;  // tex_uses_ when last taken
        uint64_t tex0 = 0;  // the TEX0 it was decoded from
        bool shared = false;  // another TEX0 took it: a new decode of one of them does not replace it
    };
    std::unordered_map<uint64_t, TexByContent> tex_content_;
    // (texture_at_kick's caches: the replica's thread and the drawing one, a texture decoded again, both decode)
    struct TexMutex : std::recursive_mutex {  // (a copy of the replica: a mutex of its own)
        TexMutex() = default;
        TexMutex(const TexMutex&) : std::recursive_mutex() {}
        TexMutex& operator=(const TexMutex&) { return *this; }
    };
    TexMutex tex_mu_;
    uint64_t tex_snaps_px_ = 0;  // texels held by tex_snaps_ (an image two of them hold counted twice)
    void snap_take(TexSnap& s, std::shared_ptr<const TexImage> img, uint64_t key);
    void snaps_trim();
    uint64_t tex_content_px_ = 0;  // texels held by tex_content_
    uint64_t content_key(uint64_t tex0, uint64_t texa, const uint32_t lo[2], const uint32_t hi[2]) const;  // 0: too wide to hash
    std::shared_ptr<const TexImage> content_take(uint64_t key, uint64_t tkey, const TexImage* made);
    void content_put(uint64_t key, uint64_t tkey, const std::shared_ptr<const TexImage>& img);
    // the writes that changed the local memory's bytes: [lo, hi) per run of changes, numbered
    struct WrRange {
        uint64_t seq;
        uint32_t lo, hi;
    };
    std::vector<WrRange> wr_log_;
    uint64_t wr_seq_ = 0;    // the last number given
    uint64_t wr_floor_ = 0;  // the log is complete after this number
    bool wr_open_ = false;   // the last entry still takes changes
    bool snap_stale(const TexSnap& s) const;
    mutable bool rd_track_ = false;  // a texture decode notes the bytes it reads
    mutable uint32_t rd_lo_[2] = {0xffffffffu, 0xffffffffu}, rd_hi_[2] = {0, 0};
    mutable int rd_slot_ = 0;  // 0: the texture's pixels, 1: its CLUT
};

// The local memory's bytes [first, second) a transfer's rectangle writes: from its blocks (the whole pages' rows, for the depth
// formats), not wrapping past the memory's end
std::pair<uint32_t, uint32_t> transfer_bytes(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h);

}  // namespace rac::gs
