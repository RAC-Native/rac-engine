/* sdk/wasm/libc/rac1_libc.c: the C library of a WebAssembly mod, as much as mods use (docs/modding.md, section 5). Compile it
 * beside rac1_wasm.c with -fno-builtin and -I <sdk>/wasm/libc. A float's text is written and read by the host's library
 * (rac1_math's _format and _parse), so it is the one a native plugin gets. */
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void* rac1_wasm_alloc(uint32_t n);
void rac1_wasm_free(void* p);
uint32_t rac1_wasm_size(const void* p);

/* `v` by one conversion of printf's (its letter `conv`; flags: 1 '-', 2 '+', 4 ' ', 8 '#', 16 '0'); its length, at most cap - 1 written */
RAC1W_MATH(_format) int32_t host_format(char* out, int32_t cap, double v, int32_t conv, int32_t flags, int32_t width, int32_t precision);
/* the number `s` starts with; *used: how many bytes of it (0: none). `single`: rounded once, to a float */
RAC1W_MATH(_parse) double host_parse(const char* s, int32_t* used, int32_t single);

void* memcpy(void* __restrict to, const void* __restrict from, size_t n) {
    unsigned char* t = to;
    const unsigned char* f = from;
    while (n--) *t++ = *f++;
    return to;
}
void* memmove(void* to, const void* from, size_t n) {
    unsigned char* t = to;
    const unsigned char* f = from;
    if (t < f) while (n--) *t++ = *f++;
    else while (n--) t[n] = f[n];
    return to;
}
void* memset(void* p, int c, size_t n) {
    unsigned char* t = p;
    while (n--) *t++ = (unsigned char)c;
    return p;
}
int memcmp(const void* a, const void* b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; --n, ++x, ++y)
        if (*x != *y) return *x - *y;
    return 0;
}
void* memchr(const void* p, int c, size_t n) {
    for (const unsigned char* x = p; n; --n, ++x)
        if (*x == (unsigned char)c) return (void*)(uintptr_t)x;
    return 0;
}
size_t strlen(const char* s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
size_t strnlen(const char* s, size_t max) {
    size_t n = 0;
    while (n < max && s[n]) ++n;
    return n;
}
int strncmp(const char* a, const char* b, size_t n) {
    for (; n; --n, ++a, ++b)
        if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    return 0;
}
int strcmp(const char* a, const char* b) { return strncmp(a, b, (size_t)-1); }
char* strcpy(char* __restrict to, const char* __restrict from) {
    memcpy(to, from, strlen(from) + 1);
    return to;
}
char* strncpy(char* __restrict to, const char* __restrict from, size_t n) {
    const size_t k = strnlen(from, n);
    memcpy(to, from, k);
    memset(to + k, 0, n - k);
    return to;
}
char* strcat(char* __restrict to, const char* __restrict from) {
    strcpy(to + strlen(to), from);
    return to;
}
char* strncat(char* __restrict to, const char* __restrict from, size_t n) {
    char* t = to + strlen(to);
    const size_t k = strnlen(from, n);
    memcpy(t, from, k);
    t[k] = 0;
    return to;
}
char* strchr(const char* s, int c) {
    for (;; ++s) {
        if (*s == (char)c) return (char*)(uintptr_t)s;
        if (!*s) return 0;
    }
}
char* strrchr(const char* s, int c) {
    const char* r = 0;
    for (;; ++s) {
        if (*s == (char)c) r = s;
        if (!*s) return (char*)(uintptr_t)r;
    }
}
char* strstr(const char* s, const char* what) {
    const size_t n = strlen(what);
    for (; ; ++s) {
        if (strncmp(s, what, n) == 0) return (char*)(uintptr_t)s;
        if (!*s) return 0;
    }
}
size_t strspn(const char* s, const char* set) {
    size_t n = 0;
    while (s[n] && strchr(set, s[n])) ++n;
    return n;
}
size_t strcspn(const char* s, const char* set) {
    size_t n = 0;
    while (s[n] && !strchr(set, s[n])) ++n;
    return n;
}
char* strpbrk(const char* s, const char* set) {
    s += strcspn(s, set);
    return *s ? (char*)(uintptr_t)s : 0;
}
char* strtok(char* __restrict s, const char* __restrict set) {
    static char* next;
    if (!s) s = next;
    if (!s) return 0;
    s += strspn(s, set);
    if (!*s) {
        next = 0;
        return 0;
    }
    char* end = s + strcspn(s, set);
    next = *end ? end + 1 : 0;
    *end = 0;
    return s;
}

void* malloc(size_t n) { return rac1_wasm_alloc((uint32_t)n); }
void free(void* p) { rac1_wasm_free(p); }
void* calloc(size_t n, size_t each) {
    if (each && n > (size_t)-1 / each) return 0;
    void* p = malloc(n * each);
    if (p) memset(p, 0, n * each);
    return p;
}
void* realloc(void* p, size_t n) {
    if (!p) return malloc(n);
    const size_t have = rac1_wasm_size(p);
    if (n <= have) return p;
    void* q = malloc(n);
    if (q) {
        memcpy(q, p, have);
        free(p);
    }
    return q;
}
_Noreturn void abort(void) { __builtin_trap(); }
int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }
long long llabs(long long v) { return v < 0 ? -v : v; }
char* getenv(const char* name) {
    (void)name;
    return 0;
}
void qsort(void* base, size_t n, size_t each, int (*order)(const void*, const void*)) {  /* (a heap sort: no memory, no bad case) */
    char* a = base;
#define SWAP(i, j) for (size_t z = 0; z < each; ++z) { const char t = a[(i) * each + z]; a[(i) * each + z] = a[(j) * each + z]; a[(j) * each + z] = t; }
    for (size_t start = n / 2, end = n; end > 1;) {
        if (start) --start;
        else {
            --end;
            SWAP(0, end)
        }
        for (size_t root = start, child; (child = 2 * root + 1) < end; root = child) {
            if (child + 1 < end && order(a + child * each, a + (child + 1) * each) < 0) ++child;
            if (order(a + root * each, a + child * each) >= 0) break;
            SWAP(root, child)
        }
    }
#undef SWAP
}

/* the digits at `s` (after spaces, a sign, 0x): their value, the sign apart; clamped when too large */
static unsigned long long digits(const char* s, char** end, int base, int* negative, int* over) {
    const char* p = s;
    while (isspace((unsigned char)*p)) ++p;
    *negative = *p == '-';
    *over = 0;
    if (*p == '-' || *p == '+') ++p;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] | 32) == 'x' && isxdigit((unsigned char)p[2])) {
        p += 2;
        base = 16;
    }
    if (base == 0) base = *p == '0' ? 8 : 10;
    unsigned long long v = 0;
    const char* first = p;
    for (;; ++p) {
        const int c = (unsigned char)*p, d = isdigit(c) ? c - '0' : isalpha(c) ? (c | 32) - 'a' + 10 : 99;
        if (d >= base) break;
        if (v > (~0ull - (unsigned)d) / (unsigned)base) *over = 1;
        v = v * (unsigned)base + (unsigned)d;
    }
    if (end) *end = (char*)(uintptr_t)(p == first ? s : p);
    return *over ? ~0ull : v;
}
long long strtoll(const char* __restrict s, char** __restrict end, int base) {
    int neg, over;
    const unsigned long long v = digits(s, end, base, &neg, &over), most = neg ? 1ull << 63 : (1ull << 63) - 1;
    return (long long)(v > most ? (neg ? 0 - most : most) : neg ? 0 - v : v);
}
unsigned long long strtoull(const char* __restrict s, char** __restrict end, int base) {
    int neg, over;
    const unsigned long long v = digits(s, end, base, &neg, &over);
    return neg && !over ? 0 - v : v;
}
/* (long is 32 bits here: a number past it is clamped to it) */
long strtol(const char* __restrict s, char** __restrict end, int base) {
    const long long v = strtoll(s, end, base);
    return v > 0x7fffffffll ? 0x7fffffffl : v < -0x80000000ll ? (long)-0x80000000ll : (long)v;
}
unsigned long strtoul(const char* __restrict s, char** __restrict end, int base) {
    int neg, over;
    const unsigned long long v = digits(s, end, base, &neg, &over);
    return over || v > 0xffffffffull ? 0xffffffffu : neg ? 0 - (unsigned long)v : (unsigned long)v;
}
int atoi(const char* s) { return (int)strtoll(s, 0, 10); }
long atol(const char* s) { return strtol(s, 0, 10); }
long long atoll(const char* s) { return strtoll(s, 0, 10); }
double strtod(const char* __restrict s, char** __restrict end) {
    int32_t used = 0;
    const double v = host_parse(s, &used, 0);
    if (end) *end = (char*)(uintptr_t)(s + used);
    return v;
}
float strtof(const char* __restrict s, char** __restrict end) {
    int32_t used = 0;
    const double v = host_parse(s, &used, 1);
    if (end) *end = (char*)(uintptr_t)(s + used);
    return (float)v;
}
double atof(const char* s) { return strtod(s, 0); }

struct out { char* p; size_t cap, n; };
static void put(struct out* o, char c) {
    if (o->n + 1 < o->cap) o->p[o->n] = c;
    ++o->n;
}
static void pad(struct out* o, char c, int n) { while (n-- > 0) put(o, c); }

int vsnprintf(char* __restrict out, size_t cap, const char* __restrict f, va_list ap) {
    struct out o = {out, cap, 0};
    for (; *f; ++f) {
        if (*f != '%') {
            put(&o, *f);
            continue;
        }
        int flags = 0, width = 0, prec = -1, size = 0;
        for (++f;; ++f) {
            const int k = *f == '-' ? 1 : *f == '+' ? 2 : *f == ' ' ? 4 : *f == '#' ? 8 : *f == '0' ? 16 : 0;
            if (!k) break;
            flags |= k;
        }
        if (*f == '*') {
            width = va_arg(ap, int);
            if (width < 0) { flags |= 1; width = -width; }
            ++f;
        } else
            while (isdigit((unsigned char)*f)) width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            prec = 0;
            if (*++f == '*') {
                prec = va_arg(ap, int);
                ++f;
            } else
                while (isdigit((unsigned char)*f)) prec = prec * 10 + (*f++ - '0');
        }
        for (;; ++f) {  /* (size: -2 hh, -1 h, 0, 2 ll and j; l, z and t are 32 bits as int) */
            if (*f == 'h') --size;
            else if (*f == 'j') size = 2;
            else if (*f == 'l') size = f[1] == 'l' ? (++f, 2) : 0;
            else if (*f != 'z' && *f != 't') break;
        }
        char b[72];
        const char* s = b;
        int n = 0, zeros = 0;
        char sign = 0;
        switch (*f) {
            case '%': put(&o, '%'); continue;
            case 'c': b[0] = (char)va_arg(ap, int); n = 1; break;
            case 's':
                s = va_arg(ap, const char*);
                if (!s) s = "(null)";
                n = (int)(prec >= 0 ? strnlen(s, (size_t)prec) : strlen(s));
                break;
            case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
                unsigned long long v;
                if (*f == 'd' || *f == 'i') {
                    long long w = size == 2 ? va_arg(ap, long long) : va_arg(ap, int);
                    if (size == -1) w = (short)w;
                    if (size == -2) w = (signed char)w;
                    sign = w < 0 ? '-' : flags & 2 ? '+' : flags & 4 ? ' ' : 0;
                    v = w < 0 ? 0 - (unsigned long long)w : (unsigned long long)w;
                } else {
                    v = size == 2 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
                    if (size == -1) v = (unsigned short)v;
                    if (size == -2) v = (unsigned char)v;
                }
                const unsigned base = *f == 'o' ? 8 : *f == 'x' || *f == 'X' || *f == 'p' ? 16 : 10;
                const char* set = *f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
                char* e = b + sizeof b;
                const int zero = v == 0;
                for (; v; v /= base) *--e = set[v % base];
                s = e;
                n = (int)(b + sizeof b - e);
                if (prec < 0 && n == 0) { *--e = '0'; s = e; n = 1; }
                if (prec > n) zeros = prec - n;
                if (*f == 'o' && (flags & 8) && zeros == 0 && !(n && *s == '0')) zeros = 1;
                const int prefix = *f == 'p' || ((flags & 8) && base == 16 && !zero) ? 2 : 0;
                const int all = n + zeros + prefix + (sign != 0);
                if ((flags & 17) == 16 && prec < 0 && width > all) zeros += width - all;
                const int rest = width - (n + zeros + prefix + (sign != 0));
                if (!(flags & 1)) pad(&o, ' ', rest);
                if (sign) put(&o, sign);
                if (prefix) { put(&o, '0'); put(&o, *f == 'X' ? 'X' : 'x'); }
                pad(&o, '0', zeros);
                for (int k = 0; k < n; ++k) put(&o, s[k]);
                if (flags & 1) pad(&o, ' ', rest);
                continue;
            }
            case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
                const double v = va_arg(ap, double);
                const size_t room = o.n < cap ? cap - o.n : 0;
                char* at = room ? out + o.n : b;
                o.n += (size_t)host_format(at, room ? (int32_t)(room > 0x7fffffff ? 0x7fffffff : room) : (int32_t)sizeof b, v, *f, flags, width, prec);
                continue;
            }
            default: abort();  /* (not a conversion these mods use: %n among them) */
        }
        if (!(flags & 1)) pad(&o, ' ', width - n);
        for (int k = 0; k < n; ++k) put(&o, s[k]);
        if (flags & 1) pad(&o, ' ', width - n);
    }
    if (cap) out[o.n < cap ? o.n : cap - 1] = 0;
    return (int)o.n;
}
int snprintf(char* __restrict out, size_t cap, const char* __restrict f, ...) {
    va_list ap;
    va_start(ap, f);
    const int n = vsnprintf(out, cap, f, ap);
    va_end(ap);
    return n;
}
int sprintf(char* __restrict out, const char* __restrict f, ...) {
    va_list ap;
    va_start(ap, f);
    const int n = vsnprintf(out, 0x7fffffff, f, ap);
    va_end(ap);
    return n;
}

static int in_set(const char* set, const char* end, char c) {
    for (const char* p = set; p < end; ++p) {
        if (p + 2 < end && p[1] == '-') {
            if (c >= p[0] && c <= p[2]) return 1;
            p += 2;
        } else if (*p == c) return 1;
    }
    return 0;
}
int sscanf(const char* __restrict s, const char* __restrict f, ...) {
    va_list ap;
    va_start(ap, f);
    const char* const start = s;
    int done = 0;
    for (; *f; ++f) {
        if (isspace((unsigned char)*f)) {
            while (isspace((unsigned char)*s)) ++s;
            continue;
        }
        if (*f != '%') {
            if (*s != *f) goto out;
            ++s;
            continue;
        }
        int skip = 0, width = 0, size = 0;
        if (*++f == '*') { skip = 1; ++f; }
        while (isdigit((unsigned char)*f)) width = width * 10 + (*f++ - '0');
        for (;; ++f) {
            if (*f == 'h') --size;
            else if (*f == 'l') ++size;
            else if (*f == 'j') size = 2;
            else if (*f != 'z' && *f != 't') break;
        }
        if (*f == '%') {
            while (isspace((unsigned char)*s)) ++s;
            if (*s != '%') goto out;
            ++s;
            continue;
        }
        if (*f == 'n') {
            if (!skip) *va_arg(ap, int*) = (int)(s - start);
            continue;
        }
        if (*f != 'c' && *f != '[') while (isspace((unsigned char)*s)) ++s;
        if (!*s) {
            if (!done) done = -1;
            goto out;
        }
        char number[128];
        const char* from = s;
        if (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X' || *f == 'o' || *f == 'f' || *f == 'e' || *f == 'g') {
            const size_t n = strnlen(s, width && width < (int)sizeof number ? (size_t)width : sizeof number - 1);
            memcpy(number, s, n);
            number[n] = 0;
            char* end;
            if (*f == 'f' || *f == 'e' || *f == 'g') {
                if (size > 0) {
                    const double v = strtod(number, &end);
                    if (end != number && !skip) *va_arg(ap, double*) = v;
                } else {
                    const float v = strtof(number, &end);
                    if (end != number && !skip) *va_arg(ap, float*) = v;
                }
            } else {
                const int base = *f == 'd' || *f == 'u' ? 10 : *f == 'i' ? 0 : *f == 'o' ? 8 : 16;
                const unsigned long long v = *f == 'd' || *f == 'i' ? (unsigned long long)strtoll(number, &end, base) : strtoull(number, &end, base);
                if (end != number && !skip) {
                    if (size >= 2) *va_arg(ap, unsigned long long*) = v;
                    else if (size == -1) *va_arg(ap, unsigned short*) = (unsigned short)v;
                    else if (size <= -2) *va_arg(ap, unsigned char*) = (unsigned char)v;
                    else *va_arg(ap, unsigned*) = (unsigned)v;
                }
            }
            if (end == number) goto out;
            s += end - number;
        } else if (*f == 'c') {
            const size_t n = width ? (size_t)width : 1;
            if (strnlen(s, n) < n) goto out;
            if (!skip) memcpy(va_arg(ap, char*), s, n);
            s += n;
        } else if (*f == 's' || *f == '[') {
            const char *set = 0, *end = 0;
            int not = 0;
            if (*f == '[') {
                if (*++f == '^') { not = 1; ++f; }
                set = f;
                if (*f == ']') ++f;
                while (*f && *f != ']') ++f;
                if (!*f) abort();
                end = f;
            }
            while (*s && (!width || s - from < width) && (set ? in_set(set, end, *s) != not : !isspace((unsigned char)*s))) ++s;
            if (s == from) goto out;
            if (!skip) {
                char* to = va_arg(ap, char*);
                memcpy(to, from, (size_t)(s - from));
                to[s - from] = 0;
            }
        } else
            abort();
        if (!skip) ++done;
    }
out:
    va_end(ap);
    return done;
}
