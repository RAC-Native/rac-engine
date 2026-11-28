# src/rac/platform: the operating system behind one interface (stage A1; docs/inventory.md "platform"). Empty for now.
# The union of rac1's (asm coroutine, memory_reserve / commit, write_file_replace, set_environment) and rac3's (set_thread_name)
# platform.h, the coroutine chosen by RAC_KNOB_COROUTINE (0 ucontext: rac3, 1 the asm switch: rac1); the app directory name from
# RAC_GAME_APP_NAME.
# rac_engine_add_module(platform SOURCES platform_posix.cpp (or platform_win32.cpp) DEPS rac::core)
