# src/rac/script: mod code as WebAssembly (docs/modding.md, section 5, step M7), namespace rac::script:
#   rac/script/wasm_host.{h,cpp}   a module loaded into an interpreter (wasm3), its imports the game's services (HostFn),
#                                  its exports the game's callbacks; every pointer checked against the module's memory
#   rac/script/wasm_meter.{h,cpp}  the step counter put into the module at load: a call's time limit (wasm3 has none)
# Opt-in (RAC_ENGINE_OPT_IN_MODULES): built only for a game that names it in RAC_GAME_MODULES. It needs the game's target m3
# (wasm3, made before add_subdirectory(engine), as glad and glfw are: tests/script pins v0.5.0). No knob: no game uses it yet.
if(NOT TARGET m3)
    message(FATAL_ERROR "rac-engine: script needs the game's target m3 (wasm3, made before add_subdirectory(engine): "
        "tests/script/CMakeLists.txt shows how).")
endif()
rac_engine_add_module(script SOURCES wasm_host.cpp wasm_meter.cpp PRIVATE_DEPS rac::core m3)
