#include <rac/formats/sky.h>

#include <rac/formats/packet_bytes.h>

#include <cstring>

namespace rac::formats {

namespace {
bool fail(std::string& error, const char* what) {
    error = what;
    return false;
}
}  // namespace

bool read_sky(std::span<const std::uint8_t> data, std::size_t at, std::size_t base, SkyLayout layout, SkyModel& out, std::string& error) {
    out = {};
    PacketBytes b{data};
    // the colour, the screen's clearing, the shells, the sprites, (+0xc) the textures; (+0x20) where each shell is
    for (std::size_t i = 0; i < 4; ++i) out.colour[i] = b.at<std::uint8_t>(at + i);
    out.clear_screen = b.at<std::int16_t>(at + 4);
    out.sprites = b.at<std::uint16_t>(at + 8);
    const std::int16_t shells = b.at<std::int16_t>(at + 6);
    if (!b.good || shells < 0 || shells > 8) return fail(error, "the sky's header is odd");
    for (std::int16_t k = 0; k < shells; ++k) {
        const std::size_t from = base + b.at<std::uint32_t>(at + 0x20 + 4 * static_cast<std::size_t>(k));
        SkyShell shell;
        std::int32_t clusters = 0;
        if (layout == SkyLayout::Rac2) {
            clusters = b.at<std::int32_t>(from);
            shell.textured = b.at<std::uint32_t>(from + 4) == 0;
        } else {
            clusters = b.at<std::int16_t>(from);
            shell.textured = (b.at<std::uint16_t>(from + 2) & 1) == 0;
            shell.turn = b.three<std::int16_t>(from + 4), shell.speed = b.three<std::int16_t>(from + 0xa);
        }
        if (!b.good || clusters < 0 || clusters > 4096) return fail(error, "a sky shell is odd");
        for (std::int32_t c = 0; c < clusters; ++c) {
            // its sphere, its data, the vertices and triangles, and where they are in the data
            const std::size_t h = from + 0x10 + 0x20 * static_cast<std::size_t>(c);
            SkyCluster s;
            for (std::size_t i = 0; i < 4; ++i) s.bounds[i] = b.at<float>(h + 4 * i);
            const std::size_t d = base + b.at<std::uint32_t>(h + 0x10);
            const std::int16_t vertices = b.at<std::int16_t>(h + 0x14), triangles = b.at<std::int16_t>(h + 0x16);
            const std::size_t v_at = d + b.at<std::uint16_t>(h + 0x18), st_at = d + b.at<std::uint16_t>(h + 0x1a), t_at = d + b.at<std::uint16_t>(h + 0x1c);
            if (!b.good || vertices < 0 || triangles < 0) return fail(error, "a sky cluster is odd");
            for (std::size_t v = 0; v < static_cast<std::size_t>(vertices); ++v) {
                const auto p = b.three<std::int16_t>(v_at + 8 * v);
                s.vertices.push_back({p[0], p[1], p[2], b.at<std::int16_t>(v_at + 8 * v + 6)});
                s.st.push_back({b.at<std::int16_t>(st_at + 4 * v), b.at<std::int16_t>(st_at + 4 * v + 2)});
            }
            for (std::size_t t = 0; t < static_cast<std::size_t>(triangles); ++t) {
                const auto i = b.three<std::uint8_t>(t_at + 4 * t);
                if (i[0] >= vertices || i[1] >= vertices || i[2] >= vertices) return fail(error, "a sky triangle's vertex is past its cluster's");
                s.triangles.push_back({i[0], i[1], i[2], b.at<std::uint8_t>(t_at + 4 * t + 3)});
            }
            if (!b.good) return fail(error, "a sky cluster is past the data");
            shell.clusters.push_back(std::move(s));
        }
        out.shells.push_back(std::move(shell));
    }
    return true;
}

bool read_sky_textures(std::span<const std::uint8_t> data, std::size_t at, std::vector<Texture>& out, std::string& error) {
    out.clear();
    PacketBytes b{data};
    const std::int16_t count = b.at<std::int16_t>(at + 0xc);
    const std::size_t records = at + b.at<std::uint32_t>(at + 0x10), texels = at + b.at<std::uint32_t>(at + 0x14);
    if (!b.good || count < 0 || count > 64) return fail(error, "the sky's header is odd");
    for (std::size_t k = 0; k < static_cast<std::size_t>(count); ++k) {
        // its palette and texels from the texels' place, its size
        const std::size_t r = records + 16 * k, palette = texels + b.at<std::uint32_t>(r), from = texels + b.at<std::uint32_t>(r + 4);
        Texture t;
        t.index = static_cast<std::uint32_t>(k);
        t.width = b.at<std::uint32_t>(r + 8), t.height = b.at<std::uint32_t>(r + 12);
        if (!b.good || t.width == 0 || t.height == 0 || t.width > 1024 || t.height > 1024) return fail(error, "a sky texture is odd");
        const std::size_t size = std::size_t{t.width} * t.height;
        if (palette + 1024 > data.size() || from + size > data.size()) return fail(error, "a sky texture is past the data");
        std::memcpy(t.palette.data(), &data[palette], 1024);
        t.mips.emplace_back(data.begin() + static_cast<std::ptrdiff_t>(from), data.begin() + static_cast<std::ptrdiff_t>(from + size));
        out.push_back(std::move(t));
    }
    return true;
}

}  // namespace rac::formats
