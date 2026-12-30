#pragma once
#include "packs.h"
#include <algorithm>
#include <atomic>
#include <map>
#include <type_traits>

namespace rac::packs {
struct Source {
    std::array<std::uint32_t, 256> palette;
    Bytes rows;
    bool operator==(const Source&) const = default;
};
bool known(const Source& source);
std::uint64_t next_id();
Picture crop(const Source& source, unsigned width, unsigned height, unsigned x, unsigned y, unsigned w, unsigned h);

// Only the display copy changes. Never write back into GS storage.
template <class Memory>
std::shared_ptr<const Source> snapshot(const Memory& mem, std::uint64_t t, std::uint64_t a, std::vector<std::uint32_t>& rgba) {
    const unsigned psm = (t >> 20) & 63;
    if (!enabled() || (psm != 19 && psm != 27) || ((t >> 51) & 1023)) return {};
    const unsigned w = 1u << (t >> 26 & 15), h = 1u << (t >> 30 & 15);
    if (w > 1024 || h > 1024) return {};
    unsigned bp = t & 16383, bw = (t >> 14) & 63, clut = (t >> 37) & 16383;
    auto src = std::make_shared<Source>();
    for (unsigned i = 0; i < 256; ++i) src->palette[i] = mem.texel(clut | (1u << 14), a, i % 16, i / 16);
    if (!known(*src)) return {};
    src->rows.resize(w * h);
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) src->rows[y * w + x] = mem.read_pixel(psm, bp, bw, x, y);
    if (auto img = find(w, h, src->palette, {&src->rows, 1}, 1, psm)) {
        rgba.resize(w * h);
        copy(*img, 0, w, h, rgba.data(), false);
    }
    return psm == 19 ? src : nullptr;
}

// Repeated primitives reuse one immutable result. Only combine levels actually present
// in the snapshot, with the same palette. Synthetic absent levels carry no source.
template <class Primitive> void draw(Primitive& p) {
    if (!p.tex || !p.tex->pack_source) return;
    const auto clamp = p.st.clamp;
    const bool region = (clamp & 15) == 10;
    if (!region && !p.mip_n) return;
    if (p.mip_n < 0 || p.mip_n > 3 || (region && p.mip_n)) return;
    using Ref = std::remove_cvref_t<decltype(p.tex)>;
    using Tex = std::remove_const_t<typename Ref::element_type>;
    using Key = std::array<std::uint64_t, 5>;
    struct Match {
        std::weak_ptr<const Tex> original;
        std::array<Ref, 4> levels;
    };
    static thread_local std::map<Key, Match> cache;
    static thread_local size_t bytes = 0;
    Key key{p.tex->id, region ? clamp : 0};
    const auto& src = *p.tex->pack_source;
    for (int l = 0; l < p.mip_n; ++l) {
        const auto& m = p.mip_tex[l];
        if (!m || !m->pack_source) return;
        key[2 + l] = m->id;
    }
    if (bytes >= (24u << 20) || cache.size() >= 4096) {
        cache.clear();
        bytes = 0;
    }
    Match& result = cache[key];
    if (result.original.lock() != p.tex) {
        result = {};
        result.original = p.tex;
        const unsigned width = p.tex->w, height = p.tex->h;
        Picture picture;
        unsigned x = 0, y = 0, w = width, h = height;
        if (region) {
            x = clamp >> 4 & 1023;
            y = clamp >> 24 & 1023;
            w = (clamp >> 14 & 1023) + 1 - x;
            h = (clamp >> 34 & 1023) + 1 - y;
            if (!w || !h || w > width || h > height || x + w > width || y + h > height || w == width || h == height) return;
            picture = crop(src, width, height, x, y, w, h);
        } else {
            std::array<Bytes, 4> levels{src.rows};
            for (int l = 0; l < p.mip_n; ++l) {
                const auto& m = *p.mip_tex[l];
                if (m.w != (p.tex->w >> (l + 1)) || m.h != (p.tex->h >> (l + 1)) || m.pack_source->palette != src.palette) return;
                levels[l + 1] = m.pack_source->rows;
            }
            picture = find(width, height, src.palette, levels, p.mip_n + 1);
        }
        if (!picture) return;
        for (int l = 0; l <= p.mip_n; ++l) {
            auto out = std::make_shared<Tex>(l ? *p.mip_tex[l - 1] : *p.tex);
            out->id = next_id();
            if constexpr (requires { out->prev; }) out->prev = 0;
            if (region) {
                std::vector<std::uint32_t> area(w * h);
                copy(*picture, 0, w, h, area.data(), false);
                out->replacement = out->px;
                for (unsigned j = 0; j < h; ++j) std::copy_n(area.data() + j * w, w, out->replacement.data() + (y + j) * width + x);
            } else {
                out->replacement.resize(out->px.size());
                copy(*picture, l, out->w, out->h, out->replacement.data(), false);
            }
            bytes += out->px.size() * 9 + 1024;
            result.levels[l] = std::move(out);
        }
    }
    if (result.levels[0]) {
        p.tex = result.levels[0];
        for (int l = 0; l < p.mip_n; ++l) p.mip_tex[l] = result.levels[l + 1];
    }
}
} // namespace rac::packs
