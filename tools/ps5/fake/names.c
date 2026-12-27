// tools/ps5/fake/names.c: the names this computer's C library gives besides the console's (fopen64 is fopen...), and the calls that on
// the console are the payload SDK's, made of open and so with ps5_paths.c's paths
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

FILE *__wrap_fopen(const char *path, const char *mode);
FILE *__wrap_freopen(const char *path, const char *mode, FILE *f);
int __wrap_stat(const char *path, struct stat *s);
int __wrap_lstat(const char *path, struct stat *s);
int __wrap_truncate(const char *path, off_t n);
int __wrap_open(const char *path, int flags, ...);
FILE *__wrap_fopen64(const char *path, const char *mode) { return __wrap_fopen(path, mode); }
FILE *__wrap_freopen64(const char *path, const char *mode, FILE *f) { return __wrap_freopen(path, mode, f); }
int __wrap_stat64(const char *path, struct stat *s) { return __wrap_stat(path, s); }
int __wrap_lstat64(const char *path, struct stat *s) { return __wrap_lstat(path, s); }
int __wrap_truncate64(const char *path, off_t n) { return __wrap_truncate(path, n); }
int __wrap_open64(const char *path, int flags, ...)
{
    va_list a;
    va_start(a, flags);
    const int mode = flags & O_CREAT ? va_arg(a, int) : 0;
    va_end(a);
    return __wrap_open(path, flags, mode);
}
DIR *__wrap_opendir(const char *path)
{
    const int fd = __wrap_open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return NULL;
    DIR *const d = fdopendir(fd);
    if (d == NULL) close(fd);
    return d;
}
int __real_openat(int at, const char *path, int flags, ...);
int __wrap_openat(int at, const char *path, int flags, ...)
{
    va_list a;
    va_start(a, flags);
    const int mode = flags & O_CREAT ? va_arg(a, int) : 0;
    va_end(a);
    return at == AT_FDCWD ? __wrap_open(path, flags, mode) : __real_openat(at, path, flags, mode);
}
int __wrap_openat64(int at, const char *path, int flags, ...)
{
    va_list a;
    va_start(a, flags);
    const int mode = flags & O_CREAT ? va_arg(a, int) : 0;
    va_end(a);
    return __wrap_openat(at, path, flags, mode);
}
