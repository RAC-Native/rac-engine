# rac_vk_d3d12_shaders(<target> SCRIPT <py> [DEPENDS <file>...] [DXC_HINTS <dir>...] [REQUIRED]): a game's shaders for the Direct3D 12
# layer (docs/d3d12.md), made when the game is built. Defined with RAC_KNOB_VK_D3D12 1 on Windows; called after
# add_subdirectory(engine). <py> is the game's script: it knows the game's GLSL, imports tools/d3d12/gen_shaders.py and calls its
# generate(); it is run as
#     <py> <out dir> <engine>/tools/d3d12 <glslc> <spirv-cross> <dxc>
# and writes <out dir>/d3d12_shader_table.cpp, which goes into <target>: the game declares and calls its register_d3d12_shaders()
# before rac::vk::init. DEPENDS: what the script reads (the GLSL). Tools: glslc and spirv-cross from the
# path, dxc (Microsoft's DirectXShaderCompiler) from DXC_HINTS and $ENV{RAC_DXC_DIR} alone, as the Vulkan SDK's and the Windows SDK's own may be too old for
# shader model 6.6. One missing: the table is empty and Direct3D 12 does not start (the game starts Vulkan); an error with REQUIRED.
function(rac_vk_d3d12_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "REQUIRED" "SCRIPT" "DEPENDS;DXC_HINTS")
    if(NOT ARG_SCRIPT)
        message(FATAL_ERROR "rac_vk_d3d12_shaders: no SCRIPT.")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_program(RAC_D3D12_DXC NAMES dxc HINTS ${ARG_DXC_HINTS} $ENV{RAC_DXC_DIR} NO_SYSTEM_ENVIRONMENT_PATH DOC "DXC, Microsoft's HLSL compiler (Direct3D 12)")
    find_program(RAC_D3D12_SPIRV_CROSS NAMES spirv-cross DOC "SPIRV-Cross (the Direct3D 12 shaders)")
    find_program(RAC_D3D12_GLSLC NAMES glslc DOC "glslc (the Direct3D 12 shaders)")
    set(tools "${RAC_D3D12_GLSLC}" "${RAC_D3D12_SPIRV_CROSS}" "${RAC_D3D12_DXC}")
    if(NOT RAC_D3D12_DXC OR NOT RAC_D3D12_SPIRV_CROSS OR NOT RAC_D3D12_GLSLC)
        if(ARG_REQUIRED)
            message(FATAL_ERROR "Direct3D 12's shaders need glslc, spirv-cross and dxc (glslc '${RAC_D3D12_GLSLC}', spirv-cross "
                "'${RAC_D3D12_SPIRV_CROSS}', dxc '${RAC_D3D12_DXC}'). dxc is looked for in the game's own folder (${ARG_DXC_HINTS}, where its setup puts it) and in the environment's RAC_DXC_DIR.")
        endif()
        message(STATUS "Direct3D 12: no dxc / spirv-cross / glslc - built without its shaders (it will not start)")
        set(tools none none none)  # (never empty: CMake drops an empty argument on the way to the script)
    else()
        message(STATUS "Direct3D 12: shaders by ${RAC_D3D12_DXC}")
    endif()
    get_filename_component(gen ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../../tools/d3d12 ABSOLUTE)
    set(out ${CMAKE_BINARY_DIR}/generated_d3d12)
    file(MAKE_DIRECTORY ${out})
    file(CONFIGURE OUTPUT ${out}/compiler.txt CONTENT "${tools}\n")  # (another compiler: the shaders made again)
    add_custom_command(
        OUTPUT ${out}/d3d12_shader_table.cpp
        COMMAND ${Python3_EXECUTABLE} ${ARG_SCRIPT} ${out} ${gen} ${tools}
        DEPENDS ${ARG_SCRIPT} ${gen}/gen_shaders.py ${ARG_DEPENDS} ${out}/compiler.txt
        COMMENT "Direct3D 12 shaders (${ARG_SCRIPT})"
        VERBATIM)
    target_sources(${target} PRIVATE ${out}/d3d12_shader_table.cpp)
    target_link_libraries(${target} PRIVATE rac::vk)
endfunction()
