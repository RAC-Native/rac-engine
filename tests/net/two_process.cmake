# tests/net/two_process.cmake: two rac-net-play processes (tools/net_play) play the toy game over real UDP on 127.0.0.1,
# a host and a guest started together, then their per-tick hash files are compared. Run by ctest (net_two_process_*):
#   cmake -DPLAY=<rac-net-play> -DMODE=lockstep|rollback -DPORT=<port> -DDIR=<scratch dir> -P two_process.cmake
# (execute_process with two COMMANDs starts both at once, the first's output piped to the second, which ignores it: each
# writes its own file with --out, and its log to its own file)
foreach(v PLAY MODE PORT DIR)
    if(NOT DEFINED ${v})
        message(FATAL_ERROR "two_process.cmake: -D${v}= is needed")
    endif()
endforeach()
file(MAKE_DIRECTORY ${DIR})
set(h ${DIR}/host_${MODE}.txt)
set(g ${DIR}/guest_${MODE}.txt)
file(REMOVE ${h} ${g})
execute_process(
    COMMAND ${PLAY} --local --host --port ${PORT} --players 2 --mode ${MODE} --ticks 300 --seed 11 --out ${h} --timeout 60
    COMMAND ${PLAY} --local --join 127.0.0.1:${PORT} --mode ${MODE} --ticks 300 --seed 22 --out ${g} --timeout 60
    RESULTS_VARIABLE results
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    TIMEOUT 90)
message(STATUS "results: ${results}\n${out}${err}")
foreach(r ${results})
    if(NOT r EQUAL 0)
        message(FATAL_ERROR "a process failed: ${results}")
    endif()
endforeach()
file(READ ${h} host_ticks)
file(READ ${g} guest_ticks)
string(LENGTH "${host_ticks}" n)
if(n EQUAL 0 OR NOT host_ticks STREQUAL guest_ticks)
    message(FATAL_ERROR "the two processes' simulations differ (${h}, ${g})")
endif()
string(REGEX MATCHALL "\n" lines "${host_ticks}")
list(LENGTH lines count)
message(STATUS "the same ${count} ticks in both processes (${MODE})")
