/* tests/script: what sdk/wasm/libc must do as the machine's C library does: this same source is run natively and as wasm, and
   the lines compared (bridge_test.cpp). `long` is left out: it is 32 bits in wasm. */
static int libc_up(const void* a, const void* b) { return *(const int*)a - *(const int*)b; }
static void libc_cases(void (*say)(const char*)) {
    char b[400], w[64];
    static const double values[] = {0.0, -0.0, 1.0, -1.5, 0.1, 2.675, 1e-7, 123456.789, 1e20, -3.14159265358979, 0.5, 99.995, 1.0 / 3.0};
    static const char* const floats[] = {"%f", "%.1f", "%.0f", "%8.3f", "%-9.2f|", "%+.2f", "%08.2f", "% .3f", "%g", "%.3g", "%e", "%#.0f", "%G"};
    for (unsigned k = 0; k < sizeof floats / sizeof *floats; ++k)
        for (unsigned v = 0; v < sizeof values / sizeof *values; ++v) {
            snprintf(b, sizeof b, floats[k], values[v]);
            say(b);
        }
    static const int ints[] = {0, 1, -1, 42, -12345, 2147483647, -2147483647 - 1};
    static const char* const iforms[] = {"%d", "%5d", "%-7d|", "%05d", "%+d", "% d", "%.3d", "%8.4d", "%-8.4d|", "%x", "%#x", "%08x", "%#010x", "%X", "%o", "%#o", "%u", "%hd", "%hhu", "%.0d"};
    for (unsigned k = 0; k < sizeof iforms / sizeof *iforms; ++k)
        for (unsigned v = 0; v < sizeof ints / sizeof *ints; ++v) {
            snprintf(b, sizeof b, iforms[k], ints[v]);
            say(b);
        }
    snprintf(b, sizeof b, "%lld %llu %llx %20lld|%-20llu|%c%%%5c|%-3c|", -9223372036854775807ll - 1, 18446744073709551615ull, 0xfedcba9876543210ull, -5ll, 7ull, 'a', 'b', 'c'); say(b);
    snprintf(b, sizeof b, "%s|%10s|%-10s|%.2s|%*s|%-*s|%.*f|%*d", "abc", "def", "ghi", "jkl", 6, "mn", 5, "op", 2, 3.14159, -4, 7); say(b);
    { const int n = snprintf(b, 8, "%s", "a text longer than its room"); snprintf(w, sizeof w, "%d %s", n, b); say(w); }
    { const int n = snprintf(b, 6, "%d %.3f", 1234, 5.6789); snprintf(w, sizeof w, "%d %s", n, b); say(w); }
    { const int n = snprintf(0, 0, "%f %d", 1.5, 22); snprintf(w, sizeof w, "%d", n); say(w); }
    {
        int i = -1, j = -1, n;
        unsigned u = 0;
        float f = -1, g = -1;
        double d = -1;
        unsigned long long l = 0;
        char s[32] = "", c = 0;
        n = sscanf("120:1.5,-2.25,3e2,0.1", "%llu:%f,%f,%lf", &l, &f, &g, &d); snprintf(b, sizeof b, "%d %llu %a %a %a", n, l, (double)f, (double)g, d); say(b);
        n = sscanf("name one@77:0.333", "%31[^@]@%llu:%f", s, &l, &f); snprintf(b, sizeof b, "%d %s %llu %a", n, s, l, (double)f); say(b);
        n = sscanf("  12 0x1f 077 -3", "%d %x %i %d", &i, &u, &j, &n); snprintf(b, sizeof b, "%d %u %d %d", i, u, j, n); say(b);
        n = sscanf("word 5", "%s %d", s, &i); snprintf(b, sizeof b, "%d %s %d", n, s, i); say(b);
        n = sscanf("x", "%d", &i); snprintf(b, sizeof b, "%d", n); say(b);
        n = sscanf("", "%d", &i); snprintf(b, sizeof b, "%d", n); say(b);
        n = sscanf("12345", "%2d%3d", &i, &j); snprintf(b, sizeof b, "%d %d %d", n, i, j); say(b);
        n = sscanf("7;8", "%d;%*d%n", &i, &j); snprintf(b, sizeof b, "%d %d %d", n, i, j); say(b);
        n = sscanf("abc", "%c%2s", &c, s); snprintf(b, sizeof b, "%d %c %s", n, c, s); say(b);
    }
    static const char* const nums[] = {"0", " -17x", "0x7fG", "077", "99999999999999999999", "-99999999999999999999", "+5", "zz", "", "1.5e3z", "-.25", "nan", "inf"};
    for (unsigned k = 0; k < sizeof nums / sizeof *nums; ++k) {
        char *e, *e0, *ef, *ed;
        const long long v = strtoll(nums[k], &e, 10), v0 = strtoll(nums[k], &e0, 0);
        const float f = strtof(nums[k], &ef);
        const double d = strtod(nums[k], &ed);
        snprintf(b, sizeof b, "%s: %lld %d %lld %d %llu %g %d %g %d", nums[k], v, (int)(e - nums[k]), v0, (int)(e0 - nums[k]), k == 5 ? 0ull : strtoull(nums[k], 0, 16),  /* (5: out of range and negative, where Windows' own library gives 1) */
                 (double)f, (int)(ef - nums[k]), d, (int)(ed - nums[k]));
        say(b);
    }
    strcpy(b, "one, two,,three ;four");
    for (char* t = strtok(b, " ,"); t; t = strtok(0, " ,")) { snprintf(w, sizeof w, "<%s>", t); say(w); }
    snprintf(b, sizeof b, "%d %d %d %d %d %d", strcmp("a", "b") < 0, strcmp("ab", "a") > 0, strcmp("x", "x"), strncmp("abc", "abd", 2), memcmp("a\xff", "a\x01", 2) > 0, strcmp("\xe0", "a") > 0); say(b);
    snprintf(b, sizeof b, "%s %s %s %d %d %d", strstr("the arena", "are"), strchr("a=b=c", '='), strrchr("a=b=c", '='), (int)strspn("aab", "a"), (int)strcspn("xyz;", ";"), strstr("abc", "d") == 0); say(b);
    strcpy(b, "ab"); strcat(b, "cd"); strncat(b, "efgh", 2); say(b);
    strcpy(b, "0123456789"); memmove(b + 2, b, 6); say(b); memmove(b, b + 3, 6); say(b);
    { int a[9] = {5, -3, 9, 0, 5, 7, -8, 2, 1}; qsort(a, 9, sizeof *a, libc_up); b[0] = 0; for (int k = 0; k < 9; ++k) { snprintf(w, sizeof w, "%d ", a[k]); strcat(b, w); } say(b); }
    { char* p = (char*)calloc(10, 3); strcpy(p, "kept"); p = (char*)realloc(p, 5000); memset(p + 10, 'z', 4000); snprintf(b, sizeof b, "%s %c", p, p[4009]); free(p); say(b); }
    for (int k = -20; k <= 20; ++k) {
        const float x = (float)k * 0.37f, y = (float)(k * k) * 0.11f - 1.3f;
        snprintf(b, sizeof b, "%a %a %a %a %a %a %a %a %a %a %a", (double)sinf(x), (double)cosf(x), (double)atan2f(x, y), (double)floorf(x), (double)ceilf(x), (double)fabsf(x),
                 (double)sqrtf(x * x + y * y), (double)fmodf(y, 0.7f), (double)powf(fabsf(y), 1.3f), (double)fminf(x, y), (double)fmaxf(x, y));
        say(b);
        snprintf(b, sizeof b, "%d %d %a %a %a %a %a", (int)lroundf(x), (int)x, sin((double)x), exp((double)x * 0.1), log((double)(x * x) + 0.5), (double)tanf(x), (double)expf(x));
        say(b);
    }
}
