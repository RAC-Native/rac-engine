# src/rac/jobs: the deterministic job pool (stage A2, docs/DESIGN.md section 7): rac/jobs/job_pool.{h,cpp}, namespace rac::jobs.
# From rac3-native-game 1805d9d. rac1's is the same apart from names, its workers not placed on cores (rac3's M39,
# platform::place_thread: docs/compat.md), and:
#   RAC_KNOB_JOBS_ONE_CALLER   0 none (rac3: one thread calls it), 1 rac1's mutex (two threads calling at once run one after the
#                              other)
# Env (RAC_ENV): JOBS (testing: the threads, 1 = all on the caller).
if(NOT DEFINED RAC_KNOB_JOBS_ONE_CALLER OR NOT "${RAC_KNOB_JOBS_ONE_CALLER}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: jobs needs RAC_KNOB_JOBS_ONE_CALLER (0 or 1, the game's current behaviour: src/rac/jobs/CMakeLists.txt).")
endif()
rac_engine_add_module(jobs SOURCES job_pool.cpp PRIVATE_DEPS rac::core rac::platform rac::profiler)
