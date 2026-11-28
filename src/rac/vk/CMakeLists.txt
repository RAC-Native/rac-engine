# src/rac/vk: the Vulkan device context (stage A2). Empty for now.
# Ray tracing behind RAC_KNOB_VK_RAY_TRACING (0 off: rac3, 1 read from RT: rac1); rac3's get_scissor / read_image_region added.
# rac_engine_add_module(vk SOURCES vk_context.cpp DEPS rac::platform rac::profiler volk glfw)
