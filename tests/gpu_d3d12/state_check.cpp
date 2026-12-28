// tests/gpu_d3d12/state_check.cpp: state_check.h. The interfaces' tables of functions are changed in place, so the device's own
// lists are watched as they are. A runtime may give each object its own table, or another one while a list is closed: a list's is
// looked at again whenever it is made, reset or closed, or calls from one not seen before. Only buffers: a list finds them in COMMON, where the first use needs no barrier.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define CINTERFACE  // (the tables by name)
#include <windows.h>
#include <d3d12.h>

#include "state_check.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <map>
#include <iterator>
#include <mutex>

namespace {
using gpu_test::StateCounts;
using List = ID3D12GraphicsCommandList;
using Va = D3D12_GPU_VIRTUAL_ADDRESS;
constexpr UINT kSrv = UINT{D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE} | UINT{D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
constexpr UINT kUav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kCopyTo = D3D12_RESOURCE_STATE_COPY_DEST, kCopyFrom = D3D12_RESOURCE_STATE_COPY_SOURCE;
constexpr UINT kConst = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
constexpr UINT kWrites = kUav | kCopyTo;

struct Buffer {
    UINT64 size;
    ID3D12Resource* r;
};
struct State {
    UINT now = D3D12_RESOURCE_STATE_COMMON;
    bool fixed = false;  // (by a barrier: no other reading comes for free)
};
struct Root {
    Va va;
    UINT state;
};
struct Watched {
    std::map<ID3D12Resource*, State> states;
    std::map<UINT, Root> roots[2];  // (compute's, graphics')
};

std::recursive_mutex g_m;
template <class V>
struct Tables {
    V ours{};                      // (null: not watched)
    std::map<const void*, V> was;  // (a table's address: its own functions)
    const V* first = nullptr;
};
Tables<ID3D12DeviceVtbl> g_device;
Tables<ID3D12GraphicsCommandListVtbl> g_list;
std::map<Va, Buffer> g_buffers;
std::map<List*, Watched> g_lists;
int g_errors = 0;
bool g_quiet = false;
StateCounts g_counts;

// Our functions into `table`, its own kept; where ours are already, in a table not seen before, it is a copy of one that was changed
template <class V>
const V& adopt(const V* table, Tables<V>& t) {
    constexpr std::size_t n = sizeof(V) / sizeof(void*);
    using Slots = std::array<void*, n>;
    const auto [it, fresh] = t.was.try_emplace(table, *table);
    Slots now, was, ours;
    std::memcpy(&now, table, sizeof now), std::memcpy(&was, &it->second, sizeof was), std::memcpy(&ours, &t.ours, sizeof ours);
    Slots first = was;
    if (t.first != nullptr) std::memcpy(&first, t.first, sizeof first);
    bool change = false;
    for (std::size_t i = 0; i < n; ++i) {
        if (ours[i] == nullptr) continue;
        if (now[i] != ours[i]) was[i] = now[i], now[i] = ours[i], change = true;
        else if (fresh) was[i] = first[i];
    }
    std::memcpy(&it->second, &was, sizeof was);
    if (t.first == nullptr) t.first = &it->second;
    if (fresh) ++g_counts.tables;
    DWORD old = 0;
    if (!change) return it->second;
    auto* to = const_cast<V*>(table);
    if (!VirtualProtect(to, sizeof *to, PAGE_READWRITE, &old)) {
        std::printf("[states] a table of functions cannot be changed (error %lu)\n", GetLastError());
        return it->second;
    }
    std::memcpy(to, &now, sizeof now);
    VirtualProtect(to, sizeof *to, old, &old);
    return it->second;
}
template <class V>
const V& own(const V* table, Tables<V>& t) {
    if (const auto it = t.was.find(table); it != t.was.end()) return it->second;
    ++g_counts.late;
    return adopt(table, t);
}

const ID3D12GraphicsCommandListVtbl& was(List* l) {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    return own(l->lpVtbl, g_list);
}
void wrong(const char* call, ID3D12Resource* r, UINT now, UINT need) {
    if (++g_errors <= 20 && !g_quiet) std::printf("[states] %s: buffer %p is in state 0x%x, needs 0x%x\n", call, static_cast<void*>(r), now, need);
}
bool is_buffer(ID3D12Resource* r) {
    for (const auto& [va, b] : g_buffers)
        if (b.r == r) return true;
    return false;
}
void need(List* l, ID3D12Resource* r, UINT s, const char* call) {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    if (!is_buffer(r)) return;
    ++g_counts.checked;
    State& u = g_lists[l].states[r];
    if (u.now == D3D12_RESOURCE_STATE_COMMON && !u.fixed) u.now = s;
    else if ((u.now & s) == s) return;
    else if (!u.fixed && (u.now & kWrites) == 0 && (s & kWrites) == 0) u.now |= s;
    else wrong(call, r, u.now, s);
}
void need_va(List* l, Va va, UINT s, const char* call) {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    auto it = g_buffers.upper_bound(va);
    if (it != g_buffers.begin() && va < std::prev(it)->first + std::prev(it)->second.size) return need(l, std::prev(it)->second.r, s, call);
    ++g_counts.unknown;  // (a buffer made some other way: not watched)
}
void root(List* l, int gfx, UINT i, Va va, UINT s) {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    g_lists[l].roots[gfx][i] = {va, s};
}
void check_roots(List* l, int gfx, const char* call) {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    for (const auto& [i, r] : g_lists[l].roots[gfx]) need_va(l, r.va, r.state, call);
}

HRESULT STDMETHODCALLTYPE committed(ID3D12Device* d, const D3D12_HEAP_PROPERTIES* hp, D3D12_HEAP_FLAGS f, const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES s,
                                    const D3D12_CLEAR_VALUE* c, REFIID id, void** out) {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    const HRESULT hr = own(d->lpVtbl, g_device).CreateCommittedResource(d, hp, f, desc, s, c, id, out);
    if (FAILED(hr) || out == nullptr || *out == nullptr) return hr;
    auto* r = static_cast<ID3D12Resource*>(*out);
    std::erase_if(g_buffers, [&](const auto& b) { return b.second.r == r; });  // (a freed one's place)
    if (desc->Dimension != D3D12_RESOURCE_DIMENSION_BUFFER) return hr;
    const Va va = r->lpVtbl->GetGPUVirtualAddress(r);
    std::erase_if(g_buffers, [&](const auto& b) { return b.first < va + desc->Width && va < b.first + b.second.size; });
    g_buffers[va] = {desc->Width, r};
    return hr;
}

HRESULT STDMETHODCALLTYPE make_list(ID3D12Device* d, UINT node, D3D12_COMMAND_LIST_TYPE t, ID3D12CommandAllocator* a, ID3D12PipelineState* p, REFIID id, void** out) {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    const HRESULT hr = own(d->lpVtbl, g_device).CreateCommandList(d, node, t, a, p, id, out);
    if (FAILED(hr) || out == nullptr || *out == nullptr || !IsEqualGUID(id, IID_ID3D12GraphicsCommandList)) return hr;
    auto* l = static_cast<List*>(*out);
    g_lists[l] = {};
    adopt(l->lpVtbl, g_list);
    return hr;
}

HRESULT STDMETHODCALLTYPE close(List* l) {
    const HRESULT hr = was(l).Close(l);
    std::lock_guard<std::recursive_mutex> lock(g_m);
    adopt(l->lpVtbl, g_list);
    return hr;
}
HRESULT STDMETHODCALLTYPE reset(List* l, ID3D12CommandAllocator* a, ID3D12PipelineState* p) {
    const HRESULT hr = was(l).Reset(l, a, p);
    std::lock_guard<std::recursive_mutex> lock(g_m);
    g_lists[l] = {};
    adopt(l->lpVtbl, g_list);
    return hr;
}
void STDMETHODCALLTYPE barrier(List* l, UINT n, const D3D12_RESOURCE_BARRIER* b) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_m);
        for (UINT i = 0; i < n; ++i) {
            if (b[i].Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !is_buffer(b[i].Transition.pResource)) continue;
            State& u = g_lists[l].states[b[i].Transition.pResource];
            if (u.now != static_cast<UINT>(b[i].Transition.StateBefore)) wrong("ResourceBarrier's before", b[i].Transition.pResource, u.now, b[i].Transition.StateBefore);
            u = {static_cast<UINT>(b[i].Transition.StateAfter), true};
        }
    }
    was(l).ResourceBarrier(l, n, b);
}
void STDMETHODCALLTYPE copy_buffer(List* l, ID3D12Resource* d, UINT64 to, ID3D12Resource* s, UINT64 from, UINT64 n) {
    need(l, d, kCopyTo, "CopyBufferRegion to");
    need(l, s, kCopyFrom, "CopyBufferRegion from");
    was(l).CopyBufferRegion(l, d, to, s, from, n);
}
void STDMETHODCALLTYPE copy_texture(List* l, const D3D12_TEXTURE_COPY_LOCATION* d, UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION* s, const D3D12_BOX* b) {
    need(l, d->pResource, kCopyTo, "CopyTextureRegion to");
    need(l, s->pResource, kCopyFrom, "CopyTextureRegion from");
    was(l).CopyTextureRegion(l, d, x, y, z, s, b);
}
void STDMETHODCALLTYPE resolve(List* l, ID3D12QueryHeap* h, D3D12_QUERY_TYPE t, UINT first, UINT n, ID3D12Resource* d, UINT64 off) {
    need(l, d, kCopyTo, "ResolveQueryData");
    was(l).ResolveQueryData(l, h, t, first, n, d, off);
}
void STDMETHODCALLTYPE vertices(List* l, UINT first, UINT n, const D3D12_VERTEX_BUFFER_VIEW* v) {
    for (UINT i = 0; v != nullptr && i < n; ++i) need_va(l, v[i].BufferLocation, kConst, "IASetVertexBuffers");
    was(l).IASetVertexBuffers(l, first, n, v);
}
void STDMETHODCALLTYPE indices(List* l, const D3D12_INDEX_BUFFER_VIEW* v) {
    if (v != nullptr) need_va(l, v->BufferLocation, D3D12_RESOURCE_STATE_INDEX_BUFFER, "IASetIndexBuffer");
    was(l).IASetIndexBuffer(l, v);
}
void STDMETHODCALLTYPE gfx_signature(List* l, ID3D12RootSignature* s) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_m);
        g_lists[l].roots[1].clear();
    }
    was(l).SetGraphicsRootSignature(l, s);
}
void STDMETHODCALLTYPE cs_signature(List* l, ID3D12RootSignature* s) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_m);
        g_lists[l].roots[0].clear();
    }
    was(l).SetComputeRootSignature(l, s);
}
void STDMETHODCALLTYPE gfx_srv(List* l, UINT i, Va va) { root(l, 1, i, va, kSrv), was(l).SetGraphicsRootShaderResourceView(l, i, va); }
void STDMETHODCALLTYPE gfx_uav(List* l, UINT i, Va va) { root(l, 1, i, va, kUav), was(l).SetGraphicsRootUnorderedAccessView(l, i, va); }
void STDMETHODCALLTYPE gfx_cbv(List* l, UINT i, Va va) { root(l, 1, i, va, kConst), was(l).SetGraphicsRootConstantBufferView(l, i, va); }
void STDMETHODCALLTYPE cs_srv(List* l, UINT i, Va va) { root(l, 0, i, va, kSrv), was(l).SetComputeRootShaderResourceView(l, i, va); }
void STDMETHODCALLTYPE cs_uav(List* l, UINT i, Va va) { root(l, 0, i, va, kUav), was(l).SetComputeRootUnorderedAccessView(l, i, va); }
void STDMETHODCALLTYPE cs_cbv(List* l, UINT i, Va va) { root(l, 0, i, va, kConst), was(l).SetComputeRootConstantBufferView(l, i, va); }
void STDMETHODCALLTYPE dispatch(List* l, UINT x, UINT y, UINT z) { check_roots(l, 0, "Dispatch"), was(l).Dispatch(l, x, y, z); }
void STDMETHODCALLTYPE draw(List* l, UINT v, UINT n, UINT fv, UINT fi) { check_roots(l, 1, "DrawInstanced"), was(l).DrawInstanced(l, v, n, fv, fi); }
void STDMETHODCALLTYPE draw_indexed(List* l, UINT c, UINT n, UINT first, INT base, UINT fi) {
    check_roots(l, 1, "DrawIndexedInstanced");
    was(l).DrawIndexedInstanced(l, c, n, first, base, fi);
}
void STDMETHODCALLTYPE indirect(List* l, ID3D12CommandSignature* s, UINT n, ID3D12Resource* args, UINT64 off, ID3D12Resource* count, UINT64 count_off) {
    check_roots(l, 1, "ExecuteIndirect");
    need(l, args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, "ExecuteIndirect's commands");
    was(l).ExecuteIndirect(l, s, n, args, off, count, count_off);
}

// A wrong state in a list that is never run: seen, or nothing here can be told of the states
bool sees(ID3D12Device* d) {
    ID3D12CommandAllocator* a = nullptr;
    List* l = nullptr;
    ID3D12Resource* b[2] = {};
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = 65536, rd.Height = 1, rd.DepthOrArraySize = 1, rd.MipLevels = 1, rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    bool made = SUCCEEDED(d->lpVtbl->CreateCommandAllocator(d, D3D12_COMMAND_LIST_TYPE_DIRECT, IID_ID3D12CommandAllocator, reinterpret_cast<void**>(&a))) &&
                SUCCEEDED(d->lpVtbl->CreateCommandList(d, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, a, nullptr, IID_ID3D12GraphicsCommandList, reinterpret_cast<void**>(&l)));
    for (ID3D12Resource*& r : b)
        made = made && SUCCEEDED(d->lpVtbl->CreateCommittedResource(d, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_ID3D12Resource,
                                                                     reinterpret_cast<void**>(&r)));
    int seen = 0;
    g_quiet = true;
    for (int i = 0; made && i < 2; ++i) {  // (as made, then closed and reset)
        const int before = g_errors;
        l->lpVtbl->CopyBufferRegion(l, b[0], 0, b[1], 0, 256);
        l->lpVtbl->CopyBufferRegion(l, b[1], 0, b[0], 0, 256);  // (both the other way with no barrier)
        seen += g_errors == before + 2;
        l->lpVtbl->Close(l);
        if (i == 0) l->lpVtbl->Reset(l, a, nullptr);
    }
    g_quiet = false;
    g_errors = 0;
    for (ID3D12Resource* r : b)
        if (r != nullptr) r->lpVtbl->Release(r);
    if (l != nullptr) l->lpVtbl->Release(l);
    if (a != nullptr) a->lpVtbl->Release(a);
    return seen == 2;
}
}  // namespace

namespace gpu_test {
bool watch_states(ID3D12Device* d) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_m);
        g_device.ours.CreateCommittedResource = committed, g_device.ours.CreateCommandList = make_list;
        ID3D12GraphicsCommandListVtbl& t = g_list.ours;
        t.Close = close, t.Reset = reset, t.ResourceBarrier = barrier;
        t.CopyBufferRegion = copy_buffer, t.CopyTextureRegion = copy_texture, t.ResolveQueryData = resolve;
        t.IASetVertexBuffers = vertices, t.IASetIndexBuffer = indices;
        t.SetGraphicsRootSignature = gfx_signature, t.SetComputeRootSignature = cs_signature;
        t.SetGraphicsRootShaderResourceView = gfx_srv, t.SetGraphicsRootUnorderedAccessView = gfx_uav, t.SetGraphicsRootConstantBufferView = gfx_cbv;
        t.SetComputeRootShaderResourceView = cs_srv, t.SetComputeRootUnorderedAccessView = cs_uav, t.SetComputeRootConstantBufferView = cs_cbv;
        t.Dispatch = dispatch, t.DrawInstanced = draw, t.DrawIndexedInstanced = draw_indexed, t.ExecuteIndirect = indirect;
        adopt(d->lpVtbl, g_device);
    }
    const bool ok = sees(d);
    g_counts.checked = 0;
    return ok;
}
int state_errors() {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    const int n = g_errors;
    g_errors = 0;
    return n;
}
StateCounts state_counts() {
    std::lock_guard<std::recursive_mutex> lock(g_m);
    return g_counts;
}
}  // namespace gpu_test
