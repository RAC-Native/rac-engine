#pragma once
#include "memory.h"
#include <dxgi1_4.h>

namespace rac::packs {
inline void use_dx_memory(ID3D12Device* device) {
    set_query(device, [](void* handle) {
        auto dev = static_cast<ID3D12Device*>(handle);
        Memory result;
        IDXGIFactory4* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return result;
        IDXGIAdapter3* adapter = nullptr;
        if (SUCCEEDED(factory->EnumAdapterByLuid(dev->GetAdapterLuid(), IID_PPV_ARGS(&adapter)))) {
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            D3D12_FEATURE_DATA_ARCHITECTURE arch{};
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
                result.shared = FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE, &arch, sizeof(arch))) || arch.UMA;
                result.total = info.Budget;
                result.free = info.Budget > info.CurrentUsage ? info.Budget - info.CurrentUsage : 0;
            }
            adapter->Release();
        }
        factory->Release();
        return result;
    });
}
} // namespace rac::packs
