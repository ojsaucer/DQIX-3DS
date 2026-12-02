#ifndef DQIX3DS_TEST_HARNESS_H
#define DQIX3DS_TEST_HARNESS_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int dq_test_checks;
extern int dq_test_failures;

#define CHECK(cond)                                                           \
    do {                                                                      \
        dq_test_checks++;                                                     \
        if (!(cond)) {                                                        \
            dq_test_failures++;                                               \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                     \
    } while (0)

#define CHECK_EQ_INT(actual, expected)                                        \
    do {                                                                      \
        const long long a_ = (long long)(actual);                             \
        const long long e_ = (long long)(expected);                           \
        dq_test_checks++;                                                     \
        if (a_ != e_) {                                                       \
            dq_test_failures++;                                               \
            fprintf(stderr, "FAIL %s:%d: %s == %lld, expected %lld\n",        \
                    __FILE__, __LINE__, #actual, a_, e_);                     \
        }                                                                     \
    } while (0)

#define CHECK_EQ_STR(actual, expected)                                        \
    do {                                                                      \
        const char *a_ = (actual);                                            \
        const char *e_ = (expected);                                          \
        dq_test_checks++;                                                     \
        if (!a_ || !e_ || strcmp(a_, e_) != 0) {                              \
            dq_test_failures++;                                               \
            fprintf(stderr, "FAIL %s:%d: %s == \"%s\", expected \"%s\"\n",    \
                    __FILE__, __LINE__, #actual, a_ ? a_ : "(null)",          \
                    e_ ? e_ : "(null)");                                      \
        }                                                                     \
    } while (0)

#define TEST_CASE(name) static void name(void)

#endif /* DQIX3DS_TEST_HARNESS_H */
