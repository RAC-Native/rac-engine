// rac::screen's codec (codec.h, docs/screen-share.md)
#include "codec.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <type_traits>

namespace rac::screen {

void Planes::size(int width, int height) {
    w = width;
    h = height;
    y.resize(static_cast<size_t>(w) * h);
    cb.resize(static_cast<size_t>(w / 2) * (h / 2));
    cr.resize(cb.size());
}

namespace {

uint8_t byte(int v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); }

// ---- the numbers' coder: a binary range coder whose odds follow what came (11 bits, as LZMA's) ----

constexpr int kOddsBits = 11, kFollow = 4;
constexpr uint16_t kEven = 1 << (kOddsBits - 1);
constexpr uint32_t kTop = 1u << 24;

// the odds a packet starts with: one for each question (Ctx), learnt from the games' pictures (tests/net/screen_bench.cpp
// prints them when built with RAC_SCREEN_LEARN)
enum Ctx : int {
    kSkip = 0,                    // by the left and the upper block's (0 .. 2)
    kIntra = 3,                   // 1
    kMoveSize = 4,                // how far from the expected move, unary: 2 (across, down) x 10
    kCoded = 24,                  // a block has coefficients: luma by the neighbours' in the block 0 .. 2, chroma 3, 4; drawn anew + 5
    kMore = 34,                   // another coefficient after this place: 2 kinds (kept, anew) x 2 planes x 10 places
    kZero = 74,                   // this place is zero: the same
    kBig = 114,                   // larger than 1, 2 ..: 2 planes x 2 (the last was larger than 1) x 8
    kDcSize = 146,                // drawn anew: the mean's difference, unary: 2 planes x 12
    kContexts = 170
};
constexpr std::array<uint16_t, kContexts> kStart = {
#include "codec_odds.inc"
};
#ifdef RAC_SCREEN_LEARN
}
uint64_t g_learn[172][2];  // (tests/net/screen_bench.cpp: how often each answer came)
namespace {
#endif
using Odds = std::array<uint16_t, kContexts>;

class RangeWriter {
public:
    explicit RangeWriter(std::vector<uint8_t>& out) : out_(out) {}
    void bit(uint16_t& odds, int b) {
        const uint32_t bound = (range_ >> kOddsBits) * odds;
        if (b == 0) {
            range_ = bound;
            odds = static_cast<uint16_t>(odds + (((1 << kOddsBits) - odds) >> kFollow));
        } else {
            low_ += bound;
            range_ -= bound;
            odds = static_cast<uint16_t>(odds - (odds >> kFollow));
        }
        while (range_ < kTop) range_ <<= 8, shift();
    }
    void plain(uint32_t v, int bits) {
        while (bits-- > 0) {
            range_ >>= 1;
            if ((v >> bits) & 1) low_ += range_;
            while (range_ < kTop) range_ <<= 8, shift();
        }
    }
    void finish() {
        for (int i = 0; i < 5; ++i) shift();
        for (int i = 0; i < 4 && !out_.empty() && out_.back() == 0; ++i) out_.pop_back();  // (the reader takes zeros past the end)
    }
    // what finish() would leave, at most
    size_t size() const { return out_.size() + pending_ + 5; }

    struct Mark {
        size_t size, pending;
        uint64_t low;
        uint32_t range;
        uint8_t cache;
        bool started;
    };
    Mark mark() const { return {out_.size(), pending_, low_, range_, cache_, started_}; }
    void back(const Mark& m) {
        out_.resize(m.size);
        pending_ = m.pending, low_ = m.low, range_ = m.range, cache_ = m.cache, started_ = m.started;
    }

private:
    void shift() {
        if (static_cast<uint32_t>(low_) < 0xff000000u || (low_ >> 32) != 0) {
            const uint8_t carry = static_cast<uint8_t>(low_ >> 32);
            if (started_) out_.push_back(static_cast<uint8_t>(cache_ + carry));
            started_ = true;
            for (; pending_ > 0; --pending_) out_.push_back(static_cast<uint8_t>(0xff + carry));
            cache_ = static_cast<uint8_t>(low_ >> 24);
        } else {
            ++pending_;
        }
        low_ = (low_ & 0x00ffffffu) << 8;
    }
    std::vector<uint8_t>& out_;
    uint64_t low_ = 0;
    uint32_t range_ = 0xffffffffu;
    size_t pending_ = 0;
    uint8_t cache_ = 0;
    bool started_ = false;
};

class RangeReader {
public:
    RangeReader(const uint8_t* p, size_t n) : p_(p), end_(p + n) {
        for (int i = 0; i < 4; ++i) code_ = code_ << 8 | next();
    }
    int bit(uint16_t& odds) {
        const uint32_t bound = (range_ >> kOddsBits) * odds;
        int b = 0;
        if (code_ < bound) {
            range_ = bound;
            odds = static_cast<uint16_t>(odds + (((1 << kOddsBits) - odds) >> kFollow));
        } else {
            code_ -= bound;
            range_ -= bound;
            odds = static_cast<uint16_t>(odds - (odds >> kFollow));
            b = 1;
        }
        while (range_ < kTop) range_ <<= 8, code_ = code_ << 8 | next();
        return b;
    }
    uint32_t plain(int bits) {
        uint32_t v = 0;
        while (bits-- > 0) {
            range_ >>= 1;
            const bool one = code_ >= range_;
            if (one) code_ -= range_;
            v = v << 1 | (one ? 1u : 0u);
            while (range_ < kTop) range_ <<= 8, code_ = code_ << 8 | next();
        }
        return v;
    }
    // read well past the end: not a packet an encoder made
    bool ok() const { return past_ <= 8; }

private:
    uint32_t next() {
        if (p_ < end_) return *p_++;
        ++past_;
        return 0;
    }
    const uint8_t* p_;
    const uint8_t* end_;
    uint32_t code_ = 0, range_ = 0xffffffffu;
    int past_ = 0;
};

// ---- the transform: the 8 x 8 DCT in integers, by its even and odd halves ----

constexpr int kC[8] = {0, 1004, 946, 851, 724, 569, 392, 200};  // cos(k pi / 16) * 1024 (kC[4]: also the mean's)

void dct_line(const int* in, int step, int* out) {
    const int s0 = in[0] + in[7 * step], s1 = in[step] + in[6 * step], s2 = in[2 * step] + in[5 * step], s3 = in[3 * step] + in[4 * step];
    const int d0 = in[0] - in[7 * step], d1 = in[step] - in[6 * step], d2 = in[2 * step] - in[5 * step], d3 = in[3 * step] - in[4 * step];
    out[0] = kC[4] * (s0 + s1 + s2 + s3);
    out[4] = kC[4] * (s0 - s1 - s2 + s3);
    out[2] = kC[2] * (s0 - s3) + kC[6] * (s1 - s2);
    out[6] = kC[6] * (s0 - s3) - kC[2] * (s1 - s2);
    out[1] = kC[1] * d0 + kC[3] * d1 + kC[5] * d2 + kC[7] * d3;
    out[3] = kC[3] * d0 - kC[7] * d1 - kC[1] * d2 - kC[5] * d3;
    out[5] = kC[5] * d0 - kC[1] * d1 + kC[7] * d2 + kC[3] * d3;
    out[7] = kC[7] * d0 - kC[5] * d1 + kC[3] * d2 - kC[1] * d3;
}
// `out` is the orthonormal transform times 4 (each line's sums are twice the orthonormal, times 1024)
void dct(const int* in, int* out) {
    int t[64], line[8];
    for (int y = 0; y < 8; ++y) {
        dct_line(in + y * 8, 1, line);
        for (int x = 0; x < 8; ++x) t[y * 8 + x] = (line[x] + 128) >> 8;
    }
    for (int x = 0; x < 8; ++x) {
        dct_line(t + x, 8, line);
        for (int y = 0; y < 8; ++y) out[y * 8 + x] = (line[y] + 2048) >> 12;
    }
}
void idct_line(const int* in, int step, int* out) {
    const int a = kC[4] * (in[0] + in[4 * step]), b = kC[4] * (in[0] - in[4 * step]);
    const int c = kC[2] * in[2 * step] + kC[6] * in[6 * step], d = kC[6] * in[2 * step] - kC[2] * in[6 * step];
    const int e0 = a + c, e1 = b + d, e2 = b - d, e3 = a - c;
    const int i1 = in[step], i3 = in[3 * step], i5 = in[5 * step], i7 = in[7 * step];
    const int o0 = kC[1] * i1 + kC[3] * i3 + kC[5] * i5 + kC[7] * i7;
    const int o1 = kC[3] * i1 - kC[7] * i3 - kC[1] * i5 - kC[5] * i7;
    const int o2 = kC[5] * i1 - kC[1] * i3 + kC[7] * i5 + kC[3] * i7;
    const int o3 = kC[7] * i1 - kC[5] * i3 + kC[3] * i5 - kC[1] * i7;
    out[0] = e0 + o0, out[7] = e0 - o0;
    out[1] = e1 + o1, out[6] = e1 - o1;
    out[2] = e2 + o2, out[5] = e2 - o2;
    out[3] = e3 + o3, out[4] = e3 - o3;
}
// from coefficients at the scale of dct()'s
void idct(const int* in, int* out) {
    int t[64], line[8];
    for (int x = 0; x < 8; ++x) {
        idct_line(in + x, 8, line);
        for (int y = 0; y < 8; ++y) t[y * 8 + x] = (line[y] + 256) >> 9;
    }
    for (int y = 0; y < 8; ++y) {
        idct_line(t + y * 8, 1, line);
        for (int x = 0; x < 8; ++x) out[y * 8 + x] = (line[x] + 16384) >> 15;
    }
}

constexpr uint8_t kZigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                                 41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                                 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
// a place in the zigzag to its context
constexpr uint8_t kPlace[64] = {0, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7,
                                7, 7, 7, 7, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};
constexpr int kMaxLevel = 2047;

// the quantiser's width for a step at a place, in dct()'s scale times 16: doubling every 6 steps; the fine detail coarser
constexpr int kWidths[6] = {80, 90, 101, 113, 127, 143};
int width_of(int step, int zigzag_place) {
    const int base = kWidths[step % 6] << (step / 6);
    return base + (base * std::min(zigzag_place, 40) >> 5);
}

// ---- moving: a block from the last picture, half a pixel fine, its edges repeated outward ----

struct Move {
    int x = 0, y = 0;  // half pixels
    bool operator==(const Move&) const = default;
};
constexpr size_t kRemembered = 64;  // pictures an encoder can follow a wrong block through
constexpr int kMaxMove = 126;  // (half pixels, each way)

void predict(const uint8_t* ref, int w, int h, int bx, int by, int n, int mx, int my, uint8_t* out) {
    const int x0 = bx + (mx >> 1), y0 = by + (my >> 1), fx = mx & 1, fy = my & 1;
    if (x0 >= 0 && y0 >= 0 && x0 + n + 1 <= w && y0 + n + 1 <= h) {
        const uint8_t* p = ref + static_cast<size_t>(y0) * w + x0;
        for (int y = 0; y < n; ++y, p += w, out += n) {
            if (!fx && !fy) std::memcpy(out, p, static_cast<size_t>(n));
            else if (!fy) for (int x = 0; x < n; ++x) out[x] = static_cast<uint8_t>((p[x] + p[x + 1] + 1) >> 1);
            else if (!fx) for (int x = 0; x < n; ++x) out[x] = static_cast<uint8_t>((p[x] + p[x + w] + 1) >> 1);
            else for (int x = 0; x < n; ++x) out[x] = static_cast<uint8_t>((p[x] + p[x + 1] + p[x + w] + p[x + w + 1] + 2) >> 2);
        }
        return;
    }
    const auto at = [&](int x, int y) { return static_cast<int>(ref[static_cast<size_t>(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]); };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const int px = x0 + x, py = y0 + y;
            *out++ = static_cast<uint8_t>((at(px, py) + at(px + fx, py) + at(px, py + fy) + at(px + fx, py + fy) + 2) >> 2);
        }
}
int chroma_move(int m) { return m >= 0 ? (m + 1) >> 1 : -((-m + 1) >> 1); }

// whether a block moved so is made of any that `map` marks
bool touches(const std::vector<uint8_t>& map, int bw, int bh, int at, Move m) {
    if (m == Move{}) return map[at] != 0;
    const auto block = [](int pixel, int count) { return pixel < 0 ? 0 : std::min(pixel / kBlock, count - 1); };
    const int x = at % bw * kBlock + (m.x >> 1), y = at / bw * kBlock + (m.y >> 1);
    // (a pixel more on each side: the colours' half pixels)
    for (int by = block(y - 2, bh); by <= block(y + 18, bh); ++by)
        for (int bx = block(x - 2, bw); bx <= block(x + 18, bw); ++bx)
            if (map[by * bw + bx]) return true;
    return false;
}

struct Block {  // what a packet says of a block
    bool skip = false, anew = false;
    Move move;
    std::array<std::array<int16_t, 64>, 6> q;  // zigzag order: luma x 4, cb, cr
    uint8_t coded = 0;                         // a bit for each with a coefficient (drawn anew: beside the mean)
};

// the block's picture from its prediction (or the grey the anew ones start from) and its coefficients
void rebuild(const Block& b, int plane, const uint8_t* from, int step, uint8_t* out, int stride) {
    if (!b.anew && !((b.coded >> plane) & 1)) {
        for (int y = 0; y < 8; ++y) std::memcpy(out + y * stride, from + y * (plane < 4 ? 16 : 8), 8);
        return;
    }
    int c[64] = {}, r[64];
    for (int i = 0; i < 64; ++i)
        if (const int q = b.q[plane][i]) c[kZigzag[i]] = std::clamp((q * width_of(step, i) + (q > 0 ? 8 : -8)) / 16, -8191, 8191);
    idct(c, r);
    const int fs = plane < 4 ? 16 : 8;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) out[y * stride + x] = byte((b.anew ? 128 : from[y * fs + x]) + r[y * 8 + x]);
}

struct PacketState {  // what a packet's blocks are told from: starts again in each
    Odds odds = kStart;
    int mean[3] = {0, 0, 0};
    Move left;          // the last block's move
    int first = 0;
    std::vector<uint8_t> skipped;  // by block, this packet's
    std::vector<Move> moves;
    int bw = 0;
    void begin(int first_block, int blocks_wide) {
        odds = kStart;
        mean[0] = mean[1] = mean[2] = 0;
        left = {};
        first = first_block;
        bw = blocks_wide;
        skipped.clear();
        moves.clear();
    }
    int skip_context(int at) const {
        const int n = at - first;
        return (n > 0 && at % bw != 0 && skipped[n - 1] ? 1 : 0) + (n >= bw && skipped[n - bw] ? 1 : 0);
    }
    Move expected(int at) const {
        const int n = at - first;
        const Move l = at % bw != 0 && n > 0 ? moves[n - 1] : Move{};
        if (n < bw) return left;
        const Move u = moves[n - bw], r = n > bw - 1 && at % bw != bw - 1 ? moves[n - bw + 1] : u;
        const auto mid = [](int a, int b, int c) { return std::max(std::min(a, b), std::min(std::max(a, b), c)); };
        return {mid(l.x, u.x, r.x), mid(l.y, u.y, r.y)};
    }
    void done(const Block& b) {
        skipped.push_back(b.skip);
        moves.push_back(b.move);
        left = b.move;
        if (!b.anew) mean[0] = mean[1] = mean[2] = 0;
    }
};

// One description of a block for both directions: C is the coder (Out writes the value given, In returns the one read)
struct Out {
    RangeWriter& w;
#ifdef RAC_SCREEN_LEARN
    const uint16_t* odds = nullptr;
    int bit(uint16_t& o, int b) { return ++g_learn[&o - odds][b != 0], w.bit(o, b), b; }
#else
    int bit(uint16_t& o, int b) { return w.bit(o, b), b; }
#endif
    uint32_t plain(uint32_t v, int n) { return w.plain(v, n), v; }
    bool ok() const { return true; }
};
struct In {
    RangeReader& r;
    int bit(uint16_t& o, int) { return r.bit(o); }
    uint32_t plain(uint32_t, int n) { return r.plain(n); }
    bool ok() const { return r.ok(); }
};
// a size from 0: unary to `n` with contexts, then Exp-Golomb
template <class C>
int number(C& c, uint16_t* odds, int n, int v) {
    int i = 0;
    while (i < n && c.bit(odds[i], v > i)) ++i;
    if (i < n) return i;
    uint32_t rest = static_cast<uint32_t>(v - n + 1);
    int bits = 0;
    if constexpr (std::is_same_v<C, Out>)
        while (rest >> (bits + 1)) ++bits;
    int k = 0;
    while (k < 13 && c.plain(k < bits, 1)) ++k;
    rest = (1u << k) | c.plain(rest & ((1u << k) - 1), k);
    return n + static_cast<int>(rest) - 1;
}
template <class C>
int signed_number(C& c, uint16_t* odds, int n, int v) {
    const int size = number(c, odds, n, std::abs(v));
    return size != 0 && c.plain(v < 0, 1) ? -size : size;
}

template <class C>
bool code_block(C& c, PacketState& s, int at, Block& b) {
    Odds& o = s.odds;
    b.skip = c.bit(o[kSkip + s.skip_context(at)], b.skip) != 0;
    if (b.skip) {
        b.anew = false;
        b.move = {};
        b.coded = 0;
        s.done(b);
        return c.ok();
    }
    b.anew = c.bit(o[kIntra], b.anew) != 0;
    if (!b.anew) {
        const Move e = s.expected(at);
        const int dx = b.move.x - e.x, dy = b.move.y - e.y;
        b.move.x = e.x + signed_number(c, &o[kMoveSize], 10, dx);
        b.move.y = e.y + signed_number(c, &o[kMoveSize + 10], 10, dy);
        if (std::abs(b.move.x) > kMaxMove || std::abs(b.move.y) > kMaxMove) return false;
    } else {
        b.move = {};
    }
    const int kind = b.anew ? 1 : 0;
    int before = 0;
    uint8_t coded = 0;
    for (int p = 0; p < 6; ++p) {
        auto& q = b.q[p];
        const int chroma = p >= 4 ? 1 : 0;
        if constexpr (std::is_same_v<C, In>) q.fill(0);
        int from = 0;
        if (b.anew) {  // the mean, told from the block before's
            int& m = s.mean[chroma ? p - 3 : 0];
            m += signed_number(c, &o[kDcSize + 12 * chroma], 12, q[0] - m);
            if (std::abs(m) > kMaxLevel) return false;
            q[0] = static_cast<int16_t>(m);
            from = 1;
        }
        const int any = c.bit(o[kCoded + 5 * kind + (chroma ? p - 1 : std::min(before, 2))], (b.coded >> p) & 1);
        if (!any) continue;
        coded = static_cast<uint8_t>(coded | 1 << p);
        if (!chroma) ++before;
        const int set = (kind * 2 + chroma) * 10;
        int last = 63;
        if constexpr (std::is_same_v<C, Out>)
            while (last > from && q[last] == 0) --last;
        bool large = false;
        for (int i = from; i < 64; ++i) {
            if (i < 63 && c.bit(o[kZero + set + kPlace[i]], q[i] == 0)) continue;
            const int v = number(c, &o[kBig + 16 * chroma + (large ? 8 : 0)], 8, std::abs(q[i]) - 1) + 1;
            if (v > kMaxLevel) return false;
            q[i] = static_cast<int16_t>(c.plain(q[i] < 0, 1) ? -v : v);
            large = v > 1;
            if (!c.ok()) return false;
            if (i == 63 || !c.bit(o[kMore + set + kPlace[i]], i < last)) break;
        }
    }
    b.coded = coded;
    s.done(b);
    return c.ok();
}

struct Shape {
    int bw = 0, bh = 0;
    int count() const { return bw * bh; }
};

void put_header(std::vector<uint8_t>& out, const PacketHeader& h) {
    out.insert(out.end(), {static_cast<uint8_t>(h.frame), static_cast<uint8_t>(h.frame >> 8), h.bw, h.bh, static_cast<uint8_t>(h.aspect),
                           static_cast<uint8_t>(h.aspect >> 8), h.step, h.flags, static_cast<uint8_t>(h.first), static_cast<uint8_t>(h.first >> 8), static_cast<uint8_t>(h.count),
                           static_cast<uint8_t>(h.count >> 8)});
}

// a block into `to` (and its prediction from `ref`)
void draw_block(const Block& b, int at, int step, const Planes& ref, Planes& to) {
    const int bw = to.w / kBlock, x = at % bw * kBlock, y = at / bw * kBlock, cw = to.w / 2;
    uint8_t luma[256], cb[64], cr[64];
    if (!b.anew) {
        predict(ref.y.data(), ref.w, ref.h, x, y, 16, b.move.x, b.move.y, luma);
        const int cx = chroma_move(b.move.x), cy = chroma_move(b.move.y);
        predict(ref.cb.data(), cw, ref.h / 2, x / 2, y / 2, 8, cx, cy, cb);
        predict(ref.cr.data(), cw, ref.h / 2, x / 2, y / 2, 8, cx, cy, cr);
    }
    for (int p = 0; p < 4; ++p) {
        const int px = (p & 1) * 8, py = (p >> 1) * 8;
        rebuild(b, p, luma + py * 16 + px, step, to.y.data() + static_cast<size_t>(y + py) * to.w + x + px, to.w);
    }
    const size_t c = static_cast<size_t>(y / 2) * cw + x / 2;
    rebuild(b, 4, cb, step, to.cb.data() + c, cw);
    rebuild(b, 5, cr, step, to.cr.data() + c, cw);
}

int sad16(const uint8_t* a, int as, const uint8_t* b, int bs, int stop) {
    int sum = 0;
    for (int y = 0; y < 16; y += 4) {
        for (int k = 0; k < 4; ++k, a += as, b += bs)
            for (int x = 0; x < 16; ++x) sum += std::abs(a[x] - b[x]);
        if (sum >= stop) return sum;
    }
    return sum;
}

}  // namespace

bool read_header(const uint8_t* d, size_t size, PacketHeader& h) {
    if (size < kHeaderSize || size > kPacketSize) return false;
    h.frame = static_cast<uint16_t>(d[0] | d[1] << 8);
    h.bw = d[2];
    h.bh = d[3];
    h.aspect = static_cast<uint16_t>(d[4] | d[5] << 8);
    h.step = d[6];
    h.flags = d[7];
    h.first = static_cast<uint16_t>(d[8] | d[9] << 8);
    h.count = static_cast<uint16_t>(d[10] | d[11] << 8);
    return h.bw != 0 && h.bh != 0 && h.bw * kBlock <= kMaxWidth && h.bh * kBlock <= kMaxHeight && h.bw * h.bh * kBlock * kBlock <= kMaxArea && h.step < kSteps && h.count != 0 && h.first + h.count <= h.bw * h.bh &&
           h.aspect >= 250 && h.aspect <= 8000;
}

// ---- the encoder ----

struct Encoder::State {
    Planes ref, next;
    std::vector<uint8_t> anew;     // by block: to be drawn anew
    std::vector<uint8_t> suspect;  // a decoder may not have it right: nothing is moved from there
    struct Sent {
        Move move;
        bool anew;
    };
    std::deque<std::vector<Sent>> sent;  // the last kRemembered pictures' blocks, the newest last
    std::vector<Move> moves;    // the last picture's
    uint16_t frame = 0;
    int step = 20;
    bool started = false;
    int stamp = 0;
    std::vector<int> seen;

    Move search(const Planes& in, int at, const PacketState& ps, int step_now, int& best_cost);
    void choose(const Planes& in, int at, const PacketState& ps, int step_now, Block& b);
};

Encoder::Encoder() : s_(std::make_unique<State>()) {}
Encoder::~Encoder() = default;
const Planes& Encoder::last() const { return s_->ref; }
int Encoder::step() const { return s_->step; }
uint16_t Encoder::frame() const { return s_->frame; }
void Encoder::refresh_all() { std::fill(s_->anew.begin(), s_->anew.end(), uint8_t{1}); }
void Encoder::refresh(const std::vector<uint8_t>& bits, uint16_t seen) {
    State& s = *s_;
    const int behind = static_cast<uint16_t>(s.frame - seen);
    if (s.suspect.empty()) return;
    if (behind > static_cast<int>(s.sent.size())) {  // (too long ago to follow, or a picture never sent)
        if (behind < 0x8000) refresh_all();
        return;
    }
    std::vector<uint8_t> wrong(s.suspect.size(), 0), then;
    for (size_t i = 0; i < wrong.size() && i / 8 < bits.size(); ++i) wrong[i] = (bits[i / 8] >> (i % 8)) & 1;
    const int bw = s.ref.w / kBlock, bh = s.ref.h / kBlock;
    for (size_t k = s.sent.size() - static_cast<size_t>(behind); k < s.sent.size(); ++k) {
        then.assign(wrong.size(), 0);
        for (size_t i = 0; i < wrong.size(); ++i) then[i] = !s.sent[k][i].anew && touches(wrong, bw, bh, static_cast<int>(i), s.sent[k][i].move);
        wrong.swap(then);
    }
    for (size_t i = 0; i < wrong.size(); ++i) s.suspect[i] = static_cast<uint8_t>(s.suspect[i] | wrong[i]);
}

Move Encoder::State::search(const Planes& in, int at, const PacketState& ps, int step_now, int& best_cost) {
    const int bw = in.w / kBlock, x = at % bw * kBlock, y = at / bw * kBlock;
    const uint8_t* src = in.y.data() + static_cast<size_t>(y) * in.w + x;
    const Move e = ps.expected(at);
    const int bitcost = 1 + step_now / 5;
    best_cost = std::numeric_limits<int>::max();
    Move best;
    constexpr int kSide = 2 * (kMaxMove / 2) + 1;
    if (seen.empty()) seen.assign(kSide * kSide, 0);
    ++stamp;
    const auto price = [&](Move m) {
        const auto one = [](int d) { return d == 0 ? 1 : 3 + std::min(std::abs(d), 10); };
        return bitcost * (one(m.x - e.x) + one(m.y - e.y));
    };
    const auto whole = [&](int mx, int my) {  // whole pixels
        mx = std::clamp(mx, std::max(-x - 8, -kMaxMove / 2), std::min(in.w - x - 8, kMaxMove / 2));
        my = std::clamp(my, std::max(-y - 8, -kMaxMove / 2), std::min(in.h - y - 8, kMaxMove / 2));
        int& was = seen[(my + kMaxMove / 2) * kSide + mx + kMaxMove / 2];
        if (was == stamp) return false;
        was = stamp;
        const Move m{mx * 2, my * 2};
        int cost = price(m);
        if (cost >= best_cost) return false;
        const int rx = x + mx, ry = y + my;
        if (rx >= 0 && ry >= 0 && rx + 16 <= in.w && ry + 16 <= in.h) {
            cost += sad16(src, in.w, ref.y.data() + static_cast<size_t>(ry) * in.w + rx, in.w, best_cost - cost);
        } else {
            uint8_t p[256];
            predict(ref.y.data(), in.w, in.h, x, y, 16, m.x, m.y, p);
            cost += sad16(src, in.w, p, 16, best_cost - cost);
        }
        if (cost >= best_cost) return false;
        best_cost = cost;
        best = m;
        return true;
    };
    whole(0, 0);
    const auto half = [](int v) { return v >= 0 ? (v + 1) / 2 : -((-v + 1) / 2); };
    const auto try_move = [&](Move m) { whole(half(m.x), half(m.y)); };
    try_move(e);
    if (at % bw != 0 && at > ps.first) try_move(ps.moves.back());
    if (moves.size() == static_cast<size_t>(bw * (in.h / kBlock))) {  // (the last picture's here and around: the camera goes on turning)
        try_move(moves[at]);
        if (at % bw + 1 < bw) try_move(moves[at + 1]);
        if (at + bw < static_cast<int>(moves.size())) try_move(moves[at + bw]);
    }
    if (best_cost > 16 * 16 * 2) {
        static constexpr int kHex[6][2] = {{-2, 0}, {-1, -2}, {1, -2}, {2, 0}, {1, 2}, {-1, 2}};
        const auto descend = [&] {
            for (int turn = 0; turn < 20; ++turn) {
                const int cx = best.x / 2, cy = best.y / 2;
                bool better = false;
                for (const auto& d : kHex) better = whole(cx + d[0], cy + d[1]) || better;
                if (!better) break;
            }
        };
        descend();
        if (best_cost > 16 * 16 * 7) {  // (far: a coarse look round)
            const int cx = best.x / 2, cy = best.y / 2;
            for (int r = 6; r <= 48; r *= 2)
                for (const auto& d : kHex) whole(cx + d[0] * r / 2, cy + d[1] * r / 2);
            descend();
        }
    }
    {
        const int cx = best.x / 2, cy = best.y / 2;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) whole(cx + dx, cy + dy);
    }
    const Move centre = best;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            const Move m{centre.x + dx, centre.y + dy};
            if (std::abs(m.x) > kMaxMove || std::abs(m.y) > kMaxMove) continue;
            uint8_t p[256];
            predict(ref.y.data(), in.w, in.h, x, y, 16, m.x, m.y, p);
            const int cost = price(m) + sad16(src, in.w, p, 16, best_cost);
            if (cost < best_cost) best_cost = cost, best = m;
        }
    return best;
}

void Encoder::State::choose(const Planes& in, int at, const PacketState& ps, int step_now, Block& b) {
    const int bw = in.w / kBlock, x = at % bw * kBlock, y = at / bw * kBlock, cw = in.w / 2;
    const uint8_t* src = in.y.data() + static_cast<size_t>(y) * in.w + x;
    b = Block{};
    b.anew = anew[at] != 0 || !started;
    if (!b.anew) {
        int cost = 0;
        b.move = search(in, at, ps, step_now, cost);
        if (touches(suspect, bw, in.h / kBlock, at, b.move)) b.anew = true, b.move = {}, cost = 0;
        // drawn anew when its own detail is less than what the move leaves
        if (cost > 16 * 16 * 3) {
            int sum = 0, own = 0;
            for (int j = 0; j < 16; ++j)
                for (int i = 0; i < 16; ++i) sum += src[j * in.w + i];
            const int mean = (sum + 128) >> 8;
            for (int j = 0; j < 16; ++j)
                for (int i = 0; i < 16; ++i) own += std::abs(src[j * in.w + i] - mean);
            if (own + 16 * 16 < cost) b.anew = true, b.move = {};
        }
    }
    uint8_t luma[256], cb[64], cr[64];
    if (!b.anew) {
        predict(ref.y.data(), in.w, in.h, x, y, 16, b.move.x, b.move.y, luma);
        const int cx = chroma_move(b.move.x), cy = chroma_move(b.move.y);
        predict(ref.cb.data(), cw, in.h / 2, x / 2, y / 2, 8, cx, cy, cb);
        predict(ref.cr.data(), cw, in.h / 2, x / 2, y / 2, 8, cx, cy, cr);
    }
    for (int p = 0; p < 6; ++p) {
        const bool chroma = p >= 4;
        const uint8_t* from = chroma ? (p == 4 ? in.cb : in.cr).data() + static_cast<size_t>(y / 2) * cw + x / 2
                                     : src + static_cast<size_t>((p >> 1) * 8) * in.w + (p & 1) * 8;
        const uint8_t* pred = chroma ? (p == 4 ? cb : cr) : luma + (p >> 1) * 128 + (p & 1) * 8;
        const int fs = chroma ? cw : in.w, ps_ = chroma ? 8 : 16;
        int d[64], c[64];
        for (int j = 0; j < 8; ++j)
            for (int i = 0; i < 8; ++i) d[j * 8 + i] = from[j * fs + i] - (b.anew ? 128 : pred[j * ps_ + i]);
        dct(d, c);
        auto& q = b.q[p];
        int size = 0;
        for (int i = 0; i < 64; ++i) {
            const int width = width_of(step_now, i), v = std::abs(c[kZigzag[i]]) * 16;
            // (rounded down more than up: a small number rarely pays its bits; the mean is rounded evenly)
            const int bias = b.anew ? (i == 0 ? width / 2 : width / 3) : (i < 3 ? width / 3 : width / 5);
            const int n = std::min((v + bias) / width, kMaxLevel);
            q[i] = static_cast<int16_t>(c[kZigzag[i]] < 0 ? -n : n);
            if (i > 0 || !b.anew) size += std::min(n, 4) * (i < 10 ? 3 : 1);
        }
        if (!b.anew && size <= 1) q.fill(0), size = 0;  // (one lone speck of fine detail)
        if (size != 0) b.coded = static_cast<uint8_t>(b.coded | 1 << p);
    }
    b.skip = !b.anew && b.coded == 0 && b.move == Move{};
}

// only the first `keep` coefficients of each part
static void trim(Block& b, int keep) {
    b.coded = 0;
    for (int p = 0; p < 6; ++p) {
        std::fill(b.q[p].begin() + keep, b.q[p].end(), int16_t{0});
        for (int i = b.anew ? 1 : 0; i < keep; ++i)
            if (b.q[p][i] != 0) b.coded = static_cast<uint8_t>(b.coded | 1u << p);
    }
}

void Encoder::encode(const Planes& in, uint16_t aspect, size_t bytes, Packets& out) {
    State& s = *s_;
    out.clear();
    const Shape shape{in.w / kBlock, in.h / kBlock};
    if (in.w % kBlock || in.h % kBlock || shape.count() == 0 || in.w > kMaxWidth || in.h > kMaxHeight || in.w * in.h > kMaxArea) return;
    if (s.ref.w != in.w || s.ref.h != in.h) {
        s.started = false;
        s.ref.size(in.w, in.h);
        s.anew.assign(static_cast<size_t>(shape.count()), 1);
        s.suspect.assign(s.anew.size(), 0);
        s.sent.clear();
        s.moves.clear();
    }
    s.next.size(in.w, in.h);
    ++s.frame;
    PacketHeader h;
    h.frame = s.frame;
    h.bw = static_cast<uint8_t>(shape.bw);
    h.bh = static_cast<uint8_t>(shape.bh);
    h.aspect = std::clamp<uint16_t>(aspect, 250, 8000);
    std::vector<Move> moves(static_cast<size_t>(shape.count()));
    std::vector<State::Sent> blocks(moves.size());
    PacketState ps;
    std::vector<uint8_t> body;
    size_t used = 0;
    int step = s.step;
    int64_t steps = 0;
    Block b;
    for (int at = 0; at < shape.count();) {
        h.first = static_cast<uint16_t>(at);
        h.step = static_cast<uint8_t>(step);
        body.clear();
        put_header(body, h);
        ps.begin(at, shape.bw);
        RangeWriter w(body);
        int here = 0;
        while (at < shape.count()) {
            s.choose(in, at, ps, step, b);
            // Written, and taken back when the packet has grown too large by it: then it is the next packet's first. Alone in
            // a packet and still too large, it goes without its finest detail
            const PacketState before = ps;
            const RangeWriter::Mark mark = w.mark();
#ifdef RAC_SCREEN_LEARN
            uint64_t learnt[172][2];
            std::memcpy(learnt, g_learn, sizeof learnt);
#endif
            bool fits = false;
            for (int keep = 64;; keep /= 2) {
                Out to{w};
#ifdef RAC_SCREEN_LEARN
                to.odds = ps.odds.data();
#endif
                if (keep < 64) trim(b, keep);
                code_block(to, ps, at, b);
                fits = w.size() <= kPacketSize;
                if (fits) break;
                ps = before;
                w.back(mark);
#ifdef RAC_SCREEN_LEARN
                std::memcpy(g_learn, learnt, sizeof learnt);
#endif
                if (here > 0) break;
            }
            if (!fits) break;
            draw_block(b, at, step, s.ref, s.next);
            moves[at] = b.move;
            blocks[at] = {b.move, b.anew};
            ++at;
            ++here;
        }
        w.finish();
        if (at == shape.count()) body[7] = kLast;
        body[10] = static_cast<uint8_t>(here);
        body[11] = static_cast<uint8_t>(here >> 8);
        used += body.size();
        steps += static_cast<int64_t>(step) * here;
        out.push_back(body);
        // the rest of the picture finer or coarser: what is left of the bytes for what is left of the blocks
        if (at < shape.count()) {
            const double due = static_cast<double>(bytes) * at / shape.count();
            if (static_cast<double>(used) > due * 1.25) step = std::min(step + (static_cast<double>(used) > due * 1.8 ? 3 : 1), kSteps - 1);
            else if (static_cast<double>(used) < due * 0.8) step = std::max(step - 1, 4);
        }
    }
    std::swap(s.ref, s.next);
    s.moves = std::move(moves);
    std::fill(s.anew.begin(), s.anew.end(), uint8_t{0});
    std::fill(s.suspect.begin(), s.suspect.end(), uint8_t{0});
    s.sent.push_back(std::move(blocks));
    if (s.sent.size() > kRemembered) s.sent.pop_front();
    s.started = true;
    // the next picture starts where this one would have fitted
    const double ratio = static_cast<double>(used) / static_cast<double>(std::max<size_t>(bytes, 1));
    const int mean = static_cast<int>((steps + shape.count() / 2) / shape.count());
    const int change = ratio > 2.0 ? 3 : ratio > 1.4 ? 2 : ratio > 1.08 ? 1 : ratio < 0.4 ? -2 : ratio < 0.85 ? -1 : 0;
    s.step = std::clamp(mean + change, 4, kSteps - 1);
}

// ---- the decoder ----

struct Decoder::State {
    Planes shown, next;       // the last whole picture; the one that is coming
    std::vector<uint8_t> bad, next_bad, came;
    mutable std::vector<uint8_t> bits;
    Shape shape;
    bool any = false, coming = false;
    uint16_t frame = 0, coming_frame = 0;
    uint16_t aspect = 1778, coming_aspect = 1778;
    int packets_seen = 0;
    int left = 0;  // blocks still to come
    int gaps = 0;
    uint64_t lost = 0, received = 0, refused = 0;

    void start(const PacketHeader& h);
    void finish();
};

Decoder::Decoder() : s_(std::make_unique<State>()) {}
Decoder::~Decoder() = default;
Decoder::Decoder(Decoder&&) noexcept = default;
Decoder& Decoder::operator=(Decoder&&) noexcept = default;
bool Decoder::any() const { return s_->any; }
const Planes& Decoder::picture() const { return s_->shown; }
uint16_t Decoder::aspect() const { return s_->aspect; }
uint16_t Decoder::frame() const { return s_->frame; }
uint64_t Decoder::lost() const { return s_->lost; }
uint64_t Decoder::received() const { return s_->received; }
uint64_t Decoder::refused() const { return s_->refused; }

const std::vector<uint8_t>& Decoder::damage(int* count) const {
    int n = 0;
    s_->bits.assign((s_->bad.size() + 7) / 8, 0);
    for (size_t i = 0; i < s_->bad.size(); ++i)
        if (s_->bad[i]) s_->bits[i / 8] = static_cast<uint8_t>(s_->bits[i / 8] | 1u << (i % 8)), ++n;
    if (count) *count = n;
    return s_->bits;
}

void Decoder::State::start(const PacketHeader& h) {
    const Shape now{h.bw, h.bh};
    if (now.bw != shape.bw || now.bh != shape.bh) {
        shape = now;
        shown.size(shape.bw * kBlock, shape.bh * kBlock);
        std::fill(shown.y.begin(), shown.y.end(), uint8_t{0});
        std::fill(shown.cb.begin(), shown.cb.end(), uint8_t{128});
        std::fill(shown.cr.begin(), shown.cr.end(), uint8_t{128});
        bad.assign(static_cast<size_t>(shape.count()), 1);
        any = false;
    } else if (any && h.frame != static_cast<uint16_t>(frame + 1)) {  // whole pictures missing: anything may have changed in them
        std::fill(bad.begin(), bad.end(), uint8_t{1});
        lost += std::min<uint16_t>(static_cast<uint16_t>(h.frame - frame - 1), 32);
    }
    next = shown;  // (what does not come stays as it was, and is known not to be right)
    next_bad.assign(bad.size(), 1);
    came.assign(bad.size(), 0);
    coming = true;
    coming_frame = h.frame;
    coming_aspect = h.aspect;
    left = shape.count();
}

void Decoder::State::finish() {
    // each run of blocks that did not come: a packet at least
    if (left > 0)
        for (size_t i = 0; i < came.size(); ++i)
            if (!came[i] && (i == 0 || came[i - 1])) ++lost;
    std::swap(shown, next);
    std::swap(bad, next_bad);
    frame = coming_frame;
    aspect = coming_aspect;
    any = true;
    coming = false;
}

bool Decoder::packet(const uint8_t* data, size_t size) {
    State& s = *s_;
    PacketHeader h;
    if (!read_header(data, size, h)) {
        ++s.refused;
        return false;
    }
    bool changed = false;
    if (s.coming && h.frame != s.coming_frame) {
        if (static_cast<uint16_t>(h.frame - s.coming_frame) >= 0x8000) return false;  // (an old picture's, late)
        s.finish();
        changed = true;
    }
    if (!s.coming) {
        if (s.any && (h.frame == s.frame || static_cast<uint16_t>(h.frame - s.frame) >= 0x8000)) return changed;
        s.start(h);
    }
    if (h.bw != s.shape.bw || h.bh != s.shape.bh) {
        ++s.refused;
        return changed;
    }
    PacketState ps;
    ps.begin(h.first, s.shape.bw);
    RangeReader r(data + kHeaderSize, size - kHeaderSize);
    In from{r};
    Block b;
    ++s.received;
    for (int at = h.first; at < h.first + h.count; ++at) {
        if (!code_block(from, ps, at, b)) {
            ++s.refused;
            break;  // (the rest of its blocks never came, as far as the picture knows)
        }
        if (s.came[at]) continue;  // (a copy)
        draw_block(b, at, h.step, s.shown, s.next);
        s.next_bad[at] = !b.anew && touches(s.bad, s.shape.bw, s.shape.bh, at, b.move);
        s.came[at] = 1;
        --s.left;
    }
    if (s.left == 0) {
        s.finish();
        return true;
    }
    return changed;
}

// ---- colours and sizes ----

void from_rgba(const uint8_t* rgba, int stride, Planes& out) {
    const int w = out.w, h = out.h;
    for (int y = 0; y < h; ++y) {
        const uint8_t* p = rgba + static_cast<size_t>(y) * stride;
        uint8_t* q = out.y.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x, p += 4) q[x] = static_cast<uint8_t>((77 * p[0] + 150 * p[1] + 29 * p[2] + 128) >> 8);
    }
    for (int y = 0; y < h / 2; ++y) {
        const uint8_t* a = rgba + static_cast<size_t>(y) * 2 * stride;
        const uint8_t* b = a + stride;
        for (int x = 0; x < w / 2; ++x, a += 8, b += 8) {
            const int r = a[0] + a[4] + b[0] + b[4], g = a[1] + a[5] + b[1] + b[5], l = a[2] + a[6] + b[2] + b[6];
            const size_t at = static_cast<size_t>(y) * (w / 2) + x;
            out.cb[at] = byte(((-43 * r - 85 * g + 128 * l + 512) >> 10) + 128);
            out.cr[at] = byte(((128 * r - 107 * g - 21 * l + 512) >> 10) + 128);
        }
    }
}

void to_rgba(const Planes& in, uint8_t* rgba, int stride) {
    const int w = in.w, h = in.h, cw = w / 2, ch = h / 2;
    std::vector<int> cb(static_cast<size_t>(w)), cr(static_cast<size_t>(w));
    for (int y = 0; y < h; ++y) {
        // (the colours between their places: 3 parts the near one, 1 the far one, each way)
        const int c0 = y / 2, c1 = std::clamp(y & 1 ? c0 + 1 : c0 - 1, 0, ch - 1);
        const auto row = [&](const std::vector<uint8_t>& plane, std::vector<int>& out) {
            const uint8_t* n = plane.data() + static_cast<size_t>(c0) * cw;
            const uint8_t* f = plane.data() + static_cast<size_t>(c1) * cw;
            for (int x = 0; x < cw; ++x) {
                const int l = std::max(x - 1, 0), r = std::min(x + 1, cw - 1);
                const int here = 3 * n[x] + f[x];
                out[2 * x] = 3 * here + 3 * n[l] + f[l] - 16 * 128;
                out[2 * x + 1] = 3 * here + 3 * n[r] + f[r] - 16 * 128;
            }
        };
        row(in.cb, cb);
        row(in.cr, cr);
        const uint8_t* p = in.y.data() + static_cast<size_t>(y) * w;
        uint8_t* q = rgba + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x, q += 4) {
            const int l = p[x] * 4096 + 2048;
            q[0] = byte((l + 359 * cr[x]) >> 12);
            q[1] = byte((l - 88 * cb[x] - 183 * cr[x]) >> 12);
            q[2] = byte((l + 454 * cb[x]) >> 12);
            q[3] = 255;
        }
    }
}

void scale_rgba(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
    for (int y = 0; y < dh; ++y) {
        const int y0 = static_cast<int>(static_cast<int64_t>(y) * sh / dh), y1 = std::max(y0 + 1, static_cast<int>(static_cast<int64_t>(y + 1) * sh / dh));
        for (int x = 0; x < dw; ++x, dst += 4) {
            const int x0 = static_cast<int>(static_cast<int64_t>(x) * sw / dw), x1 = std::max(x0 + 1, static_cast<int>(static_cast<int64_t>(x + 1) * sw / dw));
            uint32_t sum[3] = {};
            for (int j = y0; j < y1; ++j) {
                const uint8_t* p = src + (static_cast<size_t>(j) * sw + x0) * 4;
                for (int i = x0; i < x1; ++i, p += 4) sum[0] += p[0], sum[1] += p[1], sum[2] += p[2];
            }
            const uint32_t n = static_cast<uint32_t>((x1 - x0) * (y1 - y0));
            for (int k = 0; k < 3; ++k) dst[k] = static_cast<uint8_t>((sum[k] + n / 2) / n);
            dst[3] = 255;
        }
    }
}

void fit_size(int w, int h, int area, int& out_w, int& out_h) {
    const double shape = std::clamp(static_cast<double>(std::max(w, 1)) / std::max(h, 1), 0.25, 8.0);
    out_w = std::clamp(static_cast<int>(std::lround(std::sqrt(area * shape) / kBlock)), 4, kMaxWidth / kBlock) * kBlock;
    out_h = std::clamp(static_cast<int>(std::lround(std::sqrt(area / shape) / kBlock)), 4, kMaxHeight / kBlock) * kBlock;
}

}  // namespace rac::screen
