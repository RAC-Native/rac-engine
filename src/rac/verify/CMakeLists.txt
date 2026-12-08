# src/rac/verify: the verification base the games share (stage A3, docs/DESIGN.md section 7), namespace rac::verify:
#   rac/verify/trace.{h,cpp}   the behaviour trace's file, R1BT v1 (env by RAC_ENV: BEHAV_TRACE). The recorder, which knows where a
#                              game keeps each field, is the game's; its header word RAC_GAME_TRACE_ID (default RAC_GAME_ID)
#   rac/verify/guard.{h,cpp}   the bridge guard's core and its census, R1BGUARD (env: BRIDGE_GUARD, BRIDGE_RANGES, BRIDGE_VERBOSE). The
#                              range sets, the level map and the accessors' names are the game's (GuardGame)
# Their tools: tools/behav_trace/verify_trace.py (with the R1BD digests), tools/bridge/guard_report.py.
rac_engine_add_module(verify SOURCES trace.cpp guard.cpp PRIVATE_DEPS rac::core rac::platform)
