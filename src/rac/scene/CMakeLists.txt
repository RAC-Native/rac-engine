# src/rac/scene: the native renderers' side of the scene contract (rac/facade/scene.h, docs/native-engine.md): which of a
# level's things a view draws (world_cull.h) and their drawing on rac::gpu::Device (world_renderer.h). Plain C++: no game header,
# no graphics API. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
# The shaders (shaders/) are compiled by whoever makes the device's shader table: world.vert, world.frag, world.frag with CUTOUT.
rac_engine_add_module(scene SOURCES world_cull.cpp world_renderer.cpp)
