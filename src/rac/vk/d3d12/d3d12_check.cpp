// The table's shaders made into pipelines on this machine's device (docs/d3d12.md, section 4): a real driver refuses what Wine's
// takes, so each result has the driver's own code. Two callers: init, for the few shaders a game cannot do without
// (set_start_shaders), and a program with no game (tests/d3d12 here, a target of the game), for all of them.
#include "d3d12_internal.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rac::d3d12 {

namespace {

std::vector<const char*>& start_shaders() {
    static std::vector<const char*> v;
    return v;
}

// An element of a shader's signature, from its DXIL container's part ISG1 (inputs) or OSG1 (outputs)
struct Element {
    std::string semantic;
    uint32_t index = 0, system = 0, type = 0, reg = 0;  // (D3D_NAME; D3D_REGISTER_COMPONENT_TYPE: 1 uint, 2 int, 3 float)
    uint8_t mask = 0;
};

uint32_t u32(const unsigned char* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

std::vector<Element> signature(const ShaderInfo& s, const char* part) {
    constexpr uint32_t kElement = 32;  // (stream, name's offset, index, system value, type, register, masks, minimum precision)
    std::vector<Element> out;
    if (s.dxil_size < 32) return out;
    const uint32_t parts = u32(s.dxil + 28);
    for (uint32_t i = 0; i < parts; ++i) {
        const unsigned char* p = s.dxil + u32(s.dxil + 32 + 4 * i);
        if (std::memcmp(p, part, 4) != 0) continue;
        const unsigned char* body = p + 8;
        const uint32_t n = u32(body);
        for (uint32_t k = 0; k < n; ++k) {
            const unsigned char* e = body + 8 + k * kElement;
            out.push_back({reinterpret_cast<const char*>(body + u32(e + 4)), u32(e + 8), u32(e + 12), u32(e + 16), u32(e + 20), e[24]});
        }
    }
    return out;
}

// The inputs of `fs` are all outputs of `vs`, in the same registers as Direct3D 12 wants them (but the ones the rasteriser makes)
bool feeds(const ShaderInfo& vs, const ShaderInfo& fs) {
    const std::vector<Element> outs = signature(vs, "OSG1");
    for (const Element& in : signature(fs, "ISG1")) {
        if (in.system != 0 && in.semantic != "SV_Position") continue;
        bool found = false;
        for (const Element& o : outs) found = found || (o.semantic == in.semantic && o.index == in.index && o.reg == in.reg && o.type == in.type);
        if (!found) return false;
    }
    return true;
}

// The table names a renderer's shaders alike (kMrpwMobyVs, kMrpwFs): "Mrpw"
std::string family(const char* name) {
    std::string s = name[0] == 'k' ? name + 1 : name;
    for (size_t i = 1; i < s.size(); ++i)
        if (s[i] >= 'A' && s[i] <= 'Z') return s.substr(0, i);
    return s;
}

bool is(const ShaderInfo& s, const char* stage) { return s.spirv != nullptr && std::strcmp(s.stage, stage) == 0; }

// A pipeline as the games make theirs: into RGBA8 with a 32-bit depth, the vertex attributes those the shader reads
HRESULT make(const ShaderInfo* vs, const ShaderInfo* fs) {
    Pipe p;
    p.vs = vs, p.fs = fs;
    p.rs = root_sig_for(vs, fs);
    if (p.rs->rs == nullptr) return E_FAIL;  // (said by root_sig_for)
    uint32_t offset = 0;
    for (const Element& e : signature(*vs, "ISG1")) {
        if (e.system != 0) continue;
        const uint32_t n = (e.mask & 8) != 0 ? 4 : (e.mask & 4) != 0 ? 3 : (e.mask & 2) != 0 ? 2 : 1;
        static constexpr VkFormat kFormats[3][4] = {
            {VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT, VK_FORMAT_R32G32B32A32_UINT},
            {VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT, VK_FORMAT_R32G32B32A32_SINT},
            {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT}};
        p.desc.vertex_attribs.push_back({e.index, 0, kFormats[e.type == 1 ? 0 : e.type == 2 ? 1 : 2][n - 1], offset});
        offset += 4 * n;
    }
    p.desc.vertex_bindings.push_back({0, offset, VK_VERTEX_INPUT_RATE_VERTEX});
    HRESULT hr = S_OK;
    ID3D12PipelineState* pso = make_pso(p, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_D32_FLOAT, &hr);
    if (pso != nullptr) pso->Release();
    return hr;
}

HRESULT make(const ShaderInfo* cs) {
    RootSig* rs = root_sig_for(cs, nullptr);
    if (rs->rs == nullptr) return E_FAIL;
    HRESULT hr = S_OK;
    ID3D12PipelineState* pso = make_compute_pso(*cs, *rs, &hr);
    if (pso != nullptr) pso->Release();
    return hr;
}

}  // namespace

void set_start_shaders(std::vector<const char*> names) { start_shaders() = std::move(names); }

bool start_shaders_work(std::string& why) {
    for (const char* name : start_shaders()) {
        const ShaderInfo* s = shader_by_name(name);
        if (s == nullptr) {
            std::fprintf(stderr, "[d3d12] set_start_shaders: no shader called %s\n", name);
            continue;
        }
        HRESULT hr = S_OK;
        if (is(*s, "comp")) {
            hr = make(s);
        } else if (is(*s, "vert")) {
            for (const ShaderInfo& f : shaders())
                if (is(f, "frag") && family(f.name) == family(name) && feeds(*s, f)) {
                    hr = make(s, &f);
                    break;
                }
        }
        if (FAILED(hr)) {
            why = std::string("cannot make the pipeline of ") + name + " (" + hr_text(hr) + ")";
            return false;
        }
    }
    return true;
}

int check_every_pipeline() {
    int made = 0, failed = 0;
    const auto said = [&](const std::string& what, HRESULT hr) {
        ++(SUCCEEDED(hr) ? made : failed);
        std::printf("%s %s%s%s\n", SUCCEEDED(hr) ? "ok  " : "FAIL", what.c_str(), SUCCEEDED(hr) ? "" : ": ", SUCCEEDED(hr) ? "" : hr_text(hr).c_str());
    };
    for (const ShaderInfo& s : shaders()) {
        if (is(s, "comp")) said(s.name, make(&s));
        if (!is(s, "vert")) continue;
        std::vector<const ShaderInfo*> own, others;
        for (const ShaderInfo& f : shaders())
            if (is(f, "frag") && feeds(s, f)) (family(f.name) == family(s.name) ? own : others).push_back(&f);
        if (own.empty() && others.empty()) std::printf("     %s: no fragment shader reads what it writes\n", s.name);
        for (const ShaderInfo* f : own.empty() ? others : own) said(std::string(s.name) + " / " + f->name, make(&s, f));
    }
    std::printf("[d3d12] %d pipelines made, %d failed\n", made, failed);
    return failed + (made == 0 ? 1 : 0);
}

}  // namespace rac::d3d12
