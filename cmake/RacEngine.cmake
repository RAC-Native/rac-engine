# cmake/RacEngine.cmake - the game description's CMake side (docs/DESIGN.md sections 3 to 6).
#
#   rac_engine_check_game()      the description's variables are set and sane, the API levels match, the game's options are in
#   rac_engine_write_config()    rac_game_config.h (build dir) and the INTERFACE target rac_game_config (linked PRIVATE)
#   rac_engine_choose_modules(<var>)   the modules to add, in RAC_ENGINE_MODULES' order: RAC_GAME_MODULES and what they need
#                                (RAC_ENGINE_NEEDS_<module>), or all but RAC_ENGINE_OPT_IN_MODULES when the game does not set it
#   rac_engine_add_module(<name> [SOURCES ...] [DEPS ...] [PRIVATE_DEPS ...])   a module's target rac_<name>, alias rac::<name>:
#                                static with SOURCES, else header-only (INTERFACE); DEPS are PUBLIC (its headers need them),
#                                PRIVATE_DEPS only its .cpp files (a static library passes them on to the link alone)

function(rac_engine_check_game)
    foreach(v RAC_GAME_ID RAC_GAME_NAME RAC_GAME_APP_NAME RAC_GAME_ENV_PREFIX RAC_GAME_NAMESPACE RAC_GAME_ENGINE_API)
        if(NOT DEFINED ${v} OR "${${v}}" STREQUAL "")
            message(FATAL_ERROR "rac-engine: the game must set ${v} before add_subdirectory(engine) (see the engine's CMakeLists.txt).")
        endif()
    endforeach()
    if(NOT RAC_GAME_ID MATCHES "^[1-4]$")
        message(FATAL_ERROR "rac-engine: RAC_GAME_ID is ${RAC_GAME_ID}; 1 rac1, 2 rac2, 3 rac3, 4 Deadlocked.")
    endif()
    # (the environment variable rule, DESIGN.md section 6: one prefix per game, RAC<n>_ or Deadlocked's DL_ (11.4), never a
    # shared or empty one)
    if(NOT RAC_GAME_ENV_PREFIX MATCHES "^(RAC[0-9]_|DL_)$")
        message(FATAL_ERROR "rac-engine: RAC_GAME_ENV_PREFIX is '${RAC_GAME_ENV_PREFIX}'; it must be RAC<n>_ (RAC1_, RAC3_ ...) or DL_.")
    endif()
    if(NOT RAC_GAME_NAMESPACE MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        message(FATAL_ERROR "rac-engine: RAC_GAME_NAMESPACE '${RAC_GAME_NAMESPACE}' is not a C++ identifier.")
    endif()
    # (the views and players, DESIGN.md 12.3, online.md section 4, online-n0.md section 1: separate counts, both optional.
    # kMaxViews: the views the sim keeps, view v player v's; kMaxPlayers: the players, local or remote, at least the views;
    # unset: 1 view, as many players as views. How many views a machine draws, and where, is presentation)
    if(DEFINED RAC_GAME_MAX_VIEWS AND NOT RAC_GAME_MAX_VIEWS MATCHES "^[1-9][0-9]?$")
        message(FATAL_ERROR "rac-engine: RAC_GAME_MAX_VIEWS is '${RAC_GAME_MAX_VIEWS}'; it is 1 .. 99 (the views the sim keeps).")
    endif()
    if(DEFINED RAC_GAME_MAX_PLAYERS)
        set(_views 1)
        if(DEFINED RAC_GAME_MAX_VIEWS)
            set(_views ${RAC_GAME_MAX_VIEWS})
        endif()
        if(NOT RAC_GAME_MAX_PLAYERS MATCHES "^[1-9][0-9]?$" OR RAC_GAME_MAX_PLAYERS LESS _views)
            message(FATAL_ERROR "rac-engine: RAC_GAME_MAX_PLAYERS is '${RAC_GAME_MAX_PLAYERS}'; it is 1 .. 99 and at least "
                "RAC_GAME_MAX_VIEWS (${_views}): view v is player v's.")
        endif()
    endif()
    # (the release the game pinned, when it says: CHANGELOG.md, the tag v<version>)
    if(DEFINED RAC_GAME_ENGINE_VERSION AND NOT RAC_GAME_ENGINE_VERSION STREQUAL ""
       AND NOT RAC_GAME_ENGINE_VERSION VERSION_EQUAL RAC_ENGINE_VERSION)
        message(FATAL_ERROR "rac-engine: the game pins engine ${RAC_GAME_ENGINE_VERSION}, engine/ is ${RAC_ENGINE_VERSION}: "
            "run the game's setup (git submodule update), or move RAC_GAME_ENGINE_VERSION with the submodule.")
    endif()
    # (the API window: this level and the one before)
    math(EXPR _oldest "${RAC_ENGINE_API} - 1")
    if(RAC_GAME_ENGINE_API GREATER RAC_ENGINE_API OR RAC_GAME_ENGINE_API LESS _oldest)
        message(FATAL_ERROR "rac-engine: the game is written for engine API ${RAC_GAME_ENGINE_API}, this engine is API "
            "${RAC_ENGINE_API} (accepts ${_oldest} .. ${RAC_ENGINE_API}): bump the submodule or adapt the game (docs/compat.md).")
    endif()
    # (the engine adds no compile options: it must be added after the game's, so its targets get them. A game lists the ones
    # its exactness depends on in RAC_GAME_REQUIRED_OPTIONS, and they must be in this directory's options)
    get_directory_property(_opts COMPILE_OPTIONS)
    set(_required ${RAC_GAME_REQUIRED_OPTIONS})
    if(DEFINED RAC_ENGINE_ARCH AND NOT RAC_ENGINE_ARCH STREQUAL "")  # (rac_engine_arch(): cmake/RacArch.cmake)
        list(APPEND _required -march=${RAC_ENGINE_ARCH})
    endif()
    foreach(o IN LISTS _required)
        if(NOT o IN_LIST _opts)
            message(FATAL_ERROR "rac-engine: '${o}' (RAC_GAME_REQUIRED_OPTIONS or rac_engine_arch) is not among the compile options the engine inherits: "
                "add_subdirectory(engine) must come after the game's add_compile_options.")
        endif()
    endforeach()
endfunction()

# The modules that repeat the PS2's floats bit by bit, or its memory through other types: without these options a compiler may fuse
# a * b + c into one rounding (GCC does by default, Clang within an expression), and the game goes another way on some CPUs only.
# Checked here, not added: the game's own ported code needs them too, so they belong to the game's add_compile_options.
function(rac_engine_check_float_options)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        return()
    endif()
    set(_exact "")
    foreach(m IN LISTS ARGN)
        if(m MATCHES "^(ps2|gs|gs_gpu|engine)$")
            list(APPEND _exact ${m})
        endif()
    endforeach()
    if(NOT _exact)
        return()
    endif()
    get_directory_property(_opts COMPILE_OPTIONS)
    foreach(o -frounding-math -ffp-contract=off -fno-strict-aliasing)
        if(NOT o IN_LIST _opts)
            message(FATAL_ERROR "rac-engine: the modules ${_exact} need '${o}' (the PS2's exact floats): add it with "
                "add_compile_options before add_subdirectory(engine).")
        endif()
    endforeach()
endfunction()

function(rac_engine_write_config)
    if(NOT DEFINED RAC_GAME_TRACE_ID)
        set(RAC_GAME_TRACE_ID ${RAC_GAME_ID})
    endif()
    if(NOT DEFINED RAC_GAME_MAX_VIEWS)
        set(RAC_GAME_MAX_VIEWS 1)
    endif()
    if(NOT DEFINED RAC_GAME_MAX_PLAYERS)
        set(RAC_GAME_MAX_PLAYERS ${RAC_GAME_MAX_VIEWS})
    endif()
    # the knobs: every RAC_KNOB_<NAME> the game set, as #define RAC_KNOB_<NAME> <integer>. Integers only: a bare word would be
    # 0 inside #if (every `#if RAC_KNOB_X == word` true), and some words are keywords (asm). Each knob's values are listed in
    # docs/DESIGN.md section 3.
    set(RAC_ENGINE_KNOB_DEFINES "")
    get_cmake_property(_vars VARIABLES)
    foreach(v IN LISTS _vars)
        if(v MATCHES "^RAC_KNOB_[A-Z0-9_]+$")
            if(NOT "${${v}}" MATCHES "^-?[0-9]+$")
                message(FATAL_ERROR "rac-engine: ${v} is '${${v}}'; a knob is an integer (docs/DESIGN.md section 3).")
            endif()
            string(APPEND RAC_ENGINE_KNOB_DEFINES "#define ${v} ${${v}}\n")
        endif()
    endforeach()
    set(_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
    configure_file(${CMAKE_CURRENT_FUNCTION_LIST_DIR}/rac_game_config.h.in ${_dir}/rac_game_config.h @ONLY)
    add_library(rac_game_config INTERFACE)
    target_include_directories(rac_game_config INTERFACE ${_dir})
endfunction()

function(rac_engine_choose_modules out)
    if(NOT DEFINED RAC_GAME_MODULES)
        set(_all ${RAC_ENGINE_MODULES})
        if(RAC_ENGINE_OPT_IN_MODULES)
            list(REMOVE_ITEM _all ${RAC_ENGINE_OPT_IN_MODULES})  # (opt-in modules: only when named)
        endif()
        foreach(_m IN LISTS RAC_GAME_OPT_IN)  # (a game on "all of them" that takes some opt-in ones too: rac3's content, M8)
            if(NOT _m IN_LIST RAC_ENGINE_OPT_IN_MODULES)
                message(FATAL_ERROR "rac-engine: RAC_GAME_OPT_IN names '${_m}'; the opt-in modules are: ${RAC_ENGINE_OPT_IN_MODULES}.")
            endif()
        endforeach()
        set(_chosen "")
        foreach(_m IN LISTS RAC_ENGINE_MODULES)
            if(_m IN_LIST _all OR _m IN_LIST RAC_GAME_OPT_IN)
                list(APPEND _chosen ${_m})
            endif()
        endforeach()
        set(${out} ${_chosen} PARENT_SCOPE)
        return()
    endif()
    set(_want core)
    set(_left ${RAC_GAME_MODULES})
    while(_left)
        list(POP_FRONT _left _m)
        if(NOT _m IN_LIST RAC_ENGINE_MODULES)
            message(FATAL_ERROR "rac-engine: RAC_GAME_MODULES names '${_m}'; the modules are: ${RAC_ENGINE_MODULES}.")
        endif()
        if(NOT _m IN_LIST _want)
            list(APPEND _want ${_m})
        endif()
        list(APPEND _left ${RAC_ENGINE_NEEDS_${_m}})
    endwhile()
    set(_chosen "")
    foreach(_m IN LISTS RAC_ENGINE_MODULES)
        if(_m IN_LIST _want)
            list(APPEND _chosen ${_m})
        endif()
    endforeach()
    set(${out} ${_chosen} PARENT_SCOPE)
endfunction()

function(rac_engine_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 M "" "" "SOURCES;DEPS;PRIVATE_DEPS")
    get_filename_component(_src ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src ABSOLUTE)  # (engine/src, without the ..)
    if(M_SOURCES)
        add_library(rac_${name} STATIC ${M_SOURCES})
        target_include_directories(rac_${name} PUBLIC ${_src})
        # (the description's values reach the engine's .cpp files only: no PUBLIC definitions, DESIGN.md section 4)
        target_link_libraries(rac_${name} PRIVATE rac_game_config ${M_PRIVATE_DEPS} PUBLIC ${M_DEPS})
    else()
        if(M_PRIVATE_DEPS)
            message(FATAL_ERROR "rac-engine: module ${name} has no sources, so no PRIVATE_DEPS (use DEPS).")
        endif()
        add_library(rac_${name} INTERFACE)
        target_include_directories(rac_${name} INTERFACE ${_src})
        target_link_libraries(rac_${name} INTERFACE ${M_DEPS})
    endif()
    add_library(rac::${name} ALIAS rac_${name})
endfunction()

include(${CMAKE_CURRENT_LIST_DIR}/../src/rac/look/LookGlsl.cmake)  # rac_engine_look_glsl

# rac_engine_scene_shaders(<glslc>): the native renderers' shaders (module scene) as the target rac::scene_shaders, for the game's Vulkan
# device (rac/scene/shaders.h). Called by the game after the engine's add_subdirectory. glslc alone, not glslangValidator; Vulkan 1.2's SPIR-V:
# 1.3's turns discard into a demotion, a device feature more
function(rac_engine_scene_shaders glslc)
    get_filename_component(_src ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src ABSOLUTE)
    set(_from ${_src}/rac/scene/shaders)
    rac_engine_look_glsl(_look)
    file(GLOB _materials CONFIGURE_DEPENDS ${_look}/rac_look/kMat*.glsl)
    set(_to ${CMAKE_CURRENT_BINARY_DIR}/rac_scene_shaders)
    file(MAKE_DIRECTORY ${_to}/scene_spv)
    file(GLOB _parts CONFIGURE_DEPENDS ${_from}/*.glsl)
    set(_incs "")
    foreach(_s IN ITEMS
        "world.vert"
        "world.frag"
        "world.frag CUTOUT"
        "world.frag FRINGE"
        "world.vert TERRAIN"
        "world.vert STAND_IN"
        "world.vert CUT"
        "world.vert CUT TERRAIN"
        "world.vert CUT STAND_IN"
        "object.vert CUT"
        "world.vert LIT"
        "world.vert LIT TERRAIN"
        "world.vert LIT STAND_IN"
        "world.frag LIT"
        "world.frag LIT CUTOUT"
        "world.frag LIT FRINGE"
        "object.vert LIT"
        "world.frag LIT OBJECT"
        "world.frag LIT OBJECT CUTOUT"
        "world.frag LIT OBJECT FRINGE"
        "world.vert TERRAIN CAST"
        "cast.frag"
        "cast.frag CUTOUT"
        "cast_kept.frag"
        "shadow.vert"
        "shadow.vert COVER"
        "shadow.frag"
        "sky.vert"
        "sky.vert SPRITE"
        "sky.frag"
        "sky.frag SPRITE"
        "effect.vert"
        "effect.frag"
        "surface.vert"
        "surface.frag"
        "surface_layers.vert"
        "surface_layers.frag"
        "ui.vert"
        "ui.frag"
        "object.vert"
        "world.vert SHINE"
        "world.vert NEAR"
        "world.vert NEAR TERRAIN"
        "world.vert NEAR STAND_IN"
        "world.vert NEAR CUT"
        "world.vert NEAR CUT TERRAIN"
        "world.vert NEAR CUT STAND_IN"
        "world.vert NEAR LIT"
        "world.vert NEAR LIT TERRAIN"
        "world.vert NEAR LIT STAND_IN"
        "world.vert NEAR SHINE"
        "world.frag OBJECT"
        "world.frag OBJECT CUTOUT"
        "world.frag OBJECT FRINGE"
        "shine.frag"
        "movie.vert"
        "movie.frag CONVERT"
        "movie.frag"
    )
        string(REPLACE " " ";" _s "${_s}")
        list(POP_FRONT _s _file)
        get_filename_component(_name ${_file} NAME_WE)
        get_filename_component(_ext ${_file} EXT)
        set(_defs "")
        if(RAC_LOOK_PREVIEW)
            list(APPEND _defs -DRAC_LOOK_PREVIEW)
        endif()
        foreach(_d IN LISTS _s)
            list(APPEND _defs -D${_d})
            string(TOLOWER ${_d} _d)
            string(APPEND _name _${_d})
        endforeach()
        string(REPLACE "." "_" _ext ${_ext})
        set(_out ${_to}/scene_spv/${_name}${_ext}.inc)
        add_custom_command(OUTPUT ${_out} COMMAND ${glslc} --target-env=vulkan1.2 -O -mfmt=num -I${_look} ${_defs} ${_from}/${_file} -o ${_out}
                           DEPENDS ${_from}/${_file} ${_parts} ${_materials} COMMENT "The scene's shader ${_name}${_ext}" VERBATIM)
        list(APPEND _incs ${_out})
    endforeach()
    add_library(rac_scene_shaders STATIC ${_src}/rac/scene/shaders.cpp ${_incs})
    target_include_directories(rac_scene_shaders PRIVATE ${_to})
    target_link_libraries(rac_scene_shaders PUBLIC rac::scene)
    set_property(TARGET rac_scene_shaders PROPERTY RAC_SPIRV_FILES ${_incs})  # (rac_d3d12_gpu_shaders reads it)
    add_library(rac::scene_shaders ALIAS rac_scene_shaders)
endfunction()

# rac_engine_scene_gx2_shaders(<glslcompiler> <out dir>): the native world's shaders for rac::gpu's GX2 device (rac/gx2/gpu_gx2_device.h) as
# the target rac_scene_gx2_shaders: tools/gx2/gx2_shaders.py's .gsh files (world_vert, world_frag, world_cutout_frag, world_fringe_frag,
# world_terrain_vert, world_stand_in_vert, world_still_vert) in <out dir>, made again when a shader of the scene changes. CafeGLSL's glslcompiler runs on the
# build's machine; the game copies the files beside its data and hands them to the device (ShaderBlob::code: a file's bytes).
function(rac_engine_scene_gx2_shaders glslc out)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    get_filename_component(_root ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.. ABSOLUTE)
    file(GLOB _srcs CONFIGURE_DEPENDS ${_root}/src/rac/scene/shaders/* ${_root}/src/rac/gx2/shaders/*)
    set(_names world_vert world_frag world_cutout_frag world_fringe_frag world_terrain_vert world_stand_in_vert world_still_vert)
    set(_outs "")
    foreach(_n IN LISTS _names)
        list(APPEND _outs ${out}/${_n}.gsh)
    endforeach()
    add_custom_command(OUTPUT ${_outs}
        COMMAND ${Python3_EXECUTABLE} ${_root}/tools/gx2/gx2_shaders.py --glslc ${glslc} --out ${out} ${_names}
        DEPENDS ${_srcs} ${_root}/tools/gx2/gx2_shaders.py
        COMMENT "rac-engine: the native world's GX2 shaders (CafeGLSL)" VERBATIM)
    add_custom_target(rac_scene_gx2_shaders ALL DEPENDS ${_outs})
endfunction()
