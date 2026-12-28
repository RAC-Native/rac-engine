// What a game hands the Direct3D 12 layer before rac::vk::init (docs/d3d12.md): its shaders, and without GLFW its window's HWND.
// The shaders are made from the game's GLSL at build time by tools/d3d12/gen_shaders.py (glslc, SPIRV-Cross, then DXC), which also writes the function that calls
// set_shaders. A game's code goes on naming a shader by its SPIR-V (rac::vk::create_shader_module): `spirv` is that pointer, and
// the layer takes the DXIL beside it. No Windows header here: a game's host code may include it anywhere.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac::d3d12 {

enum Kind { kCbv, kSrv, kUav, kSampler };
enum ViewKind {
    kTex2D, kTex2DArray, kTexCube, kTexCubeArray, kTex3D, kRawBuffer, kAccel, kSamplerPlain, kSamplerCompare, kOther
};
// One of a shader's resources: its Vulkan set and binding, and the HLSL's register, space and count
struct ShaderRes {
    uint32_t set, binding;
    Kind kind;
    ViewKind view;
    uint32_t reg, space, count;
};
struct ShaderInfo {
    const char* name;
    const void* spirv;  // (the words the game gives to create_shader_module; nullptr: one of the layer's own, the blits)
    const unsigned char* dxil;
    size_t dxil_size;
    const char* stage;  // "vert", "frag", "comp"
    bool push, base_instance, flat;
    std::vector<ShaderRes> res;
};

// The game's table, before init (kept: the arrays are the program's own). Never called, or with an empty table (a build without
// DXC): init fails with InitFailure::kNoShaders, and the game starts Vulkan instead.
void set_shaders(std::vector<ShaderInfo> shaders);
bool have_shaders();

// The shaders the game cannot draw without, by name (before init): init makes a pipeline of each and fails when this machine's
// driver refuses one, so that the game starts Vulkan instead of drawing nothing. A few: each is compiled by the driver at the start
// (and kept in its cache for the game's own). None by default
void set_start_shaders(std::vector<const char*> names);
// (testing, after init) a pipeline of every compute shader, and of every vertex shader with each fragment shader of its family (kMrpw..., or
// any, when it has none) that it feeds: a line each on stdout, and how many were refused
int check_every_pipeline();

// The HWND of the game's window (the opaque handle given to rac::vk::init_window), for a game without GLFW (RAC_KNOB_VK_GLFW 0: SDL3's
// SDL_PROP_WINDOW_WIN32_HWND_POINTER); the window's size comes from the game's rac::vk::WindowSystem. With GLFW: not used.
void set_window_hwnd(void* (*hwnd)(void* window));

}  // namespace rac::d3d12
