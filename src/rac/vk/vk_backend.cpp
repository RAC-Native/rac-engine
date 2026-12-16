// vk_backend.h in a build with Vulkan alone (with Direct3D 12 beside it: vk_dispatch.cpp).
#include <rac/vk/vk_backend.h>

namespace rac::vk {

void select_backend(Backend) {}
Backend backend() { return Backend::kVulkan; }
bool backend_available(Backend b) { return b == Backend::kVulkan; }

}  // namespace rac::vk
