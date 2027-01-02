# rac-engine: the shared engine of the native Ratchet & Clank ports (docs/DESIGN.md).
#
# A game adds it, after its own compile options and third-party libraries, so the engine's targets inherit the game's flags
# (the engine adds none of its own: DESIGN.md section 4):
#
#   set(RAC_GAME_ID 3)                 # 1 rac1, 2 rac2, 3 rac3, 4 Deadlocked
#   set(RAC_GAME_NAME rac3)
#   set(RAC_GAME_APP_NAME rac3-native) # the config / data directory names
#   set(RAC_GAME_ENV_PREFIX RAC3_)     # every environment variable the engine reads: RAC3_<SUFFIX>
#   set(RAC_GAME_NAMESPACE rac3)
#   set(RAC_GAME_ENGINE_API 0)         # the engine API level the game is written against
#   set(RAC_GAME_TRACE_ID 3)           # (optional) R1BT's game word; default RAC_GAME_ID (rac1 keeps 0)
#   set(RAC_GAME_MAX_VIEWS 4)          # (optional) the views the sim keeps (view v player v's: split screen); default 1
#   set(RAC_GAME_MAX_PLAYERS 4)        # (optional) the players in the game here, at least the views; default the views
#   set(RAC_GAME_REQUIRED_OPTIONS -frounding-math -ffp-contract=off -fno-strict-aliasing)  # (optional) checked below; these three always, with ps2, gs, gs_gpu or engine
#   include(engine/cmake/RacArch.cmake) and rac_engine_arch()  # (optional, with the options above) -march from a cache variable
#   set(RAC_GAME_RENDERER_ROW "Options > Graphics > Renderer")   # where its options choose the renderer (vk)
#   set(RAC_GAME_PROFILER_ZONES <path>/rac_game/profiler_zones.def)  # its profiler's stages (src/rac/profiler/zones.def)
#   set(RAC_KNOB_COROUTINE 0)          # knobs, integers: each divergence between the games, set to the game's current
#   set(RAC_KNOB_WIN32_THREAD_LIST 0)  # behaviour (DESIGN.md section 3; a module lists the knobs it needs, and refuses to
#   set(RAC_KNOB_JOBS_ONE_CALLER 0)    # configure without them: src/rac/<module>/CMakeLists.txt)
#   set(RAC_KNOB_VK_RAY_TRACING 0)
#   set(RAC_GAME_MODULES pad platform) # (optional) the modules it uses, the ones they need added; unset: all of them
#   set(RAC_GAME_OPT_IN content)       # (optional, with RAC_GAME_MODULES unset) the opt-in modules it takes besides them
#   add_subdirectory(engine)           # the submodule; -DRAC_ENGINE_DIR=<checkout> for local engine work
#
# Then link the modules it uses, PRIVATE, by the program and tools only (never by the game's generated units):
#   target_link_libraries(rac3-native PRIVATE rac::pad)
cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "rac-engine is added by a game (add_subdirectory(engine)), not configured on its own: see docs/DESIGN.md section 4.")
endif()

project(rac-engine VERSION 0.1.39 LANGUAGES CXX)

# The engine's release (CHANGELOG.md; the git tag v<version> on dev). A game pins the submodule to such a tag and may set
# RAC_GAME_ENGINE_VERSION to the version it was pinned to: rac_engine_check_game() stops the configure when they differ, so a
# submodule moved by hand cannot go unnoticed. RAC_ENGINE_VERSION reaches the game's scope (its title bar, its logs).
set(RAC_ENGINE_VERSION ${PROJECT_VERSION})
set(RAC_ENGINE_VERSION ${PROJECT_VERSION} PARENT_SCOPE)

# Raised on any breaking change to a public header (a removal, a rename, a changed signature); a game declares the level it
# was written against in RAC_GAME_ENGINE_API, and this level and the one before are accepted (DESIGN.md section 5).
set(RAC_ENGINE_API 0)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/RacEngine.cmake)
rac_engine_check_game()
rac_engine_write_config()

# One directory per module, include as <rac/<module>/...>, target rac::<module>. Dependencies point downwards only.
# core (env.h) and pad have code since stage A0 (DESIGN.md section 8); audio, platform, io and vk_safety since A1;
# profiler, jobs and vk since A2; verify since A3; the others are still empty. The game's own targets used: glad, glfw
# (profiler), volk, glfw, imgui (vk), m3 (script).
set(RAC_ENGINE_MODULES
    core      # env lookup with the game's prefix, the description: the one module every other may use
    texture_packs # PCSX2 data-only replacements (opt-in)
    platform  # stage A1 (the OS: coroutine, files, folders, processes, threads)
    crash     # what the player is told when the game crashes: a report in a file and a message (docs/crash-reports.md; opt-in, below)
    safe_start # the question after a run that did not end properly, and safe mode (docs/crash-reports.md; opt-in, below)
    io        # stage A1 (mapped files, byte reader)
    games     # the other games on this computer: their folders, discs, memory cards (docs/other-games.md; opt-in, below)
    audio     # stage A1 (the limiter)
    pad       # stage A0 (dualsense + rumble)
    profiler  # stage A2
    profiler_view  # (opt-in: the Profiler tab with Dear ImGui)
    look      # the modern renderer's look: the occlusion, the sun's rays, the light files, the lights and materials (docs/graphics.md; opt-in, below)
    jobs      # stage A2
    vk_safety # stage A1 (the Vulkan safety net; in src/rac/vk)
    vk        # stage A2 (the device context)
    vk_gpu_device # rac::gpu::Device on Vulkan on the game's own device (in src/rac/vk/gpu_device; opt-in, below)
    d3d12_gpu_device # rac::gpu::Device on Direct3D 12 on the game's own device (in src/rac/d3d12; Windows, opt-in, below)
    mtl       # the GPU device on Metal (rac::gpu::Device, docs/gpu-device.md; macOS, RAC_KNOB_MTL_GPU_DEVICE)
    gx2       # the GPU device on the Wii U's GX2 (rac::gpu::Device, docs/gpu-device.md; CafeOS, RAC_KNOB_GX2_GPU_DEVICE; opt-in, below)
    verify    # stage A3 (the behaviour trace's file, the bridge guard's core)
    gs        # the PS2 GS replica shared by rac2 and Deadlocked (docs/gs.md; opt-in, below)
    gs_gpu    # the GS drawn on rac::gpu::Device: rac2's GPU core (docs/gs.md section 10; opt-in, below)
    sound     # the sound player, one copy for the games (docs/native-engine.md, N7; opt-in, below)
    movie     # the games' movies, from a file to pictures and sound (docs/native-engine.md, N8; opt-in, below)
    net       # online / LAN play (docs/online.md section 9); opt-in, below
    world     # the games' shared world: facts (a level's flags) kept and merged across levels and players (docs/world.md; opt-in, below)
    input     # the host's controls: keyboard, mouse and gamepads to the PS2 pad's packet, the bindings (opt-in, below)
    ui        # the mouse in the games' own menus: the pointer, the items under it, the cursor (docs/menu-pointer.md; opt-in, below)
    content   # the content file system: mods' mounts and overrides (docs/modding.md; opt-in, below)
    mods      # the player's mods: the folder, the choices, the Mods page's rows (docs/mods-menu.md; opt-in, below)
    formats   # the files' decoders two games or more share (WAD LZ, the level core, the MRP's assets; opt-in, below)
    borrow    # another installed game's content in this one: its disc's levels, a mod's wants, the cache (docs/other-games.md; opt-in, below)
    skin      # skins for every game's characters, per player (docs/skins.md; opt-in, below)
    fur       # short fur over a skinned model: grooms and shells (docs/fur.md; opt-in, below)
    glyphs    # the games' lettering and pad buttons at the output's resolution (docs/glyphs.md; opt-in, below)
    water     # water that reacts: the waves of what moves in it (docs/water.md; opt-in, below)
    control   # movement and aiming styles, per player (docs/control-styles.md; opt-in, below)
    settings  # the machine's display and graphics settings and their file (docs/options-menu.md; opt-in, below)
    progress  # the launcher's progress.json: the planet played, the ones reached, the time (docs/progress.md; opt-in, below)
    script    # mod code as WebAssembly, on the game's wasm3 (docs/modding.md, section 5; opt-in, below)
    edit      # the editor's link: the game in edit mode (docs/editor.md; opt-in, below)
    ps2       # stage A4 / A5 (the PS2 runtime)
    ps2_card  # PS2 memory cards as files, a game's saves moved between them (docs/ps2-card.md; opt-in, below)
    scene     # the native renderers' scene: what a view draws (docs/native-engine.md; opt-in, below)
    level     # a game's level as that scene: its files and tables read into meshes, colours and views (docs/native-level.md; opt-in, below)
    math      # the games' vector maths, one copy (docs/shared-math.md; opt-in, below)
    motion    # pictures between simulation steps (opt-in)
    anim      # the games' joints' poses, one copy (docs/shared-anim.md; opt-in, below)
    collision # the games' collision queries, one copy (docs/shared-collision.md; opt-in, below)
    moby      # the games' mobys in their lists: the grid, the groups, the places, one copy (docs/shared-moby.md; opt-in, below)
    logic     # shared class behaviour and object services (docs/shared-logic.md)
    facade    # stage B (contracts the games implement)
    kept      # the settings kept with each saved game (docs/kept-settings.md; opt-in, below)
    engine    # stage D (shared game code on the description)
)
# The modules a game gets only by naming them in RAC_GAME_MODULES: with RAC_GAME_MODULES unset ("all of them") these are
# left out, so a game's build stays what it was when one is added (docs/modding.md, section 11, M0).
set(RAC_ENGINE_OPT_IN_MODULES gs gs_gpu vk_gpu_device d3d12_gpu_device net world content mods skin fur glyphs control settings script edit scene sound formats level movie input math anim collision moby logic ui profiler_view look water progress ps2_card crash gx2)  # (net: online / LAN play, docs/online.md section 9)
list(APPEND RAC_ENGINE_OPT_IN_MODULES texture_packs motion)
set(RAC_ENGINE_NEEDS_motion anim)
# What a module needs of the others (core: every one's), for a game that chooses its modules. The same as the DEPS and
# PRIVATE_DEPS of src/rac/<module>/CMakeLists.txt.
set(RAC_ENGINE_NEEDS_crash platform)
list(APPEND RAC_ENGINE_OPT_IN_MODULES safe_start)
set(RAC_ENGINE_NEEDS_safe_start crash glyphs platform)
set(RAC_ENGINE_NEEDS_io platform)
list(APPEND RAC_ENGINE_OPT_IN_MODULES games)
set(RAC_ENGINE_NEEDS_games platform io)
list(APPEND RAC_ENGINE_OPT_IN_MODULES borrow)
set(RAC_ENGINE_NEEDS_borrow platform io games formats content)
set(RAC_ENGINE_NEEDS_profiler platform)
set(RAC_ENGINE_NEEDS_jobs profiler)
set(RAC_ENGINE_NEEDS_profiler_view profiler platform)  # (and the game's imgui target)
set(RAC_ENGINE_NEEDS_vk_safety platform)
set(RAC_ENGINE_NEEDS_vk profiler vk_safety)
set(RAC_ENGINE_NEEDS_verify platform)
list(APPEND RAC_ENGINE_OPT_IN_MODULES kept)
set(RAC_ENGINE_NEEDS_kept platform)
set(RAC_ENGINE_NEEDS_ps2 platform)
if(RAC_KNOB_EE_SESSION)  # (rac1's ee_memory: rac::verify's guard)
    list(APPEND RAC_ENGINE_NEEDS_ps2 verify)
endif()
if(RAC_GAME_PS2_GROUPS MATCHES "(^|[; \t\n])world($|[; \t\n])")  # (the world asset's types)
    list(APPEND RAC_ENGINE_NEEDS_ps2 formats)
endif()
set(RAC_ENGINE_NEEDS_level scene formats)
set(RAC_ENGINE_NEEDS_math ps2)
set(RAC_ENGINE_NEEDS_anim ps2 math)
set(RAC_ENGINE_NEEDS_collision ps2 math)
set(RAC_ENGINE_NEEDS_moby ps2 math)
set(RAC_ENGINE_NEEDS_logic ps2)
set(RAC_ENGINE_NEEDS_gs_gpu gs look)  # (look: the occlusion's modes and tuning, rac/look/params.h)
if(RAC_KNOB_GS_GPU_PROFILER)  # (src/rac/gs_gpu/CMakeLists.txt)
    list(APPEND RAC_ENGINE_NEEDS_gs_gpu profiler)
endif()
# (a ps2 group's form may need other modules: the names in its forms/<group>/<form>/needs.txt, src/rac/ps2/CMakeLists.txt)
string(REGEX MATCHALL "[a-z0-9_]+=[a-z0-9_]+" _rac_ps2_forms "${RAC_GAME_PS2_GROUPS}")
foreach(_rac_e IN LISTS _rac_ps2_forms)
    string(REPLACE "=" "/" _rac_e "${_rac_e}")
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/rac/ps2/forms/${_rac_e}/needs.txt)
        file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/src/rac/ps2/forms/${_rac_e}/needs.txt _rac_n REGEX "^[a-z0-9_]+$")
        list(APPEND RAC_ENGINE_NEEDS_ps2 ${_rac_n})
    endif()
endforeach()
set(RAC_ENGINE_NEEDS_input platform)
set(RAC_ENGINE_NEEDS_ps2_card platform)
set(RAC_ENGINE_NEEDS_control pad)
set(RAC_ENGINE_NEEDS_settings platform)
set(RAC_ENGINE_NEEDS_progress platform)
set(RAC_ENGINE_NEEDS_mods platform content)
set(RAC_ENGINE_NEEDS_content platform)  # (cook_tools: run_quiet, python_program)
rac_engine_choose_modules(RAC_ENGINE_CHOSEN)
rac_engine_check_float_options(${RAC_ENGINE_CHOSEN})
foreach(_rac_m IN LISTS RAC_ENGINE_CHOSEN)
    if(_rac_m STREQUAL "vk_safety")
        add_subdirectory(src/rac/vk/safety)
    elseif(_rac_m STREQUAL "profiler_view")
        add_subdirectory(src/rac/profiler/view)
    elseif(_rac_m STREQUAL "vk_gpu_device")
        add_subdirectory(src/rac/vk/gpu_device)
    elseif(_rac_m STREQUAL "d3d12_gpu_device")
        add_subdirectory(src/rac/d3d12)
    else()
        add_subdirectory(src/rac/${_rac_m})
    endif()
endforeach()

message(STATUS "rac-engine ${PROJECT_VERSION} (API ${RAC_ENGINE_API}) for ${RAC_GAME_NAME} (game ${RAC_GAME_ID}, env ${RAC_GAME_ENV_PREFIX}*): ${RAC_ENGINE_CHOSEN}")

if(TARGET rac_texture_packs)
    foreach(consumer mods level gs gs_gpu ps2 vk d3d12_gpu_device)
        if(TARGET rac_${consumer})
            target_link_libraries(rac_${consumer} PRIVATE rac::texture_packs)
            target_compile_definitions(rac_${consumer} PRIVATE RAC_TEXTURE_PACKS=1)
        endif()
    endforeach()
endif()
