// tests/bug_fixes/bug_fixes_test.cpp: rac/settings/bug_fixes.h (docs/bug-fixes.md).
#include <atomic>
#include <cstdlib>
#include <string>
#include <thread>

#include "check.h"
#include "rac/settings/bug_fixes.h"

using namespace rac::settings;

namespace {
constexpr BugFix kFixes[] = {
    {1, "bugfix_first", "First", "The first one."},
    {2, "bugfix_second", "Second", "The second one."},
    {5, "bugfix_far", "Far", "A number apart (3 and 4 were taken out)."},
    {63, "bugfix_last", "Last", "The last number there is."},
};
constexpr const char* kEnv = "RAC9_BUG_FIXES";

void env(const char* value) {
#ifdef _WIN32
    // (an empty value takes a variable out here: the empty case is the other systems')
    _putenv_s(kEnv, value != nullptr ? value : "");
#else
    if (value != nullptr) setenv(kEnv, value, 1);
    else unsetenv(kEnv);
#endif
}

// the fixes on, as a text: "1 5 "
std::string on(const BugFixes& f) {
    std::string s;
    for (int n = -1; n <= 70; ++n)
        if (f.on(n)) s += std::to_string(n) + " ";
    return s;
}
}  // namespace

int main() {
    env(nullptr);
    {  // everything off at first; a row chosen applies once the rows do
        BugFixes f(kFixes, kEnv);
        CHECK(f.count() == 4 && f[2].number == 5);
        CHECK(on(f).empty());
        f.set(5, true);
        CHECK(f.row(5) && on(f).empty());
        f.enable(true);
        CHECK(on(f) == "5 ");
        f.set(63, true);
        f.set(5, false);
        CHECK(on(f) == "63 ");
        f.enable(false);
        CHECK(f.row(63) && on(f).empty());
    }
    {  // numbers that are no fix's
        BugFixes f(kFixes, kEnv);
        f.enable(true);
        for (const int n : {-1, 0, 3, 4, 62, 64, 1000}) f.set(n, true);
        CHECK(on(f).empty() && !f.row(3) && !f.row(64) && !f.row(0));
    }
    {  // the file's lines: ours read, the others left to the caller; written back the same
        BugFixes f(kFixes, kEnv);
        f.enable(true);
        CHECK(f.read("bugfix_second", "1") && f.read("bugfix_far", "0"));
        CHECK(!f.read("bugfix_", "1") && !f.read("vsync", "1") && !f.read("bugfix_unknown", "1"));
        CHECK(on(f) == "2 ");
        CHECK(f.text() == "bugfix_first 0\nbugfix_second 1\nbugfix_far 0\nbugfix_last 0\n");
        CHECK(f.read("bugfix_second", "yes") && on(f).empty());
    }
    {  // the override: over the rows, applied or not
        env("5,1");
        BugFixes f(kFixes, kEnv);
        CHECK(on(f) == "1 5 ");
        f.enable(true);
        f.set(2, true);
        CHECK(on(f) == "1 5 " && f.row(2));
        CHECK(f.text() == "bugfix_first 0\nbugfix_second 1\nbugfix_far 0\nbugfix_last 0\n");  // (never written to the file)
    }
    {
        env("all");
        BugFixes f(kFixes, kEnv);
        CHECK(on(f) == "1 2 5 63 ");
    }
    {
        env("none");
        BugFixes f(kFixes, kEnv);
        f.enable(true);
        f.set(1, true);
        CHECK(on(f).empty());
    }
    {  // what is no fix is said and left out, the rest kept
        env("3,2,x,64,99999999999999999999,-1,,1x");
        BugFixes f(kFixes, kEnv);
        CHECK(on(f) == "2 ");
    }
#ifndef _WIN32
    {
        env("");
        BugFixes f(kFixes, kEnv);
        f.enable(true);
        f.set(1, true);
        CHECK(on(f).empty());
    }
#endif
    env(nullptr);
    {  // two rows set while a third thread asks: no write lost
        BugFixes f(kFixes, kEnv);
        f.enable(true);
        std::atomic<bool> stop{false};
        std::thread game([&] { while (!stop) (void)f.on(1); });
        std::thread a([&] { for (int i = 0; i < 20001; ++i) f.set(1, i % 2 == 0); });
        std::thread b([&] { for (int i = 0; i < 20001; ++i) f.set(63, i % 2 == 0); });
        a.join();
        b.join();
        stop = true;
        game.join();
        CHECK(on(f) == "1 63 ");
    }
    return finish("bug_fixes");
}
