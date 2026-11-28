# src/rac/jobs: the deterministic job pool (stage A2). Empty for now.
# rac1's one-caller mutex behind RAC_KNOB_JOBS_ONE_CALLER (0 none: rac3, 1 the mutex: rac1) until both games run it.
# rac_engine_add_module(jobs SOURCES job_pool.cpp DEPS rac::profiler)
