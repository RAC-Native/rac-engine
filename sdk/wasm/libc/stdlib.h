/* sdk/wasm/libc (see string.h). getenv gives NULL always: a mod has no environment */
#ifndef RAC1W_STDLIB_H
#define RAC1W_STDLIB_H
#include <stddef.h>
void* malloc(size_t n);
void* calloc(size_t n, size_t each);
void* realloc(void* p, size_t n);
void free(void* p);
_Noreturn void abort(void);
int abs(int v);
long labs(long v);
long long llabs(long long v);
int atoi(const char* s);
long atol(const char* s);
long long atoll(const char* s);
double atof(const char* s);
long strtol(const char* __restrict s, char** __restrict end, int base);
unsigned long strtoul(const char* __restrict s, char** __restrict end, int base);
long long strtoll(const char* __restrict s, char** __restrict end, int base);
unsigned long long strtoull(const char* __restrict s, char** __restrict end, int base);
float strtof(const char* __restrict s, char** __restrict end);
double strtod(const char* __restrict s, char** __restrict end);
void qsort(void* base, size_t n, size_t each, int (*order)(const void*, const void*));
char* getenv(const char* name);
#endif
