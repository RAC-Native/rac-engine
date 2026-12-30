// Diagnostic only. Included at the two GS decode sites by trace.patch.
// Run on little-endian hosts with libxxhash. No images are saved.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <vector>

extern "C" unsigned long long XXH3_64bits(const void*, size_t);

namespace pack_probe {
inline std::string digest(const void* bytes, size_t count) {
    char hex[17];
    std::snprintf(hex, sizeof hex, "%llx", XXH3_64bits(bytes, count));
    return hex;
}

struct Axis {
    unsigned origin = 0, extent = 0;
};

inline Axis window(unsigned size, unsigned mode, unsigned low, unsigned high) {
    if (mode == 2 && high >= low && (high - low + 1 < size || high >= size))
        return {low, high - low + 1};
    if (mode == 3 && low) {
        const unsigned n = (low & ~high) + 1;
        if (n < size || (high && n == size)) return {high, n};
    }
    return {};
}

// Full surface at one level on a cache miss, plus indexed regions at draws. TEX0 may itself point to a lower mip.
// Called before read tracking starts, with the GS's usual lock held.
template<class Memory>
void capture(const Memory& mem, uint64_t t, uint64_t a, const uint64_t* clamp = nullptr) {
    static const char* path = std::getenv("RAC_PACK_TRACE");
    if (!path || !*path) return;
    const unsigned p = (t >> 20) & 63, bp = t & 16383, bw = (t >> 14) & 63;
    unsigned w = 1u << ((t >> 26) & 15), h = 1u << ((t >> 30) & 15);
    Axis u, v;
    if (clamp) {
        // Only T8 atlas draws here. Ignore common unrestricted draws.
        if (p != 19 || (*clamp & 10) == 0) return;
        u = window(w, *clamp & 3, (*clamp >> 4) & 1023, (*clamp >> 14) & 1023);
        v = window(h, (*clamp >> 2) & 3, (*clamp >> 24) & 1023, (*clamp >> 34) & 1023);
        if (!u.extent && !v.extent) return;
        if (u.extent) w = u.extent;
        if (v.extent) h = v.extent;
    }
    const bool eight = p == 19 || p == 27, four = p == 20 || p == 36 || p == 44;
    const bool indexed = eight || four;
    unsigned bits = (t >> 20) & 0x3fff;
    const unsigned cpsm = (t >> 51) & 15;
    std::string name;
    if (w > 1024 || h > 1024 || (!indexed && p != 0 && p != 1 && p != 2 && p != 10) ||
        (indexed && (((t >> 55) & 63) || (cpsm != 0 && cpsm != 2 && cpsm != 10)))) {
        name = "unsupported";
    } else {
        const unsigned dx = p == 19 ? 16 : p == 20 ? 32 : 8;
        const unsigned dy = dx == 8 ? 8 : 16;
        std::vector<uint8_t> bytes;
        if ((p == 0 || p == 19 || p == 20) && w >= dx && h >= dy && !u.extent && !v.origin) {
            for (unsigned y = 0; y < h; y += dy)
                for (unsigned x = 0; x < w; x += dx) {
                    const auto off = p == 19 ? mem.addr8(bp, bw, x, y) :
                                     p == 20 ? mem.addr4(bp, bw, x, y) / 2 : mem.addr32(bp, bw, x, y);
                    const auto* block = mem.vram() + off;
                    bytes.insert(bytes.end(), block, block + 256);
                }
        } else {
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x) {
                    if (indexed) bytes.push_back(mem.read_pixel(p, bp, bw, u.origin + x, v.origin + y));
                    else {
                        const uint32_t rgba = mem.texel(t, a, x, y);
                        for (int k = 0; k < 32; k += 8) bytes.push_back(rgba >> k);
                    }
                }
        }
        name = digest(bytes.data(), bytes.size());
        if (indexed) {
            // Read the palette as a direct surface, preserving TEXA for CT16.
            const uint64_t ct = ((t >> 37) & 16383) | (1u << 14) | (cpsm << 20);
            uint32_t colours[256];
            const unsigned n = eight ? 256 : 16;
            for (unsigned i = 0; i < n; ++i) {
                unsigned j = eight ? (i & 231) | ((i & 8) << 1) | ((i & 16) >> 1) : i;
                colours[i] = mem.texel(ct, a, j % (eight ? 16 : 8), j / (eight ? 16 : 8));
            }
            name += "-" + digest(colours, 4 * n);
        } else if (p != 0) {
            bits |= ((a & 255) << 15) | ((a & 0x8000) << 8) | (((a >> 32) & 255) << 24);
        }
        if (clamp) name += "-r" + std::to_string(u.extent) + "x" + std::to_string(v.extent);
        char suffix[10];
        std::snprintf(suffix, sizeof suffix, "-%08x", bits);
        name += suffix;
    }
    static std::mutex mutex;
    std::lock_guard<std::mutex> guard(mutex);
    static std::set<std::string> seen;
    static FILE* out = std::fopen(path, "w");
    if (out && seen.insert(name == "unsupported" ? std::to_string(t) : name).second) {
        std::fprintf(out, "%s\t%llx\t%llx\n", name.c_str(), (unsigned long long)t, (unsigned long long)a);
        std::fflush(out);
    }
}

// Compare the very same base and CLUT with and without the following resident levels.
// Sample the first draw per binding. MXL is an upper bound, not an observed emulator LOD.
template<class Memory, class State>
void chain(const Memory& mem, const State& s) {
    static const char* path = std::getenv("RAC_PACK_CHAINS");
    if (!path || !*path) return;
    const auto t = s.tex0;
    if (((t >> 20) & 63) != 19 || ((t >> 51) & 1023) || ((s.tex1 >> 6) & 7) < 2) return;
    const unsigned last = std::min(unsigned(s.tex1 >> 2 & 7), 3u);
    unsigned w = 1u << (t >> 26 & 15), h = 1u << (t >> 30 & 15);
    if (!last || w > 1024 || h > 1024) return;
    static std::mutex mutex;
    std::lock_guard<std::mutex> guard(mutex);
    static std::set<std::tuple<uint64_t, uint64_t, unsigned>> seen;
    if (!seen.emplace(t, s.miptbp1, last).second) return;
    static FILE* out = std::fopen(path, "w");
    if (!out) return;
    const unsigned clut = (t >> 37 & 16383) | 16384;
    uint32_t pal[256];
    for (unsigned i = 0; i < 256; ++i) {
        const unsigned j = (i & 231) | ((i & 8) << 1) | ((i & 16) >> 1);
        pal[i] = mem.texel(clut, s.texa, j % 16, j / 16);
    }
    const auto palette = digest(pal, sizeof pal);
    // A lower level can be the first address the draw actually uses. Include these
    // starts separately. Only the intersection with the decode trace counts as seen.
    for (unsigned first = 0; first < last; ++first) {
        const unsigned tw = t >> 26 & 15, th = t >> 30 & 15;
        if (first > tw || first > th) break;
        w = 1u << (tw - first);
        h = 1u << (th - first);
        const unsigned bits = 19 | ((tw - first) << 6) | ((th - first) << 10);
        std::vector<uint8_t> bytes;
        for (unsigned i = first; i <= last; ++i, w >>= 1, h >>= 1) {
            const uint64_t binding = i ? s.miptbp1 >> (20 * (i - 1)) : t;
            const unsigned bp = binding & 16383, bw = binding >> 14 & 63;
            if (!w || !h || !bw || !bp) break;
            if (w < 16 || h < 16) {
                for (unsigned y = 0; y < h; ++y)
                    for (unsigned x = 0; x < w; ++x) bytes.push_back(mem.read_pixel(19, bp, bw, x, y));
            } else {
                for (unsigned y = 0; y < h; y += 16)
                    for (unsigned x = 0; x < w; x += 16) {
                        const auto* block = mem.vram() + mem.addr8(bp, bw, x, y);
                        bytes.insert(bytes.end(), block, block + 256);
                    }
            }
            std::fprintf(out, "%s-%s-%08x ", digest(bytes.data(), bytes.size()).c_str(), palette.c_str(), bits);
        }
        std::fprintf(out, "/%u\n", last - first);
    }
    std::fflush(out);
}
} // namespace pack_probe
