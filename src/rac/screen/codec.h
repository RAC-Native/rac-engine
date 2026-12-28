#pragma once
// rac/screen/codec.h - the small picture codec of the screen share (docs/screen-share.md): a game's picture, a few hundred pixels
// wide, as packets of about a kilobyte that each stand on their own. No library and no driver: every system the games run on has it,
// and both ends compute the same numbers (integers only).
//
// A picture is 16 x 16 blocks in YCbCr 4:2:0, each kept as it was, moved from the last picture (half a pixel fine) with what is left
// coded by an 8 x 8 DCT, or drawn anew. The numbers go through an adaptive binary range coder that starts again in each packet, so a
// lost packet costs its own blocks only. The decoder knows which blocks are not right (Decoder::damage); the encoder, told
// (Encoder::refresh), draws those anew in its next picture. There are no key pictures: a viewer who has just come has every block to
// ask for.
//
// What a packet says comes from another player's machine: the decoder checks every value, and a packet it refuses changes nothing
// outside its own blocks.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace rac::screen {

inline constexpr int kBlock = 16;
inline constexpr int kMaxWidth = 1920, kMaxHeight = 1088, kMaxArea = 1280 * 736;  // (a decoder takes no larger picture)
inline constexpr size_t kPacketSize = 980;               // a packet's bytes at most (a net message holds it with its own header)
inline constexpr int kSteps = 40;                        // quantiser steps, 0 the finest

struct Planes {  // a picture, whole blocks in both directions
    int w = 0, h = 0;
    std::vector<uint8_t> y, cb, cr;  // cb, cr: half of each side
    void size(int width, int height);
    bool operator==(const Planes&) const = default;
};
// RGBA bytes, the first row the top, to a picture of `out`'s size (which is set) and back. The same size: no scaling
void from_rgba(const uint8_t* rgba, int stride, Planes& out);
void to_rgba(const Planes& in, uint8_t* rgba, int stride);
// RGBA scaled down (each pixel the mean of those it covers) or up (the nearest)
void scale_rgba(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh);
// the size, in whole blocks, of a picture shaped as w x h with about `area` pixels
void fit_size(int w, int h, int area, int& out_w, int& out_h);

struct PacketHeader {  // 12 bytes at a packet's start
    uint16_t frame = 0;   // the picture's number, one more each time
    uint8_t bw = 0, bh = 0;  // its size in blocks
    uint16_t aspect = 0;  // the shape to show it in: width / height * 1000
    uint8_t step = 0;     // the quantiser
    uint8_t flags = 0;    // kLast: the picture's last packet
    uint16_t first = 0;   // its first block, and how many
    uint16_t count = 0;
};
inline constexpr uint8_t kLast = 1;
inline constexpr size_t kHeaderSize = 12;
bool read_header(const uint8_t* data, size_t size, PacketHeader& out);  // false: not a packet of ours

using Packets = std::vector<std::vector<uint8_t>>;

class Encoder {
public:
    Encoder();
    ~Encoder();
    // the next picture into about `bytes`: the quantiser follows that from picture to picture and within one. Another size than the
    // last starts anew. `aspect`: PacketHeader's
    void encode(const Planes& picture, uint16_t aspect, size_t bytes, Packets& out);
    // a decoder's wrong blocks (Decoder::damage) at picture `seen`: what became of them in the pictures sent since is worked out
    // from their moves, and the next picture uses none of it
    void refresh(const std::vector<uint8_t>& bits, uint16_t seen);
    void refresh_all();
    const Planes& last() const;  // what the decoders have once every packet came (tests)
    int step() const;
    uint16_t frame() const;  // the last picture's number

private:
    struct State;
    std::unique_ptr<State> s_;
};

class Decoder {
public:
    Decoder();
    ~Decoder();
    Decoder(Decoder&&) noexcept;
    Decoder& operator=(Decoder&&) noexcept;
    // a packet as it came, in any order. true: a picture is complete (or a newer one began): picture() has changed
    bool packet(const uint8_t* data, size_t size);
    bool any() const;               // a picture has come
    const Planes& picture() const;
    uint16_t aspect() const;
    uint16_t frame() const;         // the last picture shown
    // the blocks that are not as the sender has them, a bit each; `count`: how many
    const std::vector<uint8_t>& damage(int* count = nullptr) const;
    uint64_t lost() const;          // packets that never came, as far as it can tell
    uint64_t received() const;
    uint64_t refused() const;

private:
    struct State;
    std::unique_ptr<State> s_;
};

}  // namespace rac::screen
