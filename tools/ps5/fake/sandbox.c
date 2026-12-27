// tools/ps5/fake/sandbox.c: what a PS5 app may not do, for a program built with fake.cmake: a library loaded before the C library
// (LD_PRELOAD, run.py). Only the program's own calls are judged; the drivers' and the C library's go on as they are.
//
// Found on the console (FW 14.40, an app of ShadowMountPlus's), each the cause of a fault that the PC had not shown:
//   - a path that does not start at the root is refused, by every call that takes one (EINVAL); chdir too (EPERM);
//   - the real path of a file is not told (realpath: std::filesystem's canonical and relative);
//   - no other program, no link, no temporary name;
//   - about 400 MB of mmap's memory, the program included (the heap has gigabytes), and MADV_DONTNEED does not clear a page;
//   - a write to a file takes about 0.7 ms: a log written character by character stops the picture.
// The app sees /app0 alone: here the folder PS5_FAKE_ROOT. Any other path is not there.
//
// PS5_FAKE_REPORT: the file with every refusal, a line each: "refused <call> <path>"; run.py tells the ones that are known.
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

static uintptr_t g_from, g_to;  // (the program's code)
static char g_root[512];
static int g_report = -1;

static int first_object(struct dl_phdr_info *i, size_t size, void *unused)
{
    (void)size, (void)unused;
    for (int k = 0; k < i->dlpi_phnum; ++k)
        if (i->dlpi_phdr[k].p_type == PT_LOAD && (i->dlpi_phdr[k].p_flags & PF_X)) {
            g_from = i->dlpi_addr + i->dlpi_phdr[k].p_vaddr;
            g_to = g_from + i->dlpi_phdr[k].p_memsz;
        }
    return 1;
}
#define REAL(name) ({ static __typeof__(&name) f; if (f == NULL) f = (__typeof__(&name))dlsym(RTLD_NEXT, #name); f; })
#define OURS (g_root[0] != 0 && (uintptr_t)__builtin_return_address(0) >= g_from && (uintptr_t)__builtin_return_address(0) < g_to)

__attribute__((constructor)) static void start(void)
{
    const char *root = getenv("PS5_FAKE_ROOT"), *report = getenv("PS5_FAKE_REPORT");
    dl_iterate_phdr(first_object, NULL);
    if (report != NULL) g_report = REAL(open)(report, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666);
    if (root != NULL) snprintf(g_root, sizeof g_root, "%s", root);
    unsetenv("LD_PRELOAD");  // (not for the programs others start)
}

// told once each
static void tell(const char *what, const char *call, const char *path)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static unsigned told[4096];
    char line[700];
    const int e = errno;
    const int n = snprintf(line, sizeof line, "%s %s %.600s\n", what, call, path != NULL ? path : "");
    unsigned h = 5381;
    for (int i = 0; i < n; ++i) h = h * 33 + (unsigned char)line[i];
    if (h == 0) h = 1;
    pthread_mutex_lock(&lock);
    unsigned at = h % 4096;
    while (told[at] != 0 && told[at] != h) at = (at + 1) % 4096;
    const int is_new = told[at] == 0;
    told[at] = h;
    pthread_mutex_unlock(&lock);
    if (is_new && g_report >= 0) (void)!REAL(write)(g_report, line, (size_t)n);
    errno = e;
}
static void slow(long us)
{
    const int e = errno;
    struct timespec t = {0, us * 1000};
    nanosleep(&t, NULL);
    errno = e;
}
// The path on this computer, or NULL (errno set) for one the console refuses
static const char *place(const char *call, const char *path, char *to, size_t room)
{
    if (path == NULL || path[0] == 0) return path;
    if (path[0] != '/') {
        tell("refused", call, path);
        errno = EINVAL;
        return NULL;
    }
    if (strncmp(path, "/app0", 5) == 0 && (path[5] == '/' || path[5] == 0)) {
        snprintf(to, room, "%s%s", g_root, path + 5);
        return to;
    }
    tell("not-there", call, path);
    errno = ENOENT;
    return NULL;
}

#define PATH_CALL(type, name, bad, params, args)           \
    type name params                                       \
    {                                                      \
        char p[1024];                                      \
        if (OURS && (path = place(#name, path, p, sizeof p)) == NULL) return bad; \
        return REAL(name) args;                            \
    }
PATH_CALL(FILE *, fopen, NULL, (const char *path, const char *mode), (path, mode))
PATH_CALL(FILE *, fopen64, NULL, (const char *path, const char *mode), (path, mode))
PATH_CALL(FILE *, freopen, NULL, (const char *path, const char *mode, FILE *f), (path, mode, f))
PATH_CALL(FILE *, freopen64, NULL, (const char *path, const char *mode, FILE *f), (path, mode, f))
PATH_CALL(int, stat, -1, (const char *path, struct stat *s), (path, s))
PATH_CALL(int, stat64, -1, (const char *path, struct stat64 *s), (path, s))
PATH_CALL(int, lstat, -1, (const char *path, struct stat *s), (path, s))
PATH_CALL(int, lstat64, -1, (const char *path, struct stat64 *s), (path, s))
PATH_CALL(int, mkdir, -1, (const char *path, mode_t m), (path, m))
PATH_CALL(int, rmdir, -1, (const char *path), (path))
PATH_CALL(int, unlink, -1, (const char *path), (path))
PATH_CALL(int, remove, -1, (const char *path), (path))
PATH_CALL(int, access, -1, (const char *path, int m), (path, m))
PATH_CALL(int, chmod, -1, (const char *path, mode_t m), (path, m))
PATH_CALL(int, truncate, -1, (const char *path, off_t n), (path, n))
PATH_CALL(int, truncate64, -1, (const char *path, off64_t n), (path, n))
PATH_CALL(int, utimes, -1, (const char *path, const struct timeval t[2]), (path, t))
PATH_CALL(int, utime, -1, (const char *path, const struct utimbuf *t), (path, t))
PATH_CALL(int, statvfs, -1, (const char *path, struct statvfs *s), (path, s))
PATH_CALL(int, statvfs64, -1, (const char *path, struct statvfs64 *s), (path, s))
PATH_CALL(DIR *, opendir, NULL, (const char *path), (path))

#define AT_CALL(type, name, params, args)                  \
    type name params                                       \
    {                                                      \
        char p[1024];                                      \
        if (OURS && (at == AT_FDCWD || path[0] == '/') && (path = place(#name, path, p, sizeof p)) == NULL) return -1; \
        return REAL(name) args;                            \
    }
AT_CALL(int, fstatat, (int at, const char *path, struct stat *s, int f), (at, path, s, f))
AT_CALL(int, fstatat64, (int at, const char *path, struct stat64 *s, int f), (at, path, s, f))
AT_CALL(int, unlinkat, (int at, const char *path, int f), (at, path, f))
AT_CALL(int, mkdirat, (int at, const char *path, mode_t m), (at, path, m))
AT_CALL(int, fchmodat, (int at, const char *path, mode_t m, int f), (at, path, m, f))
AT_CALL(int, faccessat, (int at, const char *path, int m, int f), (at, path, m, f))
AT_CALL(int, utimensat, (int at, const char *path, const struct timespec t[2], int f), (at, path, t, f))

#define OPEN(name)                                         \
    int name(const char *path, int flags, ...)             \
    {                                                      \
        char p[1024];                                      \
        va_list a;                                         \
        va_start(a, flags);                                \
        const int mode = flags & (O_CREAT | O_TMPFILE) ? va_arg(a, int) : 0; \
        va_end(a);                                         \
        if (OURS && (path = place(#name, path, p, sizeof p)) == NULL) return -1; \
        return REAL(name)(path, flags, mode);              \
    }
OPEN(open)
OPEN(open64)
#define OPENAT(name)                                       \
    int name(int at, const char *path, int flags, ...)     \
    {                                                      \
        char p[1024];                                      \
        va_list a;                                         \
        va_start(a, flags);                                \
        const int mode = flags & (O_CREAT | O_TMPFILE) ? va_arg(a, int) : 0; \
        va_end(a);                                         \
        if (OURS && (at == AT_FDCWD || path[0] == '/') && (path = place(#name, path, p, sizeof p)) == NULL) return -1; \
        return REAL(name)(at, path, flags, mode);          \
    }
OPENAT(openat)
OPENAT(openat64)
int rename(const char *from, const char *to)
{
    char p[1024], q[1024];
    if (OURS && ((from = place("rename", from, p, sizeof p)) == NULL || (to = place("rename", to, q, sizeof q)) == NULL)) return -1;
    return REAL(rename)(from, to);
}

#define REFUSED(type, name, bad, error, params, args, path) \
    type name params                                       \
    {                                                      \
        if (OURS) {                                        \
            tell("refused", #name, path);                  \
            errno = error;                                 \
            return bad;                                    \
        }                                                  \
        return REAL(name) args;                            \
    }
REFUSED(char *, realpath, NULL, EPERM, (const char *path, char *to), (path, to), path)
REFUSED(int, chdir, -1, EPERM, (const char *path), (path), path)
REFUSED(int, fchdir, -1, EPERM, (int fd), (fd), "")
char *getcwd(char *to, size_t n)
{
    if (!OURS) return REAL(getcwd)(to, n);
    tell("root", "getcwd", "an app's folder is none of its own: a path made with it is not there");
    if (to == NULL) return strdup("/");
    return n < 2 ? (errno = ERANGE, (char *)NULL) : strcpy(to, "/");
}
REFUSED(int, link, -1, ENOSYS, (const char *a, const char *b), (a, b), a)
REFUSED(int, symlink, -1, ENOSYS, (const char *a, const char *b), (a, b), b)
REFUSED(int, mkstemp, -1, ENOSYS, (char *t), (t), t)
REFUSED(pid_t, fork, -1, ENOSYS, (void), (), "")
REFUSED(int, system, -1, ENOSYS, (const char *c), (c), c)
REFUSED(FILE *, popen, NULL, ENOSYS, (const char *c, const char *m), (c, m), c)
ssize_t readlink(const char *path, char *to, size_t n)
{
    if (OURS) return errno = EINVAL, -1;  // (not a link, whatever it is)
    return REAL(readlink)(path, to, n);
}

// The writes, as slow as there; the C library's own streams written to by the program itself (each piece a write, the console's
// stderr has no buffer) are what ps5_log.c is for: told
ssize_t write(int fd, const void *b, size_t n)
{
    if (OURS) slow(700);
    return REAL(write)(fd, b, n);
}
int fsync(int fd)
{
    if (OURS) slow(2000);
    return REAL(fsync)(fd);
}
static void direct(const char *call, FILE *f)
{
    if (f != stderr && f != stdout) return;
    tell("slow", call, f == stderr ? "to stderr, not through the log's thread" : "to stdout, not through the log's thread");
    slow(700);
}
int vfprintf(FILE *f, const char *format, va_list a)
{
    if (OURS) direct("vfprintf", f);
    return REAL(vfprintf)(f, format, a);
}
size_t fwrite(const void *p, size_t s, size_t n, FILE *f)
{
    if (OURS) direct("fwrite", f);
    return REAL(fwrite)(p, s, n, f);
}
int fputs(const char *s, FILE *f)
{
    if (OURS) direct("fputs", f);
    return REAL(fputs)(s, f);
}

// mmap's memory
static long g_mapped, g_most;
static void *map(void *(*real)(void *, size_t, int, int, int, off_t), void *at, size_t n, int prot, int flags, int fd, off_t from)
{
    const long limit = 400L << 20, own = (long)(g_to - g_from), more = flags & MAP_FIXED ? 0 : (long)((n + 0x3fff) & ~(size_t)0x3fff);
    const long total = __atomic_add_fetch(&g_mapped, more, __ATOMIC_RELAXED);
    if (total + own > limit) {
        char s[96];
        snprintf(s, sizeof s, "%ld MB more, %ld MB in use: 400 there", more >> 20, (total - more + own) >> 20);
        tell("refused", "mmap", s);
        __atomic_sub_fetch(&g_mapped, more, __ATOMIC_RELAXED);
        errno = ENOMEM;
        return MAP_FAILED;
    }
    void *const p = real(at, n, prot, flags, fd, from);
    if (p == MAP_FAILED) __atomic_sub_fetch(&g_mapped, more, __ATOMIC_RELAXED);
    if (total > g_most) g_most = total;
    return p;
}
void *mmap(void *at, size_t n, int prot, int flags, int fd, off_t from)
{
    if (!OURS) return REAL(mmap)(at, n, prot, flags, fd, from);
    return map(REAL(mmap), at, n, prot, flags, fd, from);
}
void *mmap64(void *at, size_t n, int prot, int flags, int fd, off64_t from)
{
    if (!OURS) return REAL(mmap64)(at, n, prot, flags, fd, from);
    return map(REAL(mmap64), at, n, prot, flags, fd, from);
}
int munmap(void *at, size_t n)
{
    if (OURS) __atomic_sub_fetch(&g_mapped, (long)((n + 0x3fff) & ~(size_t)0x3fff), __ATOMIC_RELAXED);
    return REAL(munmap)(at, n);
}
int madvise(void *at, size_t n, int advice)
{
    if (OURS && advice == MADV_DONTNEED) return tell("kept", "madvise", "MADV_DONTNEED: the pages keep their bytes"), 0;
    return REAL(madvise)(at, n, advice);
}

// (the program ends by _exit: sce.c's LoadExec)
void _exit(int status)
{
    char s[64];
    snprintf(s, sizeof s, "at most %ld MB, the program %ld MB", g_most >> 20, (long)(g_to - g_from) >> 20);
    if (g_root[0] != 0) tell("used", "mmap", s);
    REAL(_exit)(status);
    __builtin_unreachable();
}
