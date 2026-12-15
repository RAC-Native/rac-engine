// See terrain.h.
#include <rac/formats/terrain.h>

#include <rac/formats/packet_bytes.h>

#include <algorithm>
#include <bit>

namespace rac::formats {

namespace {

constexpr std::size_t kQuadwords = 0x148;  // what a chunk may fill
struct Image {
    std::vector<std::uint32_t> words = std::vector<std::uint32_t>(4 * kQuadwords);
    std::size_t end = 0;  // past the last quadword written
    bool good = true;
    std::uint32_t word(std::size_t q, std::size_t l) {
        if (q < kQuadwords) return words[4 * q + l];
        good = false;
        return 0;
    }
    std::uint32_t half(std::size_t q, std::size_t l) { return word(q, l) & 0xffff; }
    float real(std::size_t q, std::size_t l) { return std::bit_cast<float>(word(q, l)); }
    int tag(std::size_t q, std::size_t l) { return static_cast<std::int16_t>(word(q, l)); }
};

// The codes a chunk's lists use: UNPACK of any width with or without a row added, and what sets that up
const char* unpack(PacketBytes& in, std::size_t at, std::size_t bytes, Image& im) {
    std::uint32_t row[4] = {}, mode = 0;
    std::uint32_t cycle = 4, write = 4;
    for (const std::size_t end = at + bytes; at + 4 <= end;) {
        const std::uint32_t code = in.at<std::uint32_t>(at), command = code >> 24 & 0x7f;
        at += 4;
        if (command == 0x00 || command == 0x14 || command == 0x15 || command == 0x17 || (command >= 0x02 && command <= 0x04) || command == 0x06 || command == 0x07 || command == 0x10 || command == 0x11 || command == 0x13) continue;
        if (command == 0x01) {
            cycle = code & 0xff, write = code >> 8 & 0xff;
        } else if (command == 0x05) {
            mode = code & 3;
        } else if (command == 0x20) {
            at += 4;
        } else if (command == 0x30 || command == 0x31) {
            for (std::size_t l = 0; l < 4; ++l, at += 4)
                if (command == 0x30) row[l] = in.at<std::uint32_t>(at);
        } else if (command >= 0x60) {
            const std::uint32_t lanes = (command >> 2 & 3) + 1, width = command & 3;
            if ((command & 0x10) != 0 || width == 3 || write == 0 || cycle < write) return "a list's code is not as expected";
            const bool bare = (code >> 14 & 1) != 0;  // (no sign)
            const std::uint32_t count = (code >> 16 & 0xff) == 0 ? 256 : code >> 16 & 0xff;
            const std::size_t size = std::size_t{4} >> width, to = code & 0x3ff;
            for (std::uint32_t k = 0; k < count; ++k) {
                std::uint32_t v[4] = {};
                for (std::uint32_t l = 0; l < lanes; ++l, at += size) {
                    if (width == 0) v[l] = in.at<std::uint32_t>(at);
                    else if (width == 1) v[l] = bare ? in.at<std::uint16_t>(at) : static_cast<std::uint32_t>(static_cast<std::int32_t>(in.at<std::int16_t>(at)));
                    else v[l] = bare ? in.at<std::uint8_t>(at) : static_cast<std::uint32_t>(static_cast<std::int32_t>(in.at<std::int8_t>(at)));
                }
                if (lanes == 1) v[1] = v[2] = v[3] = v[0];
                if (lanes == 2) v[2] = v[0], v[3] = v[1];
                // (three: the fourth is what comes next in the list, which nothing reads)
                const std::size_t q = to + k / write * cycle + k % write;
                if (q >= kQuadwords) return "a list goes past its memory";
                for (std::size_t l = 0; l < 4; ++l) {
                    if (mode == 1) v[l] += row[l];
                    if (mode == 2) v[l] = row[l] += v[l];
                    im.words[4 * q + l] = v[l];
                }
                im.end = std::max(im.end, q + 1);
            }
            at = (at + 3) & ~std::size_t{3};
        } else {
            return "a list's code is not as expected";
        }
    }
    return in.good ? nullptr : "a list past the data";
}

// What the program finds (docs/world_render.md of rac1-native-game): in the first quadwords where everything is, then the records (each
// its colour after it), the records on their way to the middle of two others, the vertices, the strips' tags and indices
const char* read_detail(Image& im, std::size_t detail, std::size_t textures, TerrainDetail& out) {
    if (im.end == 0) return nullptr;
    const std::uint32_t records = im.half(1, 2), index = im.half(3, 1), prims = im.half(4, 3);
    const float bias = im.real(prims + 1, 3);
    std::vector<std::int32_t> record_of(kQuadwords, -1), vertex_of(kQuadwords, -1);
    const auto record = [&](std::uint32_t q) {
        if (q >= kQuadwords) return im.good = false, std::uint16_t{0};
        if (record_of[q] < 0) {
            record_of[q] = static_cast<std::int32_t>(out.records.size());
            TerrainRecord r;
            for (std::size_t l = 0; l < 3; ++l) r.pos[l] = static_cast<std::int32_t>(im.word(q, l));
            r.colour = static_cast<std::uint16_t>(q >= records ? (q - records) / 2 : 0);
            out.records.push_back(r);
        }
        return static_cast<std::uint16_t>(record_of[q]);
    };
    const auto going = [&](std::uint32_t list, std::uint32_t parents, std::uint32_t count, std::uint8_t own) {
        for (std::uint32_t k = 0; k < count && im.good; ++k) {
            const std::uint32_t parent = im.half(parents + k / 4, k % 4);
            const std::uint16_t r = record(im.half(list + k, 3)), a = record(im.half(parent, 3)), b = record(im.half(list + k, 2));
            out.records[r].detail = own, out.records[r].parents = {a, b};
        }
    };
    if (detail < 2) going(im.half(2, 1), im.half(3, 2), im.half(0, 2), 1);
    if (detail < 1) going(im.half(2, 3), im.half(4, 0), im.half(1, 0), 0);
    const auto vertex = [&](std::uint32_t q) {
        if (q >= kQuadwords) return im.good = false, std::uint16_t{0};
        if (vertex_of[q] < 0) {
            vertex_of[q] = static_cast<std::int32_t>(out.vertices.size());
            out.vertices.push_back({record(im.half(q, 3)), im.real(q, 0) - bias, im.real(q, 1) - bias});
        }
        return static_cast<std::uint16_t>(vertex_of[q]);
    };
    std::int32_t texture = -1;
    const auto set_texture = [&](int at) {
        if (at >= 0 && static_cast<std::size_t>(at / 5) < textures) texture = at / 5;
    };
    std::uint32_t tag = im.half(4, 2), at = 0;
    int count = im.tag(tag, 0) + 0x80;
    set_texture(im.tag(tag, 2));
    ++tag;
    for (std::uint32_t k = 0; k < kQuadwords && im.good; ++k) {
        TerrainStrip s;
        s.texture = texture;
        for (int i = 0; i < count; ++i, ++at) s.vertices.push_back(vertex(im.half(index + at / 4, at % 4)));
        out.strips.push_back(std::move(s));
        const int next = im.tag(tag, 0), packet_end = im.tag(tag, 1), new_texture = im.tag(tag, 2);
        ++tag;
        if (next == 0) return im.good ? nullptr : "a chunk reads past its memory";
        count = next > 0 ? next : next + 0x80;
        if (next < 0 && (packet_end >= 0 || new_texture >= 0)) set_texture(new_texture);
    }
    return "a chunk's strips do not end";
}

}  // namespace

// The entry: +0x10 its data, +0x14 the farthest detail's list, +0x16 the two nearer ones' shared list, +0x1a the nearest one's own,
// +0x1c the textures' registers (5 quadwords each, the first word which one), +0x1e the colours; quadwords: +0x20 the shared list's
// part the nearest uses, +0x21 the farthest's, +0x22 the shared list up to the middle's end, +0x23 the nearest's own; +0x24 the colours by detail
bool read_terrain_chunk(std::span<const std::uint8_t> data, std::size_t entry, std::size_t own, TerrainChunk& out, std::string& error) {
    PacketBytes in{data};
    out = {};
    const auto place = [&](std::size_t at) { return own + in.at<std::uint16_t>(entry + at); };
    const auto size = [&](std::size_t at) { return in.at<std::uint8_t>(entry + at) * std::size_t{16}; };
    const std::size_t shared = place(0x16);
    const struct {
        std::size_t at, bytes;
    } lists[3][2] = {{{shared, size(0x20)}, {place(0x1a), size(0x23)}}, {{shared, size(0x22)}, {0, 0}}, {{place(0x14), size(0x21)}, {0, 0}}};
    for (std::size_t k = 0, n = in.at<std::uint8_t>(entry + 0x28); k < n; ++k) {
        const std::size_t at = place(0x1c) + 0x50 * k;
        out.textures.push_back(texture_use(data, at, 5));
        out.names.push_back(in.at<std::uint32_t>(at));
    }
    for (std::size_t d = 0; d < 3; ++d) out.colours = std::max<std::uint32_t>(out.colours, in.at<std::uint8_t>(entry + 0x24 + d));
    out.first_colour = static_cast<std::uint32_t>(place(0x1e));
    const char* why = in.good ? nullptr : "past the data";
    for (std::size_t d = 0; d < 3 && why == nullptr; ++d) {
        Image image;
        for (const auto& l : lists[d])
            if (l.bytes != 0 && why == nullptr) why = unpack(in, l.at, l.bytes, image);
        if (why == nullptr) why = read_detail(image, d, out.textures.size(), out.details[d]);
    }
    if (why == nullptr) return true;
    out = {}, error = why;
    return false;
}

bool read_terrain(std::span<const std::uint8_t> data, std::size_t at, bool disc, std::vector<TerrainChunk>& out, std::string& error) {
    PacketBytes in{data};
    out.clear();
    const std::size_t table = (disc ? at : 0) + in.at<std::uint32_t>(at), count = in.at<std::uint32_t>(at + 4);
    if (!in.good || count > 8192) return error = "the ground's table is not as expected", false;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t entry = table + 0x40 * i;
        if (!read_terrain_chunk(data, entry, (disc ? table : 0) + in.at<std::uint32_t>(entry + 0x10), out.emplace_back(), error)) {
            error = "chunk " + std::to_string(i) + ": " + error;
            out.clear();
            return false;
        }
    }
    return true;
}

}  // namespace rac::formats
