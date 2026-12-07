# src/rac/vk: Vulkan. Stage A1: the renderer's safety net, rac/vk/vk_safety.{h,cpp} (namespace rac::vk_safety; the start and
# device-lost markers in platform::config_dir(); env VK_MARKERS, VK_FAIL by RAC_ENV): no Vulkan call of its own.
# Stage A2 adds the device context, vk_context.cpp (DEPS volk glfw rac::profiler): ray tracing behind RAC_KNOB_VK_RAY_TRACING
# (0 off: rac3, 1 read from RT: rac1); rac3's get_scissor / read_image_region added.
rac_engine_add_module(vk SOURCES vk_safety.cpp PRIVATE_DEPS rac::core DEPS rac::platform)
