// tests/gpu_d3d12/own_checks.h: what only the Direct3D 12 device can get wrong (states kept by hand, rows a copy leaves apart, its
// fence), beside the checks shared with Vulkan's. state_check.h sees the states.
#pragma once

#include "headless.h"
#include "state_check.h"

#include "../gpu_vk/checks.h"

#include <atomic>
#include <chrono>
#include <thread>

namespace gpu_test {

// A command list of the caller's own (Device::begin_external), beside its queue's
struct OwnList {
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Fence* fence = nullptr;
    explicit OwnList(Headless& h) : h_(h) {
        ok = SUCCEEDED(h.c.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) &&
             SUCCEEDED(h.c.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_PPV_ARGS(&list))) && SUCCEEDED(list->Close()) &&
             SUCCEEDED(h.c.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    }
    void begin() { alloc->Reset(), list->Reset(alloc, nullptr); }
    void run() {
        list->Close();
        ID3D12CommandList* l = list;
        std::lock_guard<std::mutex> lock(h_.m);
        h_.c.queue->ExecuteCommandLists(1, &l);
        h_.c.queue->Signal(fence, ++value_);
        fence->SetEventOnCompletion(value_, nullptr);
    }
    ~OwnList() {
        if (fence) fence->Release();
        if (list) list->Release();
        if (alloc) alloc->Release();
    }
    bool ok = false;

private:
    Headless& h_;
    UINT64 value_ = 0;
};

inline bool all_are(const Buffer* b, std::uint64_t off, std::uint32_t n, std::uint32_t want) {
    for (std::uint32_t i = 0; i < n; ++i) {
        std::uint32_t v;
        std::memcpy(&v, b->ptr + off + i * 4u, 4);
        if (v != want) return false;
    }
    return true;
}

inline int run_own_checks(Device& d, Headless& h) {
    g_failed = 0;
    constexpr std::uint32_t W = 64, kRed = 0xff0000ffu, kGreen = 0xff00ff00u;
    constexpr Rect part{3, 5, 5, 7};  // (rows Direct3D 12 cannot copy into the caller's buffer as they are)
    const float black[4] = {0, 0, 0, 1}, red[4] = {1, 0, 0, 1};
    const Vertex v[] = {{{-1, -1, 0.5f, 1}, {0, 1, 0, 1}, {}}, {{3, -1, 0.5f, 1}, {0, 1, 0, 1}, {}}, {{-1, 3, 0.5f, 1}, {0, 1, 0, 1}, {}}};
    Buffer* verts = d.make_buffer(BufferKind::Storage, sizeof v);
    std::memcpy(verts->ptr, v, sizeof v);
    Image* t = d.make_image(ImageKind::Target, W, W, 1, 1);
    Image* depth = d.make_image(ImageKind::Depth, W, W, 1, 1);
    PipeKey k;
    k.vs = 20, k.fs = 30;
    state_errors();

    {  // an inline id found again after a reading back that went through the same memory of the slot
        Buffer* rb = d.make_buffer(BufferKind::Readback, W * W * 4);
        const float green[4] = {0, 1, 0, 1};
        d.begin_slot(0);
        for (int i = 0; i < 2; ++i) {
            d.begin_rendering(t, nullptr, black, nullptr);
            Bindings b;
            b.buffers[0] = verts;
            b.inline_data = green, b.inline_size = sizeof green, b.inline_id = 3;
            set_push(b, FragPush{2, 0, 0});
            check(d.draw(k, b, 0, 3), "own 1. a draw (inline id 3)");
            d.end_rendering();
            d.read_rect(t, part, rb, 4);
        }
        d.submit_slot(0);
        d.wait_slot(0);
        check(all_are(rb, 4, part.w * part.h, kGreen), "own 1. its rectangle");
        check(state_errors() == 0, "own 1. its buffers' states");
        d.destroy(rb);
    }
    {  // read back, waited for with wait_idle alone, and the buffer gone before its slot comes round
        Buffer* rb = d.make_buffer(BufferKind::Readback, 256);
        Buffer* rbd = d.make_buffer(BufferKind::Readback, 256);
        std::memset(rb->ptr, 0, 256), std::memset(rbd->ptr, 0, 256);
        const float quarter = 0.25f;
        std::uint32_t bits;
        std::memcpy(&bits, &quarter, 4);
        d.begin_slot(1);
        d.clear_image(t, red);
        d.clear_depth(depth, quarter);
        d.read_rect(t, part, rb, 4);
        d.read_rect(depth, part, rbd, 4);
        d.submit_slot(1);
        d.wait_idle();
        check(all_are(rb, 4, part.w * part.h, kRed) && all_are(rb, 0, 1, 0) && all_are(rb, 4 + part.w * part.h * 4, 1, 0), "own 2. a rectangle after wait_idle");
        check(all_are(rbd, 4, part.w * part.h, bits), "own 2. a depth's rectangle after wait_idle");
        d.destroy(rb), d.destroy(rbd);
        d.wait_slot(1);
        check(state_errors() == 0, "own 2. its buffers' states");
    }
    if (OwnList own(h); own.ok) {  // in the caller's list, in two parts with a slot between them: draws a dispatch wrote, read back
        Buffer* rb = d.make_buffer(BufferKind::Readback, 256);
        Buffer* cmds = d.make_buffer(BufferKind::Indirect, 256);
        std::memset(rb->ptr, 0, 256), std::memset(cmds->ptr, 0, 256);
        own.begin();
        d.begin_external(own.list, 1, true);
        {
            Bindings b;
            b.buffers[0] = cmds;
            struct {
                std::uint32_t first, n;
            } p{0, 1};
            set_push(b, p);
            d.dispatch(11, b, 1, 1, 1);
            d.barrier_compute_to_draw();
        }
        d.end_external();
        d.begin_slot(0);
        d.upload_rect(t, {0, 0, W, 1}, cmds, 0);
        d.submit_slot(0);
        d.begin_external(own.list, 1, false);
        d.begin_rendering(t, nullptr, black, nullptr);
        Bindings b;
        b.buffers[0] = verts;
        set_push(b, FragPush{0, 0, 0});
        check(d.draw_indirect(k, b, cmds, 0, 1), "own 3. a draw in the caller's list");
        d.end_rendering();
        d.read_rect(t, part, rb, 4);
        d.end_external();
        own.run();
        check(all_are(rb, 4, part.w * part.h, kGreen), "own 3. its rectangle, waited for by the caller");
        check(state_errors() == 0, "own 3. its buffers' states");
        d.wait_slot(0);
        d.destroy(rb), d.destroy(cmds);
    } else {
        check(false, "own 3. a list of the caller's");
    }
    {  // two threads waiting, one for its slots, one for everything
        Buffer* rb = d.make_buffer(BufferKind::Readback, 256);
        std::atomic<bool> done{false};
        std::atomic<int> left{2}, bad{0}, early{0};
        std::atomic<std::uint64_t> idles{0}, frames{0}, longest{0};  // (the rounds of each; the longest wait for the queue, in us)
        std::atomic<const char*> at_idle{"start"}, at_slot{"start"};
        ID3D12Fence* mark = nullptr;
        if (FAILED(h.c.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mark)))) return check(false, "own 4. a fence"), g_failed;
        std::thread idle([&] {
            for (UINT64 i = 1; !done; ++i) {  // (all that was on the queue before it: its own mark too)
                at_idle = "its mark";
                {
                    std::lock_guard<std::mutex> lock(h.m);
                    h.c.queue->Signal(mark, i);
                }
                at_idle = "wait_idle";
                d.wait_idle();
                idles = i;
                if (mark->GetCompletedValue() < i) ++early;
            }
            --left;
        });
        std::thread slots([&] {
            for (std::uint32_t i = 0; i < 1000; ++i) {
                const std::uint32_t c = i % 256;
                const float rgba[4] = {static_cast<float>(c) / 255.0f, 0, 0, 1};
                at_slot = "begin_slot";
                d.begin_slot(static_cast<int>(i % 2));
                d.clear_image(t, rgba);
                d.read_rect(t, part, rb, 4);
                at_slot = "submit_slot";
                const std::uint64_t us = d.submit_slot(static_cast<int>(i % 2));
                if (us > longest) longest = us;
                at_slot = "wait_slot";
                d.wait_slot(static_cast<int>(i % 2));
                frames = i + 1;
                if (!all_are(rb, 4, part.w * part.h, 0xff000000u | c)) ++bad;
            }
            done = true;
            --left;
        });
        // (either stopped for 20 s: waiting for what never comes, or never let in; slow is not wrong, until 5 minutes)
        const auto t0 = std::chrono::steady_clock::now();
        const auto secs = [](auto from) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); };
        auto moved_i = t0, moved_f = t0;
        std::uint64_t was_i = 0, was_f = 0;
        const auto say = [&](const char* how) {
            std::printf("[gpu-selftest] own 4. two threads waiting: %s after %.1f s: %llu wait_idles (last %.1f s ago, in %s), %llu of 1000 slots (last %.1f s ago, in %s), "
                        "the queue waited for up to %llu us, the test's fence at %llu\n",
                        how, secs(t0), static_cast<unsigned long long>(idles), secs(moved_i), at_idle.load(), static_cast<unsigned long long>(frames), secs(moved_f), at_slot.load(),
                        static_cast<unsigned long long>(longest), static_cast<unsigned long long>(mark->GetCompletedValue()));
        };
        while (left != 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (idles != was_i) was_i = idles, moved_i = std::chrono::steady_clock::now();
            if (frames != was_f) was_f = frames, moved_f = std::chrono::steady_clock::now();
            if (left == 0 || (secs(moved_i) < 20 && secs(moved_f) < 20 && secs(t0) < 300)) continue;
            say("FAILED");
            std::_Exit(1);  // (nothing can be put away while they wait)
        }
        say("done");
        idle.join(), slots.join();
        mark->Release();
        check(bad == 0 && early == 0, "own 4. two threads waiting");
        d.destroy(rb);
    }
    d.wait_idle();
    d.destroy(verts), d.destroy(t), d.destroy(depth);
    return g_failed;
}

}  // namespace gpu_test
