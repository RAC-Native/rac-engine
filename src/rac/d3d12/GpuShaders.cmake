# rac_d3d12_gpu_shaders(<target> NAMESPACE <name> SPIRV_OF <target>... [SPIRV <file>...] [DXC_HINTS <dir>...] [REQUIRED]): the DXIL of
# the SPIR-V a game gives its rac::gpu::Device (docs/d3d12.md, section 6), made when the game is built by tools/d3d12/spirv_table.py.
# <target> gets a source with void <name>::register_d3d12_gpu_shaders(), which the game declares and calls before
# rac::d3d12::create_gpu_device. SPIRV_OF: targets with the property RAC_SPIRV_FILES (rac_gs_gpu_facade_shaders' and
# rac_engine_scene_shaders' have it); SPIRV: more files (.spv, or glslc's -mfmt=num text). Called in the directory that makes them.
# Tools: spirv-cross from the path; dxc (Microsoft's DirectXShaderCompiler, 1.9.2609 or later) from DXC_HINTS and $ENV{RAC_DXC_DIR} alone, as the Vulkan
# SDK's and the Windows SDK's own may be too old. One missing: the table is empty and the device does not start; an error with REQUIRED.
function(rac_d3d12_gpu_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "REQUIRED" "NAMESPACE" "SPIRV_OF;SPIRV;DXC_HINTS")
    if(NOT ARG_NAMESPACE)
        message(FATAL_ERROR "rac_d3d12_gpu_shaders: no NAMESPACE.")
    endif()
    set(files ${ARG_SPIRV})
    foreach(t IN LISTS ARG_SPIRV_OF)
        get_property(of TARGET ${t} PROPERTY RAC_SPIRV_FILES)
        if(NOT of)
            message(FATAL_ERROR "rac_d3d12_gpu_shaders: ${t} has no RAC_SPIRV_FILES.")
        endif()
        list(APPEND files ${of})
    endforeach()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_program(RAC_D3D12_DXC NAMES dxc HINTS ${ARG_DXC_HINTS} $ENV{RAC_DXC_DIR} NO_SYSTEM_ENVIRONMENT_PATH DOC "DXC, Microsoft's HLSL compiler (Direct3D 12)")
    find_program(RAC_D3D12_SPIRV_CROSS NAMES spirv-cross DOC "SPIRV-Cross (the Direct3D 12 shaders)")
    set(tools "${RAC_D3D12_SPIRV_CROSS}" "${RAC_D3D12_DXC}")
    if(NOT RAC_D3D12_DXC OR NOT RAC_D3D12_SPIRV_CROSS)
        if(ARG_REQUIRED)
            message(FATAL_ERROR "Direct3D 12's shaders need spirv-cross and dxc (spirv-cross '${RAC_D3D12_SPIRV_CROSS}', dxc '${RAC_D3D12_DXC}'). dxc is looked for in the game's own folder (${ARG_DXC_HINTS}, where its setup puts it) and in the environment's RAC_DXC_DIR.")
        endif()
        message(STATUS "Direct3D 12: no dxc / spirv-cross - built without its shaders (it will not start)")
        set(tools none none)
    else()
        message(STATUS "Direct3D 12: shaders by ${RAC_D3D12_DXC}")
    endif()
    get_filename_component(gen ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../tools/d3d12 ABSOLUTE)
    set(out ${CMAKE_CURRENT_BINARY_DIR}/generated/${target}_d3d12)
    file(MAKE_DIRECTORY ${out})
    # (the files through a list: Windows' command lines are short; another compiler or list: the table made again)
    string(REPLACE ";" "\n" lines "${files}")
    file(CONFIGURE OUTPUT ${out}/files.txt CONTENT "${lines}\n")
    file(CONFIGURE OUTPUT ${out}/compiler.txt CONTENT "${tools}\n")
    add_custom_command(
        OUTPUT ${out}/d3d12_gpu_shaders.cpp
        COMMAND ${Python3_EXECUTABLE} ${gen}/spirv_table.py ${out}/d3d12_gpu_shaders.cpp ${ARG_NAMESPACE} ${tools} @${out}/files.txt
        COMMAND ${CMAKE_COMMAND} -E touch ${out}/d3d12_gpu_shaders.cpp  # (written only when it changes)
        DEPENDS ${gen}/spirv_table.py ${gen}/gen_shaders.py ${files} ${out}/files.txt ${out}/compiler.txt
        COMMENT "Direct3D 12 shaders (${target})"
        VERBATIM)
    target_sources(${target} PRIVATE ${out}/d3d12_gpu_shaders.cpp)
    target_link_libraries(${target} PRIVATE rac::d3d12_gpu_device)
endfunction()
