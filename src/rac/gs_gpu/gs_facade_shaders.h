// The GS module's facade shaders embedded (rac_gs_gpu_facade_shaders, src/rac/gs_gpu/FacadeShaders.cmake): include it only in a
// game that links that function's target. embedded_shaders() is the table for facade::make_device, its ids gs_facade_device.h's:
// the five always, the MRP's and the ties' as built (the AO's when the game's shaders have them).
#pragma once
#include <cstdint>
#include <vector>

#include <rac/facade/gpu_device.h>
#include <rac/gs_gpu/gs_facade_device.h>

namespace rac::gs_gpu::facade {
namespace spv {
#define RAC_GS_FACADE_SPV(var) inline constexpr std::uint32_t var[] = {
RAC_GS_FACADE_SPV(kVert)
#include "gs.vert.spv.inc"
};
RAC_GS_FACADE_SPV(kFrag)
#include "gs.frag.spv.inc"
};
RAC_GS_FACADE_SPV(kEarly)
#include "gs_early.frag.spv.inc"
};
RAC_GS_FACADE_SPV(kFetch)
#include "gs_fetch.frag.spv.inc"
};
RAC_GS_FACADE_SPV(kDst)
#include "gs_dst.frag.spv.inc"
};
RAC_GS_FACADE_SPV(kMrpGs)
#include "mrp_gs.vert.spv.inc"
};
RAC_GS_FACADE_SPV(kMrpGsz)
#include "mrp_gsz.vert.spv.inc"
};
RAC_GS_FACADE_SPV(kTie)
#include "tie.vert.spv.inc"
};
RAC_GS_FACADE_SPV(kMrpTie)
#include "mrp_tie.vert.spv.inc"
};
RAC_GS_FACADE_SPV(kMrpTieInst)
#include "mrp_tie_inst.vert.spv.inc"
};
RAC_GS_FACADE_SPV(kTfragComp)
#include "mrp_tfrag.comp.spv.inc"
};
RAC_GS_FACADE_SPV(kSimple)
#include "gs_simple.frag.spv.inc"
};
RAC_GS_FACADE_SPV(kSimpleEarly)
#include "gs_simple_early.frag.spv.inc"
};
#if __has_include("mrp_ao.vert.spv.inc")
#define RAC_GS_FACADE_HAS_AO 1
RAC_GS_FACADE_SPV(kMrpAo)
#include "mrp_ao.vert.spv.inc"
};
RAC_GS_FACADE_SPV(kMrpMxaoPyr)
#include "mrp_mxao_pyr.frag.spv.inc"
};
RAC_GS_FACADE_SPV(kMrpMxao)
#include "mrp_mxao.frag.spv.inc"
};
RAC_GS_FACADE_SPV(kMrpAoBlur)
#include "mrp_ao_blur.frag.spv.inc"
};
#endif
#undef RAC_GS_FACADE_SPV
}  // namespace spv

inline std::vector<rac::gpu::ShaderBlob> embedded_shaders() {
    using rac::gpu::ShaderStage;
    std::vector<rac::gpu::ShaderBlob> v;
    auto add = [&v](rac::gpu::ShaderId id, ShaderStage stage, const auto& words) {
        const std::uint16_t g = stage == ShaderStage::Compute ? 64 : 1;  // (mrp_tfrag.comp's group, for a Metal device's table)
        v.push_back({id, stage, words, sizeof(words), "main", {g, 1, 1}});
    };
    add(kVert, ShaderStage::Vertex, spv::kVert);
    add(kFrag, ShaderStage::Fragment, spv::kFrag);
    add(kEarly, ShaderStage::Fragment, spv::kEarly);
    add(kFetch, ShaderStage::Fragment, spv::kFetch);
    add(kDst, ShaderStage::Fragment, spv::kDst);
    add(kMrpGs, ShaderStage::Vertex, spv::kMrpGs);
    add(kMrpGsz, ShaderStage::Vertex, spv::kMrpGsz);
    add(kTie, ShaderStage::Vertex, spv::kTie);
    add(kMrpTie, ShaderStage::Vertex, spv::kMrpTie);
    add(kMrpTieInst, ShaderStage::Vertex, spv::kMrpTieInst);
    add(kTfragComp, ShaderStage::Compute, spv::kTfragComp);
    add(kSimple, ShaderStage::Fragment, spv::kSimple);
    add(kSimpleEarly, ShaderStage::Fragment, spv::kSimpleEarly);
#ifdef RAC_GS_FACADE_HAS_AO
    add(kMrpAo, ShaderStage::Vertex, spv::kMrpAo);
    add(kMrpMxaoPyr, ShaderStage::Fragment, spv::kMrpMxaoPyr);
    add(kMrpMxao, ShaderStage::Fragment, spv::kMrpMxao);
    add(kMrpAoBlur, ShaderStage::Fragment, spv::kMrpAoBlur);
#endif
    return v;
}
}  // namespace rac::gs_gpu::facade
