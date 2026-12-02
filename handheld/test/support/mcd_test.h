// Minimal unit-test harness for host builds (no external dependencies).
//
// Usage:
//   static void test_something(void) { TEST_ASSERT_EQ_U32(1u, f()); }
//   int main(void) { RUN_TEST(test_something); return TEST_REPORT(); }
//
// A failed assertion prints file:line and returns from the test function; the remaining tests
// still run. TEST_REPORT() prints a summary and returns the process exit code for CTest.
#ifndef MCD_TEST_H
#define MCD_TEST_H

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

extern int mcd_test_failures;
extern int mcd_test_count;
extern int mcd_test_failed_tests;
extern const char *mcd_test_current;

#define TEST_FAIL_(fmt, ...)                                                                    \
    do {                                                                                        \
        fprintf(stderr, "%s:%d: %s: " fmt "\n", __FILE__, __LINE__, mcd_test_current,           \
                __VA_ARGS__);                                                                   \
        mcd_test_failures++;                                                                    \
        return;                                                                                 \
    } while (0)

#define TEST_ASSERT(cond)                                                                       \
    do {                                                                                        \
        if (!(cond)) TEST_FAIL_("assertion failed: %s", #cond);                                 \
    } while (0)

#define TEST_ASSERT_EQ_U32(expected, actual)                                                    \
    do {                                                                                        \
        uint32_t e_ = (uint32_t)(expected);                                                     \
        uint32_t a_ = (uint32_t)(actual);                                                       \
        if (e_ != a_)                                                                           \
            TEST_FAIL_("%s == %s: expected 0x%08" PRIX32 " (%" PRIu32 "), got 0x%08" PRIX32     \
                       " (%" PRIu32 ")",                                                        \
                       #expected, #actual, e_, e_, a_, a_);                                     \
    } while (0)

#define TEST_ASSERT_EQ_INT(expected, actual)                                                    \
    do {                                                                                        \
        long e_ = (long)(expected);                                                             \
        long a_ = (long)(actual);                                                               \
        if (e_ != a_) TEST_FAIL_("%s == %s: expected %ld, got %ld", #expected, #actual, e_, a_); \
    } while (0)

#define TEST_ASSERT_EQ_MEM(expected, actual, len)                                               \
    do {                                                                                        \
        if (memcmp((expected), (actual), (len)) != 0)                                           \
            TEST_FAIL_("%s and %s differ in the first %zu bytes", #expected, #actual,           \
                       (size_t)(len));                                                          \
    } while (0)

#define RUN_TEST(fn)                                                                            \
    do {                                                                                        \
        int before_ = mcd_test_failures;                                                        \
        mcd_test_current = #fn;                                                                 \
        mcd_test_count++;                                                                       \
        fn();                                                                                   \
        if (mcd_test_failures != before_) mcd_test_failed_tests++;                              \
    } while (0)

#define TEST_REPORT() mcd_test_report()

int mcd_test_report(void);

#endif  // MCD_TEST_H
