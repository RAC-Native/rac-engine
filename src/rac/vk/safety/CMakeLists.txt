# The module vk_safety: the Vulkan renderer's safety net, <rac/vk/vk_safety.h> (namespace rac::vk_safety; the start and device-lost
# markers in platform::config_dir(); env VK_MARKERS, VK_FAIL by RAC_ENV). No Vulkan call of its own, so a target of its own:
# a game takes it without the device context (rac::vk, which links it).
rac_engine_add_module(vk_safety SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../vk_safety.cpp PRIVATE_DEPS rac::core DEPS rac::platform)
