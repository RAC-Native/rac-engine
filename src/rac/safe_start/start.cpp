#include <rac/core/env.h>
#include <rac/safe_start/start.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac::safe_start {
namespace {
bool is(const char* name, const char* value) {
    const char* v = std::getenv(name);
    return v != nullptr && std::strcmp(v, value) == 0;
}
const char* how(crash::LastRun last) {
    return last == crash::LastRun::kCrashed ? "the last run crashed" : last == crash::LastRun::kStopped ? "the last run was cut off" : "the last run ended well";
}
}  // namespace

First first(crash::LastRun last) {
    if (is(RAC_ENV("SAFE_MODE"), "1")) {
        std::printf("[start] safe mode, by " RAC_ENV("SAFE_MODE") "\n");
        return First::kSafe;
    }
    if (is(RAC_ENV("SAFE_MODE"), "ask")) return First::kAsk;
    if (last == crash::LastRun::kClosed) return First::kNormal;
    if (!is(RAC_ENV("SAFE_MODE"), "0") && !is(RAC_ENV("CRASH_MESSAGE"), "0")) return First::kAsk;
    std::printf("[start] %s: not asked about\n", how(last));
    return First::kNormal;
}

Answer answered(crash::LastRun last, bool shown, Answer answer) {
    std::printf("[start] %s: %s\n", how(last),
                !shown ? "no window to ask in, started normally" : answer == Answer::kSafe ? "safe mode chosen" : answer == Answer::kNormal ? "started normally" : "closed without an answer");
    std::fflush(stdout);
    if (!shown) return Answer::kNormal;
    if (answer == Answer::kLeft) crash::not_answered(last);
    return answer;
}

}  // namespace rac::safe_start
