#pragma once
// rac/crash/crash.h - what the player is told when the game crashes (docs/crash-reports.md).
//
// A crash (an access violation, an abort, an exception nobody caught) writes a report, a text file in the player's data folder
// (<data>/crash-reports/<game>-crash-<date>-<time>.txt), then the process ends as it would have: nothing of the game runs any
// more, so nothing touches the saves. The game's own program, started again for this alone, puts the functions' names in the
// report and shows a message that says where the file is. The report holds nothing personal (the user's name in a path is
// replaced) and is never sent anywhere.
//
//   int main(int argc, char** argv) {
//       rac::crash::Options o;
//       o.title = "Ratchet & Clank: Going Commando";
//       o.version = "0.2.1";
//       if (rac::crash::start(o)) return 0;   // first thing: true in the process that only shows the message
//       ...
//       rac::crash::set(rac::crash::Field::kGpu, name);   // whenever it is known, or changes
//       rac::crash::set_level(level);
//       ...
//       rac::crash::closing();   // the game is over: a crash from here on is written, not shown
#include <filesystem>
#include <string>

namespace rac::crash {

struct Options {
    const char* title = "";       // the game's name, the message's title
    const char* version = "";     // the game's
    const char* report_url = "";  // where a player may send the file; empty: the message does not say
    bool message = true;          // false: the report alone (a test's run, with nobody there to close a window)
    // Called once when the game crashes, after the report's first lines are written and before its call stack; on the crashed
    // thread or on another. The process may be in any state: system calls only (a window hidden, a debugger attached).
    void (*on_crash)() = nullptr;
};

// The handlers installed, for the whole process. True: this process was started by a crashed one to show its message, which is
// done: main returns at once. Not under a sanitizer, whose own reports are better.
bool start(const Options& o);

// At the start of a thread of the game's (never needed on the main one, harmless again): a stack overflow of that thread is reported too.
void thread_start();

// What the report says of the game's state. Any thread, any time; cheap enough for each frame. Cut at 127 bytes.
enum class Field { kRenderer, kGpu, kDriver, kDisc, kState, kCount };
void set(Field f, const char* text);
void set_level(int level);  // (-1: none)

// Why the game is about to end itself with abort(): the report's first line, instead of the signal's name alone.
void reason(const char* text);

// The graphics driver stopped the graphics card (VK_ERROR_DEVICE_LOST) and nothing can be drawn any more: the game ends here like
// a crash, instead of staying a frozen picture, and the message says what to do about the driver. `where`: the call that said so.
[[noreturn]] void device_lost(const char* where);

// The game ends normally from here: the player asked for it (the window's close, Alt+F4, the menu's Exit), or main is about to
// return. Called when the end is asked for, not when it is done: a crash or a hang on the way out is then no crash of the game's.
void closing();

// ---- the run before this one (docs/crash-reports.md, "The next start") ----

enum class LastRun {
    kClosed,   // it ended normally, or there was none
    kCrashed,  // it crashed: the handlers saw it, or the graphics driver stopped the card
    kStopped,  // it ended without a word: killed while it hung, a crash no handler sees, the computer switched off
};
// How it ended, once, after start(): asked again it is kClosed. From here this run is noted too, until closing(), exit(), main's
// return, or an end asked for by the system (SIGTERM, SIGINT, SIGHUP; on Windows a console closed, a log off, a shutdown). Two
// windows of the game at once are two runs. Not called: nothing is noted (a test's run, a command's).
LastRun last_run();
// Around a question about it (rac/safe_start): a run that crashes while it asks is not asked about again
void asking(bool on);
// The question was left without an answer, the game is not started: the next start asks it again
void not_answered(LastRun last);

// A report written now, for an error the game itself found (the graphics driver stopped): the file, empty when it could not be
// written. The game goes on; no message is shown.
std::filesystem::path report(const char* why);

}  // namespace rac::crash
