// tests/gpu_d3d12/headless.h: a Direct3D 12 device with no window, for the tests of what runs on rac::gpu::Device
// (tests/gpu_vk/headless.h with RAC_TEST_D3D12: the same names, so a test's text is the same on both).
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#undef near  // (windows.h's names, the tests' own)
#undef far
#undef DrawState

#include <rac/d3d12/gpu_d3d12_device.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace d3d12_test {
void register_d3d12_gpu_shaders();  // (tools/d3d12/spirv_table.py's: the test's own shaders)
}

#ifndef setenv  // (the C runtime of Windows has _putenv_s)
inline int setenv(const char* name, const char* value, int) { return _putenv_s(name, value); }
#endif

namespace gpu_test {

struct Headless {
    rac::d3d12::GpuContext c;
    std::mutex m;
    std::string name;
    // Adapter `want` (DXGI's order, the software one last); D3D12_DEBUG=1: with the debug layer, whose errors errors() counts.
    bool init(int want, std::string& error) {
        const char* dbg = std::getenv("D3D12_DEBUG");
        const bool debug = dbg != nullptr && *dbg == '1';
        if (debug) {
            ID3D12Debug* d = nullptr;
            if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(&d)))) return error = "no debug layer (Windows' optional feature \"Graphics Tools\")", false;
            d->EnableDebugLayer();
            d->Release();
        }
        IDXGIFactory4* factory = nullptr;
        if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) return error = "CreateDXGIFactory2 failed", false;
        IDXGIAdapter1* a = nullptr;
        const HRESULT found = factory->EnumAdapters1(static_cast<UINT>(want), &a);
        factory->Release();
        if (FAILED(found)) return error = "no adapter " + std::to_string(want), false;
        DXGI_ADAPTER_DESC1 ad{};
        a->GetDesc1(&ad);
        for (const wchar_t* w = ad.Description; *w != 0; ++w) name += *w < 128 ? static_cast<char>(*w) : '?';
        const HRESULT made = D3D12CreateDevice(a, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&c.device));
        a->Release();
        if (FAILED(made)) return error = name + ": no feature level 12_0", false;
        if (const char* miss = rac::d3d12::gpu_device_missing(c.device)) return error = name + ": no " + miss, false;
        const D3D12_COMMAND_QUEUE_DESC qd{};
        if (FAILED(c.device->CreateCommandQueue(&qd, IID_PPV_ARGS(&c.queue)))) return error = "CreateCommandQueue failed", false;
        c.queue_mutex = &m;
        if (debug) c.device->QueryInterface(IID_PPV_ARGS(&info_));
        d3d12_test::register_d3d12_gpu_shaders();
        return true;
    }
    // The debug layer's errors so far, printed.
    int errors() {
        if (info_ == nullptr) return 0;
        int bad = 0;
        for (UINT64 i = 0; i < info_->GetNumStoredMessages(); ++i) {
            SIZE_T len = 0;
            info_->GetMessage(i, nullptr, &len);
            std::vector<char> b(len);
            auto* msg = reinterpret_cast<D3D12_MESSAGE*>(b.data());
            if (FAILED(info_->GetMessage(i, msg, &len)) || msg->Severity > D3D12_MESSAGE_SEVERITY_ERROR) continue;
            std::printf("[d3d12] Validation Error: %s\n", msg->pDescription);
            ++bad;
        }
        info_->ClearStoredMessages();
        return bad;
    }
    ~Headless() {
        errors();
        if (info_) info_->Release();
        if (c.queue) c.queue->Release();
        if (c.device) c.device->Release();
    }

private:
    ID3D12InfoQueue* info_ = nullptr;
};

inline std::unique_ptr<rac::gpu::Device> make_device(Headless& h) { return rac::d3d12::create_gpu_device(h.c); }

}  // namespace gpu_test
