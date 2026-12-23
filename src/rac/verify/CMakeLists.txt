# src/rac/verify: the verification base the games share (stage A3, docs/DESIGN.md section 7), namespace rac::verify:
#   rac/verify/trace.{h,cpp}   the behaviour trace's file, R1BT v1 (env by RAC_ENV: BEHAV_TRACE). The recorder, which knows where a
#                              game keeps each field, is the game's; its header word RAC_GAME_TRACE_ID (default RAC_GAME_ID)
#   rac/verify/guard.{h,cpp}   the bridge guard's core and its census, R1BGUARD (env: BRIDGE_GUARD, BRIDGE_RANGES, BRIDGE_VERBOSE). The
#                              range sets, the level map and the accessors' names are the game's (GuardGame)
# Their tools: tools/behav_trace/verify_trace.py (with the R1BD digests), tools/bridge/guard_report.py.
# The knobs, each with rac3's value when unset:
#   RAC_KNOB_GUARD_FULL    0 the guard's core (rac3); 1 with what rac1's has beyond it (guard.h, GuardExtra), and rac1's log lines
#   RAC_KNOB_TRACE_FLUSH   1 the trace flushed at its header and at each frame (rac3); 0 neither, and rac1's log lines
foreach(knob RAC_KNOB_GUARD_FULL RAC_KNOB_TRACE_FLUSH)
    if(DEFINED ${knob} AND NOT "${${knob}}" MATCHES "^[01]$")
        message(FATAL_ERROR "rac-engine: ${knob} is '${${knob}}' (0 or 1: src/rac/verify/CMakeLists.txt).")
    endif()
endforeach()
rac_engine_add_module(verify SOURCES trace.cpp guard.cpp PRIVATE_DEPS rac::core rac::platform)
