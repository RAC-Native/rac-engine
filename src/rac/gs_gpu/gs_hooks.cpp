#include <rac/gs_gpu/gs_hooks.h>

namespace rac::gs_gpu {

namespace {
Hooks g_null;
Hooks* g_hooks = &g_null;
}  // namespace

void set_hooks(Hooks* h) { g_hooks = h != nullptr ? h : &g_null; }
Hooks& hooks() { return *g_hooks; }

}  // namespace rac::gs_gpu
