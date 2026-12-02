#include "mcd_test.h"

int mcd_test_failures;
int mcd_test_count;
int mcd_test_failed_tests;
const char *mcd_test_current = "";

int mcd_test_report(void) {
    printf("%d test(s), %d failed\n", mcd_test_count, mcd_test_failed_tests);
    return mcd_test_failed_tests == 0 ? 0 : 1;
}
