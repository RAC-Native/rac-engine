// tools/ps5/fake/once.cpp: std::call_once's two variables, by the emulated thread_local as the rest of the program (libstdc++'s own
// are the system's kind)
#include <mutex>
namespace std {
__thread void* __once_callable;
__thread void (*__once_call)();
extern "C" void __once_proxy() { __once_call(); }
}  // namespace std
