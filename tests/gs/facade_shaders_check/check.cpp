// (facade_shaders_check) each embedded shader's words against <dir>/<name>.spv, compiled by hand: the same, or exit 1
#include <rac/gs_gpu/gs_facade_shaders.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) return std::fprintf(stderr, "facade_shaders_check <dir of .spv>\n"), 2;
    namespace F = rac::gs_gpu::facade;
    const std::map<rac::gpu::ShaderId, const char*> names = {
        {F::kVert, "gs.vert"}, {F::kFrag, "gs.frag"}, {F::kEarly, "gs_early.frag"}, {F::kFetch, "gs_fetch.frag"}, {F::kDst, "gs_dst.frag"},
        {F::kMrpGs, "mrp_gs.vert"}, {F::kMrpGsz, "mrp_gsz.vert"}, {F::kTie, "tie.vert"}, {F::kMrpTie, "mrp_tie.vert"},
        {F::kMrpTieInst, "mrp_tie_inst.vert"}, {F::kTfragComp, "mrp_tfrag.comp"}, {F::kSimple, "gs_simple.frag"},
        {F::kSimpleEarly, "gs_simple_early.frag"}, {F::kMrpAo, "mrp_ao.vert"}, {F::kMrpMxaoPyr, "mrp_mxao_pyr.frag"},
        {F::kMrpMxao, "mrp_mxao.frag"}, {F::kMrpAoBlur, "mrp_ao_blur.frag"}};
    int bad = 0, n = 0;
    for (const rac::gpu::ShaderBlob& b : F::embedded_shaders()) {
        ++n;
        const std::string path = std::string(argv[1]) + "/" + names.at(b.id) + ".spv";
        std::ifstream in(path, std::ios::binary);
        const std::string want((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const bool same = in.good() || in.eof() ? want.size() == b.size && std::memcmp(want.data(), b.code, b.size) == 0 : false;
        if (!same) ++bad;
        std::printf("%-22s %6llu bytes  %s\n", names.at(b.id), static_cast<unsigned long long>(b.size), same ? "the same" : "DIFFERS");
    }
    std::printf("facade_shaders_check: %d shaders, %d differ\n", n, bad);
    return bad == 0 && n >= 13 ? 0 : 1;
}
