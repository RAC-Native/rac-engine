/* sdk/wasm/libc (see string.h): texts in memory only (the log is api->log) */
#ifndef RAC1W_STDIO_H
#define RAC1W_STDIO_H
#include <stdarg.h>
#include <stddef.h>
int snprintf(char* __restrict out, size_t cap, const char* __restrict format, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char* __restrict out, size_t cap, const char* __restrict format, va_list args) __attribute__((format(printf, 3, 0)));
int sprintf(char* __restrict out, const char* __restrict format, ...) __attribute__((format(printf, 2, 3)));
int sscanf(const char* __restrict s, const char* __restrict format, ...) __attribute__((format(scanf, 2, 3)));
#endif
