// tools/ps5/title/ps5_volk.c: volk for a PS5 app, where no Vulkan loader can be opened: its functions from the driver linked into
// the program.
#define volkInitialize volk_initialize_by_loader
#include <volk.c>
#undef volkInitialize

extern VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char* name);
VkResult volkInitialize(void) {
    volkInitializeCustom(vk_icdGetInstanceProcAddr);
    return vkCreateInstance != NULL ? VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
}
