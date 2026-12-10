// tests/gpu_metal/selftest.mm: rac::mtl's rac::gpu::Device (rac/mtl/gpu_metal_device.h) on the system's Metal device, with
// tests/gpu_vk/checks.h's checks. selftest <test.metal>; exit 0 passed, 1 failed, 2 no Metal device (CI without a GPU).
#include <rac/mtl/gpu_metal_device.h>

#include "../gpu_vk/checks.h"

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
        ShaderBlob blobs[3] = {{10, ShaderStage::Compute, msl.data(), msl.size(), "test_comp"},
                               {20, ShaderStage::Vertex, msl.data(), msl.size(), "test_vert"},
                               {30, ShaderStage::Fragment, msl.data(), msl.size(), "test_frag"}};
        blobs[0].group[0] = 64;
        id<MTLCommandQueue> q = [d newCommandQueue];
        std::string error;
        int failed = 1;
        {
            auto dev = rac::mtl::create_gpu_device((__bridge void*)d, (__bridge void*)q);
            if (!dev || !dev->init({blobs, 3}, 2, error)) {
                std::printf("[gpu-selftest] the device: %s\n", error.c_str());
                return 1;
            }
            failed = gpu_test::run_checks(*dev);
        }
        std::printf("[gpu-selftest] %s: %s\n", d.name.UTF8String, failed == 0 ? "passed" : "FAILED");
        return failed == 0 ? 0 : 1;
    }
}
