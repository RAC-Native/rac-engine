// tests/formats/levels.cpp: what the engine reads of every level's ties, shrubs and ground (rac/formats/{tie_class,shrub_class,terrain}.h)
// against what the game's programs were traced to draw (its world.mrpw: the kicked vertices) and, for the ground, against the memory the
// PS2 unpacker fills (rac/ps2/world_images.h). Usage: levels <iso> <assets/generated/mrp/world>
#include <formats/level_container.h>
#include <rac/formats/level_core.h>
#include <rac/formats/shrub_class.h>
#include <rac/formats/terrain.h>
#include <rac/formats/tie_class.h>
#include <rac/formats/wad_lz.h>
#include <rac/formats/world_asset.h>
#include <rac/ps2/world_images.h>

#include <cstdio>
#include <cstring>
#include <functional>
#include <map>

namespace G = GAME_NS::formats;
namespace F = rac::formats;
namespace M = rac::mrpw;
namespace GAME_NS::formats {  // (the level container's own)
bool is_wad_lz(const std::uint8_t* b, std::size_t n) { return rac::formats::is_wad_lz(b, n); }
bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out) { return rac::formats::wad_lz_decompress(b, n, out); }
}  // namespace GAME_NS::formats

std::map<std::string, std::size_t> g_sum;
int g_shown = 0;
void bad(const char* what, int level, std::size_t i, std::size_t packet) {
    ++g_sum[std::string("DIFFERS: ") + what];
    if (g_shown++ < 20) std::printf("level %d, %zu, packet %zu: %s\n", level, i, packet, what);
}
// the strips of a traced packet: their vertices' numbers
std::vector<std::vector<std::uint16_t>> strips_of(const std::vector<M::Op>& ops) {
    std::vector<std::vector<std::uint16_t>> all;
    for (const M::Op& op : ops) {
        if (op.kind == M::OpKind::Tag && (op.tag[0] & 0x7fff) != 0 && op.tag[0] >> 60 == 3) all.emplace_back();
        else if (op.kind == M::OpKind::Vertex && !all.empty()) all.back().push_back(static_cast<std::uint16_t>(op.index));
    }
    return all;
}

void ties(int level, std::size_t i, const F::TieClass& t, const M::TieClass& w) {
    for (const M::TiePacket& p : w.packets) {
        if (p.draws.empty() || !p.draws[0].kick_ok) {
            ++g_sum["tie packets the trace does not have"];
            continue;
        }
        const M::TieDraw& d = p.draws[0];
        const F::TiePacket& mine = t.details[p.lod].at(p.index_in_lod);
        const auto lane = [&](int n, int l) {
            float x = 0;
            const std::size_t at = 16 * static_cast<std::size_t>(n - 1) + 4 * static_cast<std::size_t>(l);
            if (n > 0 && at + 4 <= d.list.size()) std::memcpy(&x, &d.list[at], 4);
            return x;
        };
        const auto strips = strips_of(d.ops);
        bool same = strips.size() == mine.strips.size();
        for (std::size_t s = 0; same && s < strips.size(); ++s) {
            same = strips[s].size() == mine.strips[s].vertices.size();
            for (std::size_t k = 0; same && k < strips[s].size(); ++k) {
                const M::TieKickVertex& a = d.verts[strips[s][k]];
                const std::uint16_t n = mine.strips[s].vertices[k];
                const F::TieVertex& b = mine.vertices[n];
                same = a.colour == n + 1;
                for (int l = 0; l < 3; ++l) {
                    same = same && lane(a.pos, l) == b.pos[l] && lane(a.uv, l) == b.stq[l] / 4096.0f;
                    same = same && ((a.morph & 1) != 0 ? lane(a.pos - 1, l) : 0.0f) == b.morph[l];
                }
            }
        }
        if (same) ++g_sum["tie packets as drawn"];
        else bad("a tie packet", level, i, p.index_in_lod);
    }
}

void shrubs(int level, std::size_t i, const F::ShrubClass& t, const M::ShrubClass& w) {
    if (t.packets.size() != w.packets.size()) return bad("a shrub's packets", level, i, 0);
    for (std::size_t q = 0; q < w.packets.size(); ++q) {
        const M::ShrubPacket& p = w.packets[q];
        const F::ShrubPacket& mine = t.packets[q];
        if (!p.kick_ok) {
            ++g_sum["shrub packets the trace does not have"];
            continue;
        }
        const auto strips = strips_of(p.ops);
        bool same = strips.size() == mine.strips.size() && p.textures.size() == mine.textures.size();
        for (std::size_t k = 0; same && k < p.textures.size(); ++k) same = p.textures[k].local_texture == mine.names[k];
        for (std::size_t s = 0; same && s < strips.size(); ++s) {
            same = strips[s].size() == mine.strips[s].vertices.size();
            for (std::size_t k = 0; same && k < strips[s].size(); ++k) {
                const M::ShrubKickVertex& a = p.verts[strips[s][k]];
                const F::ShrubVertex& b = mine.vertices[mine.strips[s].vertices[k]];
                same = a.colour == b.colour;
                for (std::size_t l = 0; l < 3; ++l) same = same && p.pos[a.pos][l] == b.pos[l] && p.uv[a.uv][l] == b.stq[l];
            }
        }
        if (same) ++g_sum["shrub packets as drawn"];
        else bad("a shrub packet", level, i, q);
    }
}

// The ground: the strips and records walked in the unpacked memory itself
void ground(int level, const F::TerrainChunk& t, const M::TfragEntry& w) {
    for (int d = 0; d < 3; ++d) {
        M::TfragImage image = w.lods[static_cast<std::size_t>(2 - d)];
        GAME_NS::mrpw::tfrag_image(w, 2 - d, image);
        const F::TerrainDetail& mine = t.details[static_cast<std::size_t>(d)];
        const std::size_t end = image.image.size() / 16;
        if (end == 0) {
            if (!mine.strips.empty()) bad("an empty detail", level, w.index, static_cast<std::size_t>(d));
            continue;
        }
        const auto word = [&](std::size_t q, std::size_t l) {
            std::uint32_t v = 0;
            if (q < end) std::memcpy(&v, &image.image[16 * q + 4 * l], 4);
            return v;
        };
        const auto half = [&](std::size_t q, std::size_t l) { return word(q, l) & 0xffff; };
        const auto real = [&](std::size_t q, std::size_t l) {
            const std::uint32_t v = word(q, l);
            float f;
            std::memcpy(&f, &v, 4);
            return f;
        };
        const std::uint32_t records = half(1, 2), index = half(3, 1), strips = half(4, 2);
        const float bias = real(half(4, 3) + 1, 3);
        struct Going {
            std::uint32_t detail, a, b;
        };
        std::map<std::uint32_t, Going> going;
        const auto note = [&](std::uint32_t list, std::uint32_t parents, std::uint32_t n, std::uint32_t own) {
            for (std::uint32_t k = 0; k < n; ++k) going[half(list + k, 3)] = {own, half(half(parents + k / 4, k % 4), 3), half(list + k, 2)};
        };
        if (d < 2) note(half(2, 1), half(3, 2), half(0, 2), 1);
        if (d < 1) note(half(2, 3), half(4, 0), half(1, 0), 0);
        bool same = true;
        const std::function<void(std::uint32_t, std::uint16_t)> record = [&](std::uint32_t q, std::uint16_t n) {
            const F::TerrainRecord& r = mine.records.at(n);
            for (std::size_t l = 0; l < 3; ++l) same = same && static_cast<std::uint32_t>(r.pos[l]) == word(q, l);
            same = same && r.colour == (q >= records ? (q - records) / 2 : 0);
            const auto g = going.find(q);
            same = same && r.detail == (g == going.end() ? 2 : g->second.detail);
            if (g == going.end() || !same) return;
            record(g->second.a, r.parents[0]), record(g->second.b, r.parents[1]);
        };
        std::size_t s = strips, at = 0, vertices = 0;
        int count = static_cast<std::int16_t>(half(s, 0)) + 0x80, texture = static_cast<std::int16_t>(half(s, 2)) / 5;
        ++s;
        for (const F::TerrainStrip& strip : mine.strips) {
            same = same && static_cast<int>(strip.vertices.size()) == count && strip.texture == texture;
            for (std::size_t k = 0; same && k < strip.vertices.size(); ++k, ++at, ++vertices) {
                const std::uint32_t q = half(index + at / 4, at % 4);
                const F::TerrainVertex& v = mine.vertices.at(strip.vertices[k]);
                same = same && v.u == real(q, 0) - bias && v.v == real(q, 1) - bias;
                record(half(q, 3), v.record);
            }
            const int next = static_cast<std::int16_t>(half(s, 0));
            if (next == 0 && &strip != &mine.strips.back()) same = false;
            if (next != 0 && &strip == &mine.strips.back()) same = false;
            if (next < 0 && (static_cast<std::int16_t>(half(s, 1)) >= 0 || static_cast<std::int16_t>(half(s, 2)) >= 0)) texture = static_cast<std::int16_t>(half(s, 2)) / 5;
            count = next > 0 ? next : next + 0x80;
            ++s;
        }
        for (const F::TerrainRecord& r : mine.records)
            if (r.colour >= t.colours) ++g_sum["ground: colours past the chunk's"];
        g_sum["ground: kicked vertices"] += vertices;
        if (same) ++g_sum["ground: details as unpacked"];
        else bad("a chunk of the ground", level, w.index, static_cast<std::size_t>(d));
    }
}

// What a packet mirrors goes by its vertices' normals: each of length 1 (another list of the packet's is not)
void normals(int level, std::size_t i, const F::TieClass& c) {
    for (const auto& d : c.details)
        for (std::size_t p = 0; p < d.size(); ++p) {
            const F::TieSecond& s = d[p].second;
            if (d[p].matrix >= 0) ++g_sum["tie packets that move"], d[p].matrix < 16 ? void() : bad("a matrix past the level's", level, i, p);
            if (s.mirror == F::TieMirror::None) continue;
            ++g_sum[s.mirror == F::TieMirror::Moving ? "tie packets with a picture that moves" : "tie packets that mirror"];
            if (s.mirror == F::TieMirror::Moving) continue;
            for (const std::uint32_t n : s.normals) {
                const auto axis = [&](int up, int down, float one) { return static_cast<float>(static_cast<std::int32_t>(n << up) >> down) / one; };
                const float x = axis(21, 21, 1024), y = axis(10, 21, 1024), z = axis(0, 22, 512), l = x * x + y * y + z * z;
                if (l > 0.9f && l < 1.1f) continue;
                bad("a normal is not one", level, i, p);
                break;
            }
        }
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    G::Disc disc;
    std::string error;
    if (!disc.open(argv[1], error)) return std::printf("%s\n", error.c_str()), 1;
    for (int l = 0; l < G::kLevelSlots; ++l) {
        G::LevelFiles f;
        if (disc.level_entry(l).level_sector == 0 || !G::read_level_files(disc, l, f, error)) continue;
        F::LevelCore k;
        k.level = l;
        if (!(G::primary_range(f, G::PrimaryRange::CoreIndex, k.index, error) && G::primary_range(f, G::PrimaryRange::GsRam, k.gs_ram, error) &&
              G::primary_range(f, G::PrimaryRange::CoreData, k.data, error) &&
              F::parse_level_core(k, static_cast<std::uint32_t>(f.ranges[static_cast<int>(G::PrimaryRange::CoreData)].size), error)))
            continue;
        ++g_sum["levels"];
        M::World w;
        const bool traced = M::read_world(std::string(argv[2]) + "/level" + std::to_string(l) + "/world.mrpw", w);
        if (!traced) std::printf("level %d: no world.mrpw: read, not compared\n", l);
        std::map<std::uint32_t, const M::TieClass*> tie;
        std::map<std::uint32_t, const M::ShrubClass*> shrub;
        for (const auto& c : w.ties) tie[c.index] = &c;
        for (const auto& c : w.shrubs) shrub[c.index] = &c;
        const auto why = [&](const char* what, std::size_t i) { bad((std::string(what) + " not read: " + error).c_str(), l, i, 0); };
        for (std::size_t i = 0; i < k.tie_classes.size(); ++i) {
            const std::size_t o = k.tie_classes[i].offset;
            F::TieClass c;
            if (o == 0) continue;
            if (!F::read_tie_class(k.data, o, o, c, error)) why("a tie class", i);
            else if (++g_sum["tie classes"], normals(l, i, c); tie.contains(static_cast<std::uint32_t>(i))) ties(l, i, c, *tie[static_cast<std::uint32_t>(i)]);
        }
        for (std::size_t i = 0; i < k.shrub_classes.size(); ++i) {
            const std::size_t o = k.shrub_classes[i].offset;
            F::ShrubClass c;
            if (o == 0) continue;
            if (!F::read_shrub_class(k.data, o, o, c, error)) why("a shrub class", i);
            else if (++g_sum["shrub classes"]; shrub.contains(static_cast<std::uint32_t>(i))) shrubs(l, i, c, *shrub[static_cast<std::uint32_t>(i)]);
        }
        std::vector<F::TerrainChunk> chunks;
        if (!F::read_terrain(k.data, k.tfrags, true, chunks, error)) why("the ground", 0);
        g_sum["ground: chunks"] += chunks.size();
        for (const M::TfragEntry& e : w.tfrags)
            if (e.index < chunks.size()) ground(l, chunks[e.index], e);
    }
    bool good = g_sum["levels"] != 0;
    for (const auto& [what, n] : g_sum) std::printf("%s: %zu\n", what.c_str(), n), good = good && what.rfind("DIFFERS", 0) != 0;
    return good ? 0 : 1;
}
