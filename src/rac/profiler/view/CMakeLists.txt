# The module profiler_view (opt-in): the debug menu's Profiler tab and overlay with Dear ImGui, <rac/profiler/view/profiler_view.h>
# (namespace rac::prof::view): what rac::profiler measured, built with the game's zones. It links the game's target imgui by
# name (resolved when the build is generated: the game may make imgui after add_subdirectory(engine), as rac2 does).
rac_engine_add_module(profiler_view SOURCES profiler_view.cpp PRIVATE_DEPS rac::core rac::platform imgui DEPS rac::profiler)
