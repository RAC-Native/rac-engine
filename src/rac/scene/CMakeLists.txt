# src/rac/scene: the native renderers' side of the scene contract (rac/facade/scene.h, docs/native-engine.md): which of a
# level's things a view draws (world_cull.h) and their drawing on rac::gpu::Device (world_renderer.h, object_renderer.h). Plain C++: no game header,
# no graphics API. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
# The shaders (shaders/) are compiled by rac_engine_scene_shaders (cmake/RacEngine.cmake; shaders.h) or by the game: WorldShader names each
# one's file and define. glslc --target-env=vulkan1.2: for 1.3 it turns discard into a
# demotion, which the device would have to turn on (shaderDemoteToHelperInvocation).
rac_engine_add_module(scene SOURCES world_cull.cpp keep_casters.cpp kept_map.cpp world_renderer.cpp world_steps.cpp world_still.cpp object_renderer.cpp shadow_renderer.cpp sky_renderer.cpp effect_renderer.cpp surface_renderer.cpp ui_renderer.cpp movie_renderer.cpp)
