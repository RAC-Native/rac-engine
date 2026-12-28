// tests/gpu_d3d12/selftest.cpp: rac::gpu::Device on Direct3D 12 (rac/d3d12/gpu_d3d12_device.h), no window, on every adapter,
// after the Vulkan device's own checks (tests/gpu_vk/checks.h, dl_checks.h) with their own SPIR-V: the DXIL is found by it. Then its own
// (own_checks.h), every buffer's state watched all along (state_check.h).
// selftest <dir of test*.spv>
#include "headless.h"

#include "../gpu_vk/dl_checks.h"
#include "own_checks.h"

namespace {
using namespace rac::gpu;

int run_on(gpu_test::Headless& h, const ShaderBlob* blobs, std::uint32_t n) {
    std::printf("[gpu-selftest] on %s\n", h.name.c_str());
    int failed = 0;
    const VertexLayout layouts[] = {gpu_test::attr_layout(), gpu_test::inst_layout()};
    {
        const bool watched = gpu_test::watch_states(h.c.device);
        const ShaderTable t{blobs, n, layouts, 2};
        std::string error;
        auto dev = gpu_test::make_device(h);
        if (!dev || !dev->init(t, 2, error)) {
            std::printf("[gpu-selftest] the device: %s\n", error.c_str());
            return 1;
        }
        for (int i = 0; i < 2; ++i) {  // (twice: the slots' memory and the images' places used again)
            failed += gpu_test::run_checks(*dev);
            failed += gpu_test::run_dl_checks(*dev);
            failed += gpu_test::state_errors();
            failed += gpu_test::run_own_checks(*dev, h);
        }
        const gpu_test::StateCounts n = gpu_test::state_counts();
        std::printf("[gpu-selftest] buffers' states %s: %lld uses, %lld of unknown buffers, %d tables (%d met late)\n", watched ? "watched" : "NOT WATCHED here", n.checked,
                    n.unknown, n.tables, n.late);
    }
    failed += h.errors();
    std::printf("[gpu-selftest] %s: %s\n", h.name.c_str(), failed == 0 ? "passed" : "FAILED");
    return failed;
}
}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // (a program that ends by itself has said how far it came)
    const std::string dir = argc > 1 ? argv[1] : ".";
    struct {
        ShaderId id;
        ShaderStage stage;
        const char* file;
    } const kFiles[] = {{10, ShaderStage::Compute, "test.comp"},          {20, ShaderStage::Vertex, "test.vert"},
                        {21, ShaderStage::Vertex, "test_attr.vert"},      {30, ShaderStage::Fragment, "test.frag"},
                        {11, ShaderStage::Compute, "test_indirect.comp"}, {31, ShaderStage::Fragment, "test_dst.frag"},
                        {32, ShaderStage::Fragment, "test_dst_copy.frag"}};
    std::vector<std::vector<char>> code;
    std::vector<ShaderBlob> blobs;
    for (const auto& f : kFiles) code.push_back(gpu_test::load(dir + "/" + f.file + ".spv"));
    for (std::size_t i = 0; i < code.size(); ++i) blobs.push_back({kFiles[i].id, kFiles[i].stage, code[i].data(), code[i].size(), "main"});
    int ran = 0, failed = 0;
    for (int i = 0; i < 16; ++i) {
        gpu_test::Headless h;
        std::string error;
        if (h.init(i, error)) ++ran, failed += run_on(h, blobs.data(), static_cast<std::uint32_t>(blobs.size()));
        else if (h.name.empty()) {  // (no more adapters; at the first one, why there is none: the debug layer asked for and missing, say)
            if (i == 0) std::printf("[gpu-selftest] %s\n", error.c_str());
            break;
        }
        else std::printf("[gpu-selftest] passed over: %s\n", error.c_str());
    }
    if (ran == 0) std::printf("[gpu-selftest] no adapter ran it\n");
    return ran == 0 ? 2 : failed == 0 ? 0 : 1;
}
