# rac_gs_gpu_facade_shaders(<target> SHADERS_DIR <dir> [TARGET_ENV <env>]): the GS module's facade shaders (gs_facade_device.h's
# ids), made from the game's GS shaders in <dir> (rac2's src/render/vk/shaders) by facade_shaders.py -- the same GLSL, its bindings
# moved to rac::gpu::Device's -- then compiled by glslc (TARGET_ENV, default vulkan1.2: rac2's) as SPIR-V words in a C initialiser
# list (<name>.spv.inc, glslc -mfmt=num). <target> is an INTERFACE library: the game links it and includes
# <rac/gs_gpu/gs_facade_shaders.h>, whose embedded_shaders() is the table for facade::make_device (no shader files at run time).
# The optional shaders (the MRP's AO) are made when <dir> has them. Needs Python 3 and glslc when called; a game that does not
# call it needs neither, and no game's objects change (an INTERFACE target, headers only).
include(${CMAKE_CURRENT_LIST_DIR}/../look/LookGlsl.cmake)  # (rac_engine_look_glsl: rac2's MXAO on the engine's bodies)
function(rac_gs_gpu_facade_shaders target)
    cmake_parse_arguments(ARG "" "SHADERS_DIR;TARGET_ENV" "" ${ARGN})
    if(NOT ARG_SHADERS_DIR OR NOT IS_DIRECTORY "${ARG_SHADERS_DIR}")
        message(FATAL_ERROR "rac_gs_gpu_facade_shaders: SHADERS_DIR '${ARG_SHADERS_DIR}' is not a directory.")
    endif()
    if(NOT ARG_TARGET_ENV)
        set(ARG_TARGET_ENV vulkan1.2)
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_program(RAC_GLSLC glslc HINTS ${Vulkan_GLSLC_EXECUTABLE} REQUIRED)
    set(script ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/facade_shaders.py)  # (this file's directory from any caller's scope)
    set(out ${CMAKE_CURRENT_BINARY_DIR}/generated/${target})
    set(glsl ${out}/glsl)
    file(MAKE_DIRECTORY ${glsl})
    # (facade_shaders.py's outputs: every file it writes; the AO's when the game has them)
    set(shaders gs.vert gs.frag gs_early.frag gs_fetch.frag gs_dst.frag mrp_gs.vert mrp_gsz.vert tie.vert mrp_tie.vert
                mrp_tie_inst.vert mrp_tfrag.comp gs_simple.frag gs_simple_early.frag)
    set(written gs_main.glsl gs_vert.glsl tie_main.glsl)
    if(EXISTS ${ARG_SHADERS_DIR}/mrp_ao_common.glsl)
        list(APPEND shaders mrp_ao.vert mrp_mxao_pyr.frag mrp_mxao.frag mrp_ao_blur.frag)
        if(EXISTS ${ARG_SHADERS_DIR}/mrp_look_hooks.glsl)  # (its MXAO on the engine's bodies, rac/look/glsl.h)
            list(APPEND written mrp_ao_common.glsl mrp_look_hooks.glsl)
            rac_engine_look_glsl(_look_dir)
            set(_look_inc -I ${_look_dir})
        else()
            list(APPEND written mrp_ao_common.glsl mrp_mxao_head.glsl)
        endif()
    endif()
    list(APPEND written ${shaders})
    list(TRANSFORM written PREPEND ${glsl}/ OUTPUT_VARIABLE written_paths)
    file(GLOB inputs CONFIGURE_DEPENDS ${ARG_SHADERS_DIR}/*.glsl ${ARG_SHADERS_DIR}/*.vert ${ARG_SHADERS_DIR}/*.frag ${ARG_SHADERS_DIR}/*.comp)
    add_custom_command(
        OUTPUT ${written_paths}
        COMMAND ${Python3_EXECUTABLE} ${script} ${ARG_SHADERS_DIR} ${glsl}
        DEPENDS ${script} ${inputs}
        COMMENT "facade_shaders.py: the GS shaders on rac::gpu::Device's bindings"
        VERBATIM)
    set(incs)
    foreach(name IN LISTS shaders)
        set(inc ${out}/${name}.spv.inc)
        add_custom_command(
            OUTPUT ${inc}
            COMMAND ${RAC_GLSLC} --target-env=${ARG_TARGET_ENV} -O -mfmt=num ${_look_inc} -MD -MF ${inc}.d ${glsl}/${name} -o ${inc}
            DEPENDS ${written_paths}
            DEPFILE ${inc}.d
            COMMENT "glslc ${name} (the facade's)"
            VERBATIM)
        list(APPEND incs ${inc})
    endforeach()
    add_custom_target(${target}_spirv DEPENDS ${incs})
    add_library(${target} INTERFACE)
    target_include_directories(${target} INTERFACE ${out})
    add_dependencies(${target} ${target}_spirv)
    set_property(TARGET ${target} PROPERTY RAC_SPIRV_FILES ${incs})  # (rac_d3d12_gpu_shaders reads it)
endfunction()
