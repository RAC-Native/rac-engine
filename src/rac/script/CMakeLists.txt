# src/rac/script: mod code as WebAssembly (docs/modding.md, section 5, step M7), namespace rac::script:
#   rac/script/wasm_host.{h,cpp}   a module loaded into an interpreter (wasm3), its imports the game's services (HostFn),
#                                  its exports the game's callbacks; every pointer checked against the module's memory
#   rac/script/wasm_meter.{h,cpp}  the module's loops made countable: a call that never ends is ended
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): built only for a game that names it in RAC_GAME_MODULES. It needs the game's target m3
# (wasm3, made before add_subdirectory(engine), as glad and glfw are: tests/script pins v0.5.0). No knob.
if(NOT TARGET m3)
    message(FATAL_ERROR "rac-engine: script needs the game's target m3 (wasm3, made before add_subdirectory(engine): "
        "tests/script/CMakeLists.txt shows how).")
endif()
rac_engine_add_module(script SOURCES wasm_host.cpp wasm_meter.cpp PRIVATE_DEPS rac::core m3)
# (wasm3's call hook is wasm_host.cpp's: its own definition, weak only where the compiler has that, compiled under another name)
get_target_property(_m3_dir m3 SOURCE_DIR)
set_source_files_properties(${_m3_dir}/m3_core.c TARGET_DIRECTORY m3 PROPERTIES COMPILE_DEFINITIONS m3_Yield=rac_m3_yield_unused)
