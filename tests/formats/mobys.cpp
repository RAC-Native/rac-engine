// mobys <iso> <assets/generated/mrp/moby>: the moby classes as rac::formats reads them. With KICKS (RAC3) against the game's assets, whose
// triangles are what the original VU1 program kicks (src/formats/moby_mrp.h): the same ones, in the same order, with the same textures.
#include <formats/level_container.h>
#ifdef KICKS
#include <formats/moby_mrp.h>
#endif
#include <rac/formats/level_core.h>
#include <rac/formats/moby_class.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace G = GAME_NS::formats;
namespace F = rac::formats;

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    G::Disc disc;
    std::string error;
    if (!disc.open(argv[1], error)) return std::printf("%s\n", error.c_str()), 1;
    std::size_t classes = 0, unread = 0, triangles = 0, differing = 0, left_out = 0, stitches = 0, extra = 0, untraced = 0, metal = 0, said = 0, levels = 0, vertices = 0, two = 0, three = 0;
    for (int level = 0; level < 64; ++level) {
        const std::filesystem::path dir = std::string(argv[2]) + "/level" + std::to_string(level);
#ifdef KICKS
        if (!std::filesystem::exists(dir)) continue;
#endif
        G::LevelFiles files;
        F::LevelCore k;
        k.level = level;
        if (!G::read_level_files(disc, level, files, error) || !G::primary_range(files, G::PrimaryRange::CoreIndex, k.index, error) || !G::primary_range(files, G::PrimaryRange::GsRam, k.gs_ram, error) ||
            !G::primary_range(files, G::PrimaryRange::CoreData, k.data, error) || !F::parse_level_core(k, static_cast<std::uint32_t>(files.ranges[static_cast<int>(G::PrimaryRange::CoreData)].size), error)) {
            std::printf("level %d: %s\n", level, error.c_str());
            continue;
        }
        ++levels;
        for (const F::ClassRecord& r : k.moby_classes) {
            if (r.offset == 0) continue;
            F::MobyClass c;
            if (!F::read_moby_class(k.data, r.offset, r.offset, c, error)) {
                if (++said < 20) std::printf("level %d class %u: %s\n", level, r.id, error.c_str());
                ++unread;
                continue;
            }
            for (const F::MobyDetail& d : c.details) {
                left_out += d.left_out;
                for (const F::MobyPart& q : d.parts) triangles += q.indices.size() / 3;
                for (const F::MobyVertex& v : d.vertices) ++vertices, two += v.joints == 2, three += v.joints == 3;
            }
#ifndef KICKS
            ++classes;
#else
            namespace M = GAME_NS::mrp;
            M::MobyClass asset;
            if (!M::read_class((dir / (std::to_string(r.id) + ".mrpm")).string(), asset)) continue;
            ++classes;
            std::array<std::vector<std::array<std::uint32_t, 4>>, 4> want, have;
            std::array<std::uint32_t, 4> first{};
            std::int32_t bound = -1;
            int lod = -1;
            for (const M::Packet& p : asset.packets) {
                if (p.lod == 2) {
                    ++metal;
                    continue;
                }
                if (p.lod != lod) lod = p.lod, bound = -1;
                if (!p.kicks_ok) ++untraced;
                std::vector<std::uint32_t> run;
                for (const M::KickOp& o : p.ops) {
                    if (o.kind == M::KickKind::Tag) run.clear();
                    else if (o.kind == M::KickKind::Ad) {
                        if ((o.qword[2] & 0xff) == 6) bound = static_cast<std::int32_t>(o.qword[0]), run.clear();
                    } else {
                        const M::KickVertex& v = p.verts[o.vertex];
                        if (v.pos != v.uv || v.pos != v.col) ++extra;
                        run.push_back(first[p.lod] + v.pos - 1);
                        const std::size_t n = run.size();
                        if (n < 3 || v.adc) continue;
                        if (run[n - 3] == run[n - 2] || run[n - 2] == run[n - 1] || run[n - 3] == run[n - 1]) {
                            ++stitches;
                            continue;
                        }
                        want[p.lod].push_back({run[n - 3], run[n - 2], run[n - 1], static_cast<std::uint32_t>(bound)});
                    }
                }
                first[p.lod] += p.n_slots;
            }
            for (std::size_t d = 0; d < 4; ++d) {
                for (const F::MobyPart& q : c.details[d].parts)
                    for (std::size_t i = 0; i + 2 < q.indices.size(); i += 3) have[d].push_back({q.indices[i], q.indices[i + 1], q.indices[i + 2], static_cast<std::uint32_t>(q.texture)});
                if (want[d] == have[d]) continue;
                ++differing;
                if (++said < 20) {
                    std::size_t i = 0;
                    while (i < want[d].size() && i < have[d].size() && want[d][i] == have[d][i]) ++i;
                    std::printf("level %d class %u detail %zu: %zu triangles, %zu read (%u left out); from %zu:", level, r.id, d, want[d].size(), have[d].size(), c.details[d].left_out, i);
                    if (i < want[d].size()) std::printf(" %u %u %u t%d", want[d][i][0], want[d][i][1], want[d][i][2], static_cast<int>(want[d][i][3]));
                    if (i < have[d].size()) std::printf(" / %u %u %u t%d", have[d][i][0], have[d][i][1], have[d][i][2], static_cast<int>(have[d][i][3]));
                    std::printf("\n");
                }
            }
#endif
        }
    }
    std::printf("%zu levels, %zu moby classes, %zu not read, %zu triangles, %zu details not the same, %zu triangles left out, %zu stitches, %zu vertices (%zu of two joints, %zu of three), %zu odd kicks, %zu packets not traced, %zu of metal not read\n",
                levels, classes, unread, triangles, differing, left_out, stitches, vertices, two, three, extra, untraced, metal);
    return classes != 0 && unread == 0 && differing == 0 ? 0 : 1;
}
