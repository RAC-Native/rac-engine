# src/rac/crash: what the player is told when the game crashes (docs/crash-reports.md), <rac/crash/crash.h>, namespace rac::crash:
# a report in a file of the player's data folder and a message that says where it is; how the run before this one ended (last_run.cpp). Opt-in; nothing is installed until the
# game calls start(). Env (RAC_ENV): CRASH_MESSAGE, CRASH_DIR, CRASH_TEST; CRASH_FILE is its own, between the game and the message's process.
if(CMAKE_SYSTEM_NAME STREQUAL "CafeOS")
    rac_engine_add_module(crash SOURCES crash_none.cpp PRIVATE_DEPS rac::core)  # (the Wii U: its own system reports a crash)
elseif(WIN32)
    rac_engine_add_module(crash SOURCES crash.cpp crash_win32.cpp symbols.cpp message.cpp last_run.cpp PRIVATE_DEPS rac::core rac::platform shell32 psapi user32)
else()
    rac_engine_add_module(crash SOURCES crash.cpp crash_posix.cpp symbols.cpp message.cpp last_run.cpp PRIVATE_DEPS rac::core rac::platform)
endif()
