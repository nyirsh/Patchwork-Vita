// A minimal test framework: CHECK records a failure and carries on, and the run's exit status
// says whether everything passed
#pragma once
#include <stdio.h>
#include <string.h>

static int checks_failed;
static const char *current_test;

#define CHECK(condition)                                                                      \
    do                                                                                        \
    {                                                                                         \
        if (!(condition))                                                                     \
        {                                                                                     \
            checks_failed++;                                                                  \
            printf("FAIL %s, %s:%d: %s\n", current_test, __FILE__, __LINE__, #condition);    \
        }                                                                                     \
    } while (0)

#define CHECK_STR(actual, expected) CHECK((actual) != NULL && strcmp((actual), (expected)) == 0)

#define RUN(test)              \
    do                         \
    {                          \
        current_test = #test;  \
        test();                \
    } while (0)

static int test_summary(const char *suite)
{
    printf("%s: %s\n", suite, checks_failed ? "FAILED" : "ok");
    return checks_failed ? 1 : 0;
}
