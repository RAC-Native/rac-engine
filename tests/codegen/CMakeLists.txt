# tests/codegen: tools/codegen's translators against the interpreters, on programs made up here (no game data): mips2cpp.py's C++ and the
# R5900 interpreter (mips_programs.py), vu2cpp.py's, exact and fast, and the VUs' with each game's rules (vu_programs.py):
#   cmake -S tests/codegen -B <build dir> && cmake --build <build dir> && ctest --test-dir <build dir>
# Other programs, or more (cycles' take seconds each to compile): -DCODEGEN_SEED=<n> -DMIPS_PROGRAMS=<n> -DVU_PROGRAMS=<n>.
cmake_minimum_required(VERSION 3.24)
project(rac-engine-codegen-test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-frounding-math -ffp-contract=off -fno-strict-aliasing
    -fwrapv)  # (MADD's sum may wrap, in the interpreter and in the generated C++: without it UBSan stops there)
set(CODEGEN_SEED 1 CACHE STRING "which programs")
set(MIPS_PROGRAMS 80 CACHE STRING "how many")
set(VU_PROGRAMS 12 CACHE STRING "how many, for each of the three rules")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(RAC_GAME_ID 3)
set(RAC_GAME_NAME codegentest)
set(RAC_GAME_APP_NAME codegentest)
set(RAC_GAME_ENV_PREFIX RAC3_)
set(RAC_GAME_NAMESPACE rac3)
set(RAC_GAME_ENGINE_API 0)
set(RAC_GAME_MODULES ps2)
set(RAC_KNOB_COROUTINE 0)
set(RAC_KNOB_WIN32_THREAD_LIST 0)
set(RAC_GAME_PS2_GROUPS ee_memory ee_interp vu_interp vu0 xgkick)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. engine)

set(TOOLS ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/codegen)
add_custom_command(OUTPUT programs.cpp
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/mips_programs.py programs.cpp ${MIPS_PROGRAMS} ${CODEGEN_SEED}
    DEPENDS mips_programs.py ${TOOLS}/mips2cpp.py ${TOOLS}/r5900dis.py ${TOOLS}/regflow.py VERBATIM)

enable_testing()
add_executable(mips_test mips_test.cpp ${CMAKE_CURRENT_BINARY_DIR}/programs.cpp)
target_compile_options(mips_test PRIVATE $<$<CXX_COMPILER_ID:Clang>:-Wno-tautological-compare>)  # (beq t4,t4)
target_include_directories(mips_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../../src/rac/ps2/forms/ee_hw/rac3)
target_link_libraries(mips_test PRIVATE rac::ps2)
add_test(NAME mips COMMAND mips_test)

# (an interpreter apart for each: the engine's library has one)
set(PS2 ${CMAKE_CURRENT_SOURCE_DIR}/../../src/rac/ps2)
set(plain RAC_KNOB_VU_INTERP=0)
set(stalls RAC_KNOB_VU_INTERP=0 RAC_KNOB_VU_OPERAND_STALLS=1)          # Deadlocked's
set(cycles RAC_KNOB_VU_INTERP=1 RAC_PS2_VU_FMAC_STALLS=1)              # RAC2's
foreach(form plain stalls cycles)
    add_custom_command(OUTPUT vu_${form}.cpp
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/vu_programs.py vu_${form}.cpp ${form} ${VU_PROGRAMS} ${CODEGEN_SEED}
        DEPENDS vu_programs.py ${TOOLS}/vu2cpp.py ${TOOLS}/vu2cpp_fast.py ${TOOLS}/vu_timing.py VERBATIM)
    add_executable(vu_${form}_test vu_test.cpp ${CMAKE_CURRENT_BINARY_DIR}/vu_${form}.cpp ${PS2}/vu_interpreter.cpp ${PS2}/vu_xgkick.cpp)
    target_include_directories(vu_${form}_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PS2}/../..
        ${CMAKE_CURRENT_BINARY_DIR}/engine/generated)
    target_compile_definitions(vu_${form}_test PRIVATE RAC_PS2_NS=vu_${form} RAC_PS2_ENV_PREFIX="RAC3_" ${${form}})
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/vu_${form}.cpp PROPERTIES COMPILE_OPTIONS "-O1;-fno-sanitize=all")  # (minutes otherwise)
    add_test(NAME vu_${form} COMMAND vu_${form}_test)
endforeach()

file(GLOB python_tests RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS test_*.py)
foreach(p ${python_tests})
    string(REPLACE .py "" t ${p})
    add_test(NAME ${t} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/${t}.py)
endforeach()
