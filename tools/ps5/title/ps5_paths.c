// tools/ps5/title/ps5_paths.c: the current folder a PS5 app cannot have. chdir is refused to an app, and a path that does not start
// at the root is refused by every call that takes one, while the games name their files from their own folder ("assets/..."). link.sh
// gives the C library's functions these names (--wrap): such a path gets rac_ps5_dir (the game's folder, ps5_game.cpp's) in front.
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <utime.h>

extern const char rac_ps5_dir[];  // ("/app0/games/<id>", no slash at the end)

enum { kPath = 1024 };
static const char *full(const char *path, char *to)
{
    if (path == NULL || path[0] == '/' || path[0] == 0) return path;  // ("": the call's own error)
    while (path[0] == '.' && path[1] == '/') {
        path += 2;
        while (path[0] == '/') ++path;
    }
    if (path[0] == 0 || (path[0] == '.' && path[1] == 0)) return rac_ps5_dir;
    const int n = snprintf(to, kPath, "%s/%s", rac_ps5_dir, path);
    return n > 0 && n < kPath ? to : path;
}

#define ONE(type, name, more, given)                                  \
    type __real_##name(const char *path more);                        \
    type __wrap_##name(const char *path more)                         \
    {                                                                 \
        char p[kPath];                                                \
        return __real_##name(full(path, p) given);                    \
    }
#define C ,
#define NONE
ONE(FILE *, fopen, C const char *mode, C mode)
ONE(FILE *, freopen, C const char *mode C FILE *f, C mode C f)
ONE(int, stat, C struct stat *s, C s)
ONE(int, lstat, C struct stat *s, C s)
ONE(int, mkdir, C mode_t mode, C mode)
ONE(int, chmod, C mode_t mode, C mode)
ONE(int, truncate, C off_t n, C n)
ONE(int, utimes, C const struct timeval *t, C t)
ONE(int, utime, C const struct utimbuf *t, C t)
// (an app is refused this one: the path without its "." and "..", if it is there; a title has no links to follow)
char *__wrap_realpath(const char *path, char *to)
{
    char p[kPath], out[kPath];
    struct stat s;
    size_t n = 0;
    path = full(path, p);
    if (path == NULL || path[0] != '/') return errno = path == NULL ? EINVAL : ENOENT, (char *)NULL;
    while (*path != 0) {
        while (*path == '/') ++path;
        const char *const end = path + strcspn(path, "/");
        const size_t k = (size_t)(end - path);
        if (k == 2 && path[0] == '.' && path[1] == '.') {
            while (n > 0 && out[--n] != '/') {}
        } else if (k > 0 && !(k == 1 && path[0] == '.')) {
            if (n + k + 2 > sizeof out) return errno = ENAMETOOLONG, (char *)NULL;
            out[n++] = '/';
            memcpy(out + n, path, k);
            n += k;
        }
        path = end;
    }
    if (n == 0) out[n++] = '/';
    out[n] = 0;
    if (__real_stat(out, &s) != 0) return NULL;
    return to != NULL ? memcpy(to, out, n + 1) : strdup(out);
}
ONE(int, rmdir, NONE, NONE)
ONE(int, unlink, NONE, NONE)
ONE(int, remove, NONE, NONE)

int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...)
{
    char p[kPath];
    int mode = 0;
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        mode = va_arg(args, int);
        va_end(args);
    }
    return __real_open(full(path, p), flags, mode);
}
int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
    char p[kPath], q[kPath];
    return __real_rename(full(from, p), full(to, q));
}
char *__wrap_getcwd(char *to, size_t room)
{
    const size_t n = strlen(rac_ps5_dir) + 1;
    if (to == NULL) return strdup(rac_ps5_dir);
    if (room < n) {
        errno = ERANGE;
        return NULL;
    }
    return memcpy(to, rac_ps5_dir, n);
}
