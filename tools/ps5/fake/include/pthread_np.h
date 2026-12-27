#pragma once
// (the PS5's names, FreeBSD's, on Linux)
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>
static inline int pthread_getthreadid_np(void) { return (int)syscall(SYS_gettid); }
static inline void pthread_set_name_np(pthread_t t, const char *name)
{
    char n[16];
    int i = 0;
    for (; i < 15 && name[i] != 0; ++i) n[i] = name[i];
    n[i] = 0;
    pthread_setname_np(t, n);
}
