# src/rac/scene: the native renderers' side of the scene contract (rac/facade/scene.h, docs/native-engine.md): which of a
# level's instances a view draws. Plain C++, no game header, no GPU. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
rac_engine_add_module(scene SOURCES world_cull.cpp)
