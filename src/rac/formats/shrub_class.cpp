// See shrub_class.h.
#include <rac/formats/shrub_class.h>

#include <rac/formats/packet_bytes.h>

#include <map>

namespace rac::formats {

namespace {

// Four words (the texture prims, the GIF tags, the vertices, the quadword the vertices are at), the tags with the place each goes to
// in the GS packet, the prims (4 quadwords each, the place in their first one's last word), the vertices: x y z and the place, s t q and the colour
const char* read_packet(PacketBytes& in, std::size_t at, ShrubPacket& out) {
    const std::uint32_t textures = in.at<std::uint32_t>(at), tags = in.at<std::uint32_t>(at + 4), count = in.at<std::uint32_t>(at + 8), first = in.at<std::uint32_t>(at + 12);
    if (textures > 16 || tags > 256 || count == 0 || count > 512 || first > 0x1000) return "a packet's head is not as expected";
    const std::size_t a = at + first * std::size_t{16} + 8, b = a + count * std::size_t{8} + 8;  // (a VIF code or two before each)
    std::map<std::int32_t, std::uint16_t> by_slot;
    for (std::uint32_t i = 0; i < count; ++i) {
        ShrubVertex v;
        v.pos = in.three<std::int16_t>(a + 8 * std::size_t{i});
        v.stq = in.three<std::int16_t>(b + 8 * std::size_t{i});
        v.colour = in.at<std::uint16_t>(b + 8 * std::size_t{i} + 6) & 0x7fff;  // (bit 15: the last)
        by_slot[in.at<std::int16_t>(a + 8 * std::size_t{i} + 6)] = static_cast<std::uint16_t>(i);
        out.vertices.push_back(v);
    }
    const std::size_t tag = at + 16, prim = tag + 16 * std::size_t{tags};
    for (std::uint32_t k = 0; k < textures; ++k) {
        const std::size_t p = prim + 0x40 * std::size_t{k};
        out.textures.push_back(texture_use(in.b, p, 4));
        out.names.push_back(static_cast<std::uint8_t>(in.at<std::uint32_t>(p + 0x30)));
    }
    for (std::uint32_t k = 0; k < tags; ++k) {
        const std::uint32_t loops = in.at<std::uint32_t>(tag + 16 * std::size_t{k}) & 0x7fff;
        const std::int32_t to = in.at<std::int32_t>(tag + 16 * std::size_t{k} + 12);
        ShrubStrip s;
        for (std::uint32_t t = 0; t < textures; ++t)
            if (in.at<std::int32_t>(prim + 0x40 * std::size_t{t} + 12) < to) s.texture = static_cast<std::int32_t>(t);
        for (std::uint32_t i = 0; i < loops; ++i) {
            const auto v = by_slot.find(to + 1 + 3 * static_cast<std::int32_t>(i));
            if (v == by_slot.end()) return "a strip goes through a vertex that is not there";
            s.vertices.push_back(v->second);
        }
        out.strips.push_back(std::move(s));
    }
    return in.good ? nullptr : "a packet past the data";
}

}  // namespace

bool read_shrub_class(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, ShrubClass& out, std::string& error) {
    PacketBytes in{data};
    out = {};
    for (std::size_t k = 0; k < 4; ++k) out.bounds[k] = in.at<float>(at + 4 * k);
    out.scale = in.at<float>(at + 0x20);
    const std::int16_t packets = in.at<std::int16_t>(at + 0x28);
    const char* why = in.good ? nullptr : "past the data";
    for (std::int16_t k = 0; k < packets && why == nullptr; ++k)
        why = read_packet(in, (base != 0 ? base + 0x10 : 0) + in.at<std::uint32_t>(at + 0x40 + 8 * static_cast<std::size_t>(k)), out.packets.emplace_back());
    if (why == nullptr) return true;
    out = {}, error = why;
    return false;
}

}  // namespace rac::formats
