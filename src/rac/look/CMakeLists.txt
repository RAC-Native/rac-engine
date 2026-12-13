# src/rac/look: the look of a level under the modern lighting, namespace rac::look (docs/editor.md, "The look"):
#   rac/look/look.{h,cpp}   the light files' format (rac1's), the mods' layers merged by key, files written back line by line
# Opt-in (RAC_ENGINE_OPT_IN_MODULES). No knob, no dependency.
rac_engine_add_module(look SOURCES look.cpp)
