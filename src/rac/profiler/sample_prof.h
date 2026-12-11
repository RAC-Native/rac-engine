// A sampling profiler for one thread (see sample_prof.cpp): <prefix>SAMPLE_PROF=<file>, <prefix>SAMPLE_THREAD=<name>,
// <prefix>SAMPLE_FROM=<vsync>.
#pragma once

namespace rac::prof {

// (prof::thread_name's) a thread named: sampled when it is the one asked for
void sample_thread_named(const char* name);

}  // namespace rac::prof
