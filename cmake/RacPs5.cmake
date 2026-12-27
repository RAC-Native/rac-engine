# RacPs5.cmake: a game that uses GLFW, volk and miniaudio, built as a program of the launcher's PS5 app (tools/ps5/title/build.sh).
# rac_ps5_libraries(): in place of the game's own targets glfw, volk, miniaudio_headers and OpenGL::GL, after its dependencies were
# fetched (glfw_SOURCE_DIR, volk_SOURCE_DIR, vulkan_headers_SOURCE_DIR). rac_ps5_app(<the game's target> <id> <the variables' prefix>).
set(RAC_PS5_TITLE_DIR ${CMAKE_CURRENT_LIST_DIR}/../tools/ps5/title)

macro(rac_ps5_libraries)
    add_library(volk STATIC ${volk_SOURCE_DIR}/volk.c)
    target_include_directories(volk SYSTEM PUBLIC ${volk_SOURCE_DIR} ${vulkan_headers_SOURCE_DIR}/include)
    target_compile_definitions(volk PUBLIC VK_NO_PROTOTYPES)
    add_library(glfw STATIC ${RAC_PS5_TITLE_DIR}/ps5_glfw.c)
    set_source_files_properties(${RAC_PS5_TITLE_DIR}/ps5_glfw.c PROPERTIES COMPILE_OPTIONS "-w;-std=gnu11")
    target_include_directories(glfw SYSTEM PUBLIC ${glfw_SOURCE_DIR}/include PRIVATE ${vulkan_headers_SOURCE_DIR}/include)
    target_compile_definitions(glfw PUBLIC GLFW_INCLUDE_NONE PRIVATE VK_NO_PROTOTYPES $<$<BOOL:${RAC_PS5_FAKE}>:RAC_PS5_WIDTH=640 RAC_PS5_HEIGHT=360>)
    add_library(miniaudio_headers INTERFACE)
    target_include_directories(miniaudio_headers SYSTEM INTERFACE ${RAC_PS5_TITLE_DIR}/include)
endmacro()

function(rac_ps5_app target id prefix)
    add_library(${target}_ps5_start OBJECT ${RAC_PS5_TITLE_DIR}/ps5_game.cpp)
    target_compile_definitions(${target}_ps5_start PRIVATE RAC_PS5_GAME="${id}" RAC_PS5_ENV="${prefix}")
    target_link_libraries(${target} PRIVATE ${target}_ps5_start)
    target_compile_definitions(${target} PRIVATE main=rac_game_main)
    if(NOT RAC_PS5_FAKE)  # (tools/ps5/fake: its link.sh does this one, the C++ library's headers there undo it)
        target_compile_definitions(${target} PRIVATE _Exit=rac_ps5_leave)
    endif()
endfunction()
