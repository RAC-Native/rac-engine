// tools/ps5/title/ps5_vulkan.c: Vulkan for a PS5 app, where there is no loader to open: the driver (RADV) is in the program. volk,
// which the engine compiles into itself (rac/vk/vk_context.cpp), opens "libvulkan.so.1" and asks it for vkGetInstanceProcAddr;
// link.sh gives dlopen, dlsym and dlclose these names (--wrap), and that library is the driver.
#include <stddef.h>
#include <string.h>

void *__real_dlopen(const char *name, int mode);
void *__real_dlsym(void *library, const char *name);
int __real_dlclose(void *library);
extern void (*vk_icdGetInstanceProcAddr(void *instance, const char *name))(void);

static char g_driver;

void *__wrap_dlopen(const char *name, int mode)
{
    if (name != NULL && strncmp(name, "libvulkan.so", 12) == 0) return &g_driver;
    return __real_dlopen(name, mode);
}
void *__wrap_dlsym(void *library, const char *name)
{
    if (library != &g_driver) return __real_dlsym(library, name);
    if (strcmp(name, "vkGetInstanceProcAddr") == 0) return (void *)vk_icdGetInstanceProcAddr;
    return (void *)vk_icdGetInstanceProcAddr(NULL, name);
}
int __wrap_dlclose(void *library) { return library == &g_driver ? 0 : __real_dlclose(library); }
