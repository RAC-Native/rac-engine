// tests/gpu_metal/selftest.mm: rac::mtl's rac::gpu::Device (rac/mtl/gpu_metal_device.h) on the system's Metal device, with
// tests/gpu_vk/checks.h's checks. selftest <test.metal>; exit 0 passed, 1 failed, 2 no Metal device (CI without a GPU).
#include <rac/mtl/gpu_metal_device.h>

#include "../gpu_vk/dl_checks.h"

#import <Metal/Metal.h>

int main(int argc, char** argv) {
    @autoreleasepool {
        id<MTLDevice> d = MTLCreateSystemDefaultDevice();
        if (d == nil) {
            std::printf("[gpu-selftest] no Metal device\n");
            return 2;
        }
        std::printf("[gpu-selftest] on %s\n", d.name.UTF8String);
        const std::vector<char> msl = gpu_test::load(argc > 1 ? argv[1] : "test.metal");
        using namespace rac::gpu;
        ShaderBlob blobs[7] = {{10, ShaderStage::Compute, msl.data(), msl.size(), "test_comp"},
                               {20, ShaderStage::Vertex, msl.data(), msl.size(), "test_vert"},
                               {21, ShaderStage::Vertex, msl.data(), msl.size(), "test_vert_attr"},
                               {30, ShaderStage::Fragment, msl.data(), msl.size(), "test_frag"},
                               {11, ShaderStage::Compute, msl.data(), msl.size(), "test_indirect"},
                               {31, ShaderStage::Fragment, msl.data(), msl.size(), "test_dst"},
                               {32, ShaderStage::Fragment, msl.data(), msl.size(), "test_dst_copy"}};
        blobs[0].group[0] = 64;
        blobs[4].group[0] = 64;
        const VertexLayout layouts[] = {gpu_test::attr_layout(), gpu_test::inst_layout()};
        id<MTLCommandQueue> q = [d newCommandQueue];
        std::string error;
        int failed = 0;
        for (int run = 0; run < 2; ++run) {  // (as tests/gpu_vk: twice, the second with the first's pipeline cache, empty here)
            const std::vector<std::uint8_t> cache = gpu_test::g_cache;
            ShaderTable t{blobs, 7, layouts, 2, cache.data(), cache.size()};
            auto dev = rac::mtl::create_gpu_device((__bridge void*)d, (__bridge void*)q);
            if (!dev || !dev->init(t, 2, error)) {
                std::printf("[gpu-selftest] the device: %s\n", error.c_str());
                return 1;
            }
            failed += gpu_test::run_checks(*dev);
            failed += gpu_test::run_dl_checks(*dev);  // (Deadlocked's renderer on the facade)
        }
        std::printf("[gpu-selftest] %s: %s\n", d.name.UTF8String, failed == 0 ? "passed" : "FAILED");
        return failed == 0 ? 0 : 1;
    }
}
