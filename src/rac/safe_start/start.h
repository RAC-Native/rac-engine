#pragma once
// rac/safe_start/start.h: whether a start asks, for the windows that show the question (ask_glfw.h)
#include <rac/crash/crash.h>
#include <rac/safe_start/question.h>

namespace rac::safe_start {

enum class First { kNormal, kSafe, kAsk };
// By how the last run ended (crash::last_run()) and by <PREFIX>SAFE_MODE: 0 never asks (a run with nobody there; so does
// CRASH_MESSAGE=0), 1 safe mode at once, ask the question whatever happened
First first(crash::LastRun last);
// The question answered, or not `shown` (no window for it: a normal start). The log's line, and a question left open kept for the next start
Answer answered(crash::LastRun last, bool shown, Answer answer);

}  // namespace rac::safe_start
