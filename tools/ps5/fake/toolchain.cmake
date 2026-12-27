# The PS5's build of a game, for this Linux computer (README.md): the console's own code (__PROSPERO__) and the layer under the games
# (../title), its functions from sce.c. The programs run under sandbox.c alone (run.py).
set(PROSPERO 1)
set(RAC_PS5_FAKE 1)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_FLAGS_INIT "-D__PROSPERO__=1 -U__linux__ -I${CMAKE_CURRENT_LIST_DIR}/include -fno-omit-frame-pointer -femulated-tls")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_C_FLAGS_INIT}")
set(CMAKE_SKIP_RPATH ON)
set(CMAKE_CXX_LINK_EXECUTABLE "/bin/bash \"${CMAKE_CURRENT_LIST_DIR}/link.sh\" <TARGET> <OBJECTS> <LINK_LIBRARIES>")
set(CMAKE_C_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")
