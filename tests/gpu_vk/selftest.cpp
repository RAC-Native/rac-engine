// tests/gpu_vk/selftest.cpp: rac::vk's rac::gpu::Device (rac/vk/gpu_vk_device.h) on a headless Vulkan 1.3 device, after
// its checks (checks.h).
// selftest <dir of test.{comp,vert,frag}.spv> [<GPU index>]; run.sh builds and runs it on every GPU.
#include <rac/vk/gpu_vk_device.h>

#include "dl_checks.h"
#include "headless.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace rac::gpu;

namespace {
using namespace gpu_test;
}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : ".";
    Headless vk;
    std::string error;
    if (!vk.init(argc > 2 ? std::atoi(argv[2]) : 0, error)) {
        std::printf("[gpu-selftest] no Vulkan device: %s\n", error.c_str());
        return 2;
    }
    std::printf("[gpu-selftest] on %s (local read %d, provoking vertex %d)\n", vk.name.c_str(), vk.c.local_read, vk.c.provoking_vertex);
    const std::vector<char> comp = load(dir + "/test.comp.spv"), vert = load(dir + "/test.vert.spv"), frag = load(dir + "/test.frag.spv"),
                            attr = load(dir + "/test_attr.vert.spv"), ind = load(dir + "/test_indirect.comp.spv"),
                            dst = load(dir + "/test_dst.frag.spv"), dcopy = load(dir + "/test_dst_copy.frag.spv");
    const ShaderBlob blobs[] = {{10, ShaderStage::Compute, comp.data(), comp.size(), "main"},
                                {20, ShaderStage::Vertex, vert.data(), vert.size(), "main"},
                                {21, ShaderStage::Vertex, attr.data(), attr.size(), "main"},
                                {30, ShaderStage::Fragment, frag.data(), frag.size(), "main"},
                                {11, ShaderStage::Compute, ind.data(), ind.size(), "main"},
                                {31, ShaderStage::Fragment, dst.data(), dst.size(), "main"},
                                {32, ShaderStage::Fragment, dcopy.data(), dcopy.size(), "main"}};
    const VertexLayout layouts[] = {gpu_test::attr_layout(), gpu_test::inst_layout()};
    int failed = 0;
    for (int run = 0; run < 2; ++run) {  // (the second with the first's pipeline cache)
        ShaderTable t{blobs, 7, layouts, 2};
        const std::vector<std::uint8_t> cache = gpu_test::g_cache;
        if (run == 1) {
            std::printf("[gpu-selftest] again, with the pipeline cache's %zu bytes\n", cache.size());
            t.pipeline_cache = cache.data(), t.pipeline_cache_size = cache.size();
        }
        auto dev = rac::vk::create_gpu_device(vk.c);
        if (!dev || !dev->init(t, 2, error)) {
            std::printf("[gpu-selftest] the device: %s\n", error.c_str());
            return 1;
        }
        failed += gpu_test::run_checks(*dev);
        failed += gpu_test::run_dl_checks(*dev);  // (Deadlocked's renderer on the facade: dl_checks.h)
    }
    gpu_test::g_failed = failed;
    std::printf("[gpu-selftest] %s: %s\n", vk.name.c_str(), gpu_test::g_failed == 0 ? "passed" : "FAILED");
    return gpu_test::g_failed == 0 ? 0 : 1;
}
