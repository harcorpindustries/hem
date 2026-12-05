/* Minimal test harness: no dependencies. */
#ifndef HEM_TEST_H
#define HEM_TEST_H

#include <math.h>
#include <stdio.h>

static int hem_test_failures = 0;
static int hem_test_checks = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        ++hem_test_checks;                                                                         \
        if (!(cond)) {                                                                             \
            ++hem_test_failures;                                                                   \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);               \
        }                                                                                          \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                                      \
    do {                                                                                           \
        ++hem_test_checks;                                                                         \
        double _a = (double)(a), _b = (double)(b);                                                 \
        if (fabs(_a - _b) > (tol)) {                                                               \
            ++hem_test_failures;                                                                   \
            fprintf(stderr, "%s:%d: CHECK_NEAR failed: %s=%g %s=%g tol=%g\n", __FILE__, __LINE__,  \
                    #a, _a, #b, _b, (double)(tol));                                                \
        }                                                                                          \
    } while (0)

#define RUN_TEST(fn)                                                                               \
    do {                                                                                           \
        int _before = hem_test_failures;                                                           \
        fn();                                                                                      \
        printf("[%s] %s\n", hem_test_failures == _before ? " OK " : "FAIL", #fn);                  \
    } while (0)

#define TEST_EXIT()                                                                                \
    (printf("%d checks, %d failures\n", hem_test_checks, hem_test_failures),                       \
     hem_test_failures == 0 ? 0 : 1)

#endif
