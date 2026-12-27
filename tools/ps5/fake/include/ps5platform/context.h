#pragma once
// (the registers of a stopped thread by the console's names)
#include <signal.h>
#include <ucontext.h>
#if defined(__aarch64__)
#define mc_rip pc
#define mc_rsp sp
#define mc_rbp regs[29]
#else
#define mc_rip gregs[REG_RIP]
#define mc_rsp gregs[REG_RSP]
#define mc_rbp gregs[REG_RBP]
#endif
