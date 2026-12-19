// rac/vk/vk_backend.h - which API draws what the games record through rac::vk: Vulkan, or Direct3D 12 on Windows in a game built with
// RAC_KNOB_VK_D3D12 1 (docs/d3d12.md). Vulkan unless select_backend says otherwise; in a game without the knob (and on every other
// system) it is the only one, and these three are here all the same, so a game's code needs no #if.
#pragma once

namespace rac::vk {

enum class Backend { kVulkan, kD3D12 };
// Before init (or after shutdown): ignored while a context is active, and for a backend this build has not
void select_backend(Backend b);
Backend backend();
bool backend_available(Backend b);

}  // namespace rac::vk
