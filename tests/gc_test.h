#ifndef GC_TEST_H
#define GC_TEST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        g_checks++;                                                            \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg);      \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

#define CHECK_EQ(a, b, msg)                                                    \
    do {                                                                       \
        long long _a = (long long)(a), _b = (long long)(b);                    \
        g_checks++;                                                            \
        if (_a != _b) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s (%lld != %lld)\n", __FILE__,       \
                    __LINE__, msg, _a, _b);                                    \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

#endif
