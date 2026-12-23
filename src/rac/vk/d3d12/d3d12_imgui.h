// A game's ImGui on the Direct3D 12 renderer (docs/d3d12.md; not with RAC_KNOB_VK_IMGUI 0): ImGui's DX12 backend, drawn
// onto the swapchain's image at the present (rac::vk::render_imgui keeps the draw data). Windows only.
#pragma once

namespace rac::d3d12 {
bool imgui_init();
void imgui_shutdown();
void imgui_new_frame();
}  // namespace rac::d3d12
