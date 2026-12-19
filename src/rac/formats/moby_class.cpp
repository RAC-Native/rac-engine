// See moby_class.h.
#include <rac/formats/moby_class.h>

#include <rac/formats/packet_bytes.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rac::formats {

namespace {

using Bytes = PacketBytes;

// What the skinning program keeps between the packets of a detail: the matrices in its memory (a joint's, or a mix of them) and the
// vertices it has skinned
struct Skinning {
    struct Matrix {  // a quadword of its memory: a row of what was stored there
        std::array<std::uint8_t, 3> joint{}, weight{};
        std::uint8_t joints = 0, row = 0;
        std::uint32_t store = 0;  // which store it is of
    };
    std::array<Matrix, 256> memory{};
    std::array<MobyVertex, 512> cache{};
    std::uint32_t stores = 0;

    void put(std::uint8_t at, Matrix m) {
        m.store = ++stores;
        for (std::uint8_t r = 0; r < 4; ++r) m.row = r, memory[static_cast<std::uint8_t>(at + r)] = m;
    }
    void put_joint(std::uint8_t at, std::uint32_t joint) {
        Matrix m;
        m.joints = 1;
        m.joint[0] = static_cast<std::uint8_t>(joint);
        put(at, m);
    }
    // (joints 0: there is no whole matrix there)
    Matrix get(std::uint8_t at) const {
        const Matrix& m = memory[at];
        for (std::uint8_t r = 0; r < 4; ++r) {
            const Matrix& x = memory[static_cast<std::uint8_t>(at + r)];
            if (x.store != m.store || x.row != r) return {};
        }
        return m;
    }
};

// The vertex data at `d`, `size` bytes: halfwords (the joints' matrices sent first, the vertices with two joints, three and one, the
// shared ones, all of them, where the vertices are, how many of the last take the flat colour), then the lists they count
const char* read_vertices(Bytes& in, std::size_t d, std::size_t size, Skinning& skin, std::vector<MobyVertex>& out) {
    const auto half = [&](std::size_t a) { return std::uint32_t{in.at<std::uint16_t>(d + a)}; };
    const std::uint32_t sent = half(0), two = half(2), three = half(4), n = two + three + half(6), shared = half(8), all = half(10), first = half(12), flat = half(14);
    const std::size_t shared_at = 0x10 + ((2 * std::size_t{sent} + 6) & 0xf8);
    if (n + shared != all || all > 512 || first + 16 * std::size_t{n} > size || shared_at + 2 * std::size_t{shared} > size) return "a packet's vertices are not as expected";
    for (std::uint32_t i = 0; i < sent; ++i) skin.put_joint(in.at<std::uint8_t>(d + 0x11 + 2 * i), in.at<std::uint8_t>(d + 0x10 + 2 * i));
    // where in the cache each goes: the low bits of the record seven places later; past the vertices the quadwords after them, whose last
    // has six
    const std::size_t rest = (size - first) / 16 - n;
    const auto place = [&](std::uint32_t i) -> std::uint32_t {
        const std::size_t r = std::size_t{i} + 7;
        if (rest == 0 || r < n + rest) return r < n + rest ? half(first + 16 * r) & 0x1ff : 0;
        const std::size_t k = r - n - rest;
        return k < 6 ? half(first + 16 * (n + rest - 1) + 4 + 2 * k) & 0x1ff : 0;
    };
    const std::size_t before = out.size();
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::size_t r = d + first + 16 * std::size_t{i};
        const std::uint32_t head = in.at<std::uint16_t>(r);
        std::uint8_t b[10];
        for (std::size_t k = 0; k < 10; ++k) b[k] = in.at<std::uint8_t>(r + k);
        Skinning::Matrix m;
        if (i >= two + three) {
            skin.put_joint(b[3], head >> 9);
            m = skin.get(b[2]);
        } else {
            const std::uint32_t joints = i < two ? 2 : 3;
            if (joints == 2) skin.put_joint(b[6], head >> 9);
            const std::uint8_t from[3] = {b[2], b[3], static_cast<std::uint8_t>(head >> 8 & 0xfe)};
            m.joints = static_cast<std::uint8_t>(joints);
            for (std::size_t k = 0; k < joints; ++k) {
                const Skinning::Matrix one = skin.get(from[k]);
                if (one.joints != 1) m.joints = 0;  // (a mix of a mix: none has it)
                m.joint[k] = one.joint[0];
                m.weight[k] = b[4 + k];
            }
            if (m.joints == 0) m = {};
            skin.put(b[7], m);
        }
        MobyVertex v;
        v.pos = in.three<std::int16_t>(r + 10);
        v.normal = {b[8], b[9]};
        v.joint = m.joint;
        v.weight = m.weight;
        v.joints = m.joints;
        out.push_back(v);
        skin.cache[place(i)] = v;
    }
    for (std::uint32_t i = 0; i < shared; ++i) out.push_back(skin.cache[in.at<std::uint16_t>(d + shared_at + 2 * i) >> 7]);
    for (std::size_t i = out.size() - std::min<std::size_t>(flat, all); i < out.size(); ++i) out[i].flat = true;
    return out.size() - before == all ? nullptr : "a packet's vertices are not as expected";
}

// A packet's VIF list: its vertices' texture coordinates, the strips, the registers of the textures in it
const char* read_packet(Bytes& in, std::size_t vif, std::size_t vif_size, std::size_t data, std::size_t data_size, Skinning& skin, std::int32_t& bound, TextureUse& bound_use, std::uint32_t packet, MobyDetail& out) {
    const std::size_t first = out.vertices.size();
    if (data_size == 0) return nullptr;
    if (const char* why = read_vertices(in, data, data_size, skin, out.vertices)) return why;
    std::size_t strips = 0, strips_end = 0, registers = 0, registers_end = 0;
    for (std::size_t i = vif, end = vif + vif_size; i + 4 <= end;) {
        const std::uint32_t code = in.at<std::uint32_t>(i), command = code >> 24 & 0x7f;
        i += 4;
        if (command < 0x60) {
            if (command == 0x20) i += 4;
            if (command == 0x30 || command == 0x31) i += 16;
            continue;
        }
        const std::uint32_t kind = command & 15, many = code >> 16 & 0xff, n = many == 0 ? 256 : many;
        const std::size_t bytes = (n * ((kind >> 2) + 1) * (32u >> (kind & 3)) / 8 + 3) & ~std::size_t{3};
        if (bytes > end - i) return "a packet's list is past its end";
        if (kind == 5) {  // (halfwords by twos: s t)
            for (std::size_t k = 0; k < n && first + k < out.vertices.size(); ++k) out.vertices[first + k].st = {in.at<std::int16_t>(i + 4 * k), in.at<std::int16_t>(i + 4 * k + 2)};
        } else if (kind == 14) {  // (bytes)
            strips = i, strips_end = i + bytes;
        } else if (kind == 12) {  // (words)
            registers = i, registers_end = i + bytes;
        } else {
            return "a packet unpacks what is not expected";
        }
        i += bytes;
    }
    if (strips == 0) return "a packet without strips";
    // a byte a vertex, from 1 on (with the top bit: no triangle ends at it); 0: another texture, the next strip's first vertex beside the
    // registers, one a quadword (the first's in the header), 0 there too at the end, whose last three vertices the program never sends
    std::uint32_t next = in.at<std::uint8_t>(strips + 2);
    std::size_t texture = 0;
    std::uint32_t run[3] = {}, length = 0;
    MobyPart* part = nullptr;
    const auto take_part = [&] {
        if (out.parts.empty() || out.parts.back().packet != packet || out.parts.back().texture != bound || out.parts.back().use.clamp != bound_use.clamp || out.parts.back().use.levels != bound_use.levels) {
            out.parts.push_back({bound, bound_use, packet, {}});
        }
        part = &out.parts.back();
    };
    const auto sent = [&] {  // (where the last is, and that the list ends)
        std::uint32_t more = next;
        std::size_t t = 0;
        for (std::size_t i = strips + 4; i < strips_end; ++i) {
            if (in.at<std::uint8_t>(i) != 0) continue;
            if (more == 0) return i - 3;
            if (registers == 0 || registers + 0x40 * (t + 1) > registers_end) break;
            more = in.at<std::uint8_t>(registers + 0x10 * t++ + 0xc);
        }
        return std::size_t{0};
    };
    const std::size_t stop = sent();
    if (stop == 0) return "a packet's strips do not end";
    for (std::size_t i = strips + 4; i < stop; ++i) {
        std::uint32_t v = in.at<std::uint8_t>(i);
        bool closes = v < 0x80;
        v &= 0x7f;
        if (closes && v == 0) {
            v = next & 0x7f;
            closes = next < 0x80;
            const std::size_t r = registers + 0x40 * texture;
            bound = in.at<std::int32_t>(r + 0x20);
            bound_use = texture_use(in.b, r, 4);
            next = in.at<std::uint8_t>(registers + 0x10 * texture++ + 0xc);
            length = 0;
            part = nullptr;
        }
        if (v == 0 || first + v > out.vertices.size()) return "a packet's strip goes through a vertex that is not there";
        run[0] = run[1], run[1] = run[2], run[2] = static_cast<std::uint32_t>(first + v - 1);
        if (++length < 3 || !closes) continue;
        if (run[0] == run[1] || run[1] == run[2] || run[0] == run[2]) continue;
        if (out.vertices[run[0]].joints == 0 || out.vertices[run[1]].joints == 0 || out.vertices[run[2]].joints == 0) {
            ++out.left_out;
            continue;
        }
        if (part == nullptr) take_part();
        part->indices.insert(part->indices.end(), run, run + 3);
    }
    return in.good ? nullptr : "a packet past the data";
}

// The packets' table at `table`: 16 bytes each, its VIF list (a place, how many quadwords) and its vertex data (the same, at +8)
bool read_packets(Bytes& in, std::size_t table, std::size_t base, const std::array<std::uint32_t, 4>& counts, MobyClass& out, std::string& error) {
    std::size_t e = table;
    Skinning high;
    for (std::size_t d = 0; d < 4; ++d) {
        Skinning skin = d == 1 ? Skinning{} : high;  // (those past the metal ones are skinned after the high ones)
        std::int32_t bound = -1;
        TextureUse use;
        if (d == 2) {  // (another layout)
            out.metal = counts[d];
            e += 16 * std::size_t{counts[d]};
            continue;
        }
        for (std::uint32_t k = 0; k < counts[d]; ++k, e += 16) {
            const std::size_t vif = in.at<std::uint32_t>(e), data = in.at<std::uint32_t>(e + 8);
            const char* why = read_packet(in, base + vif, 16 * std::size_t{in.at<std::uint16_t>(e + 4)}, base + data, 16 * std::size_t{in.at<std::uint8_t>(e + 12)}, skin, bound, use, k, out.details[d]);
            if (why == nullptr && !in.good) why = "a packet past the data";
            if (why != nullptr) {
                error = why;
                return false;
            }
        }
        if (d == 0) high = skin;
    }
    return true;
}

}  // namespace

bool read_moby_class(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, MobyClass& out, std::string& error) {
    out = {};
    Bytes in{data};
    const std::uint32_t table = in.at<std::uint32_t>(at);
    out.joints = in.at<std::uint8_t>(at + 8);
    out.scale = in.at<float>(at + 0x24);
    for (std::size_t k = 0; k < 4; ++k) out.bounds[k] = in.at<float>(at + 0x30 + 4 * k);
    if (!in.good) {
        error = "a class past the data";
        return false;
    }
    if (table == 0) return true;
    std::array<std::uint32_t, 4> counts{in.at<std::uint8_t>(at + 4), in.at<std::uint8_t>(at + 5), in.at<std::uint8_t>(at + 6), 0};
    // more of them, when what +0x10 points at does not come right after
    const std::size_t end = table + 16 * (std::size_t{counts[0]} + counts[1] + counts[2]), after = in.at<std::uint32_t>(at + 0x10);
    if (after > end && after - end < 0x1000) counts[3] = static_cast<std::uint32_t>((after - end) / 16);
    return read_packets(in, base + table, base, counts, out, error);
}

bool read_moby_mesh(std::span<const std::uint8_t> data, MobyClass& out, std::string& error) {
    out = {};
    Bytes in{data};
    const std::array<std::uint32_t, 4> counts{in.at<std::uint8_t>(0), in.at<std::uint8_t>(1), in.at<std::uint8_t>(2), 0};
    const std::uint32_t table = in.at<std::uint32_t>(4);
    if (!in.good) {
        error = "a mesh past the data";
        return false;
    }
    return read_packets(in, table, 0, counts, out, error);
}

std::array<float, 3> moby_normal(std::array<std::uint8_t, 2> angles) {
    const float a = static_cast<float>(angles[0]) * std::numbers::pi_v<float> / 128, e = static_cast<float>(angles[1]) * std::numbers::pi_v<float> / 128;
    return {std::cos(a) * std::cos(e), std::sin(a) * std::cos(e), std::sin(e)};
}

}  // namespace rac::formats
