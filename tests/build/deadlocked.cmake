# Deadlocked's description as the engine expects it (deadlocked-native-game 8fb60ae, paused, not attached; read only). Its
# values: its prefix DL_ (DESIGN.md 11.4; the port reads DL_* already), its namespace dl (dl::render ...), its compile options
# (CMakeLists.txt:21), SDL3 with Vulkan (tests/build NO_GL=ON: no GLFW, OpenGL or Dear ImGui), and its split screen: two
# players in co-op, up to four locally (online.md section 4; its docs/analysis.md "local split-screen co-op and multiplayer").
# The knobs are proposals (Deadlocked runs none of the engine's code yet): rac2's for the coroutine and the thread list
# (Deadlocked's host is rac2's, SDL3 + Vulkan), rac3's elsewhere. Its own attachment decides them.
set(RAC_GAME_ID 4)
set(RAC_GAME_NAME deadlocked)
set(RAC_GAME_APP_NAME deadlocked-native)
set(RAC_GAME_ENV_PREFIX DL_)
set(RAC_GAME_NAMESPACE dl)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_REQUIRED_OPTIONS -frounding-math -ffp-contract=off -fno-strict-aliasing)
set(RAC_GAME_RENDERER_ROW "Options > Graphics > Renderer")
set(RAC_GAME_PROFILER_ZONES ${CMAKE_CURRENT_LIST_DIR}/../profiler_replay/rac2/rac_game/profiler_zones.def)  # (rac2's: the host it shares)
set(RAC_GAME_MAX_VIEWS 4)
set(RAC_GAME_MAX_PLAYERS 4)
if(NOT DEFINED RAC_GAME_MODULES)
    set(RAC_GAME_MODULES io platform pad profiler jobs vk)
endif()
set(RAC_KNOB_COROUTINE 1)
set(RAC_KNOB_COROUTINE_WIN32 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_KNOB_FIBERS 1)
set(RAC_KNOB_THREAD_NAMES 1)
set(RAC_KNOB_JOBS_ONE_CALLER 0)
set(RAC_KNOB_VK_RAY_TRACING 0)
