#include <string.h>

#include "keypad.h"
#include "mcd_test.h"

#define BIT(r, c) (1u << ((r) * KEYPAD_COLS + (c)))

static void test_matrix(void) {
    for (int n = 0; n < 16; n++) TEST_ASSERT_EQ_INT(n, keypad_key_at(n / 4, n % 4));
    TEST_ASSERT_EQ_INT(KEY_F1, keypad_key_at(0, 4));
    TEST_ASSERT_EQ_INT(KEY_F4, keypad_key_at(3, 4));
    TEST_ASSERT_EQ_INT(KEY_ESC, keypad_key_at(4, 3));
    TEST_ASSERT_EQ_INT(KEY_ENTER, keypad_key_at(4, 4));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_key_at(5, 0));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_key_at(0, -1));
}

static void test_names(void) {
    keypad_key_t k;
    TEST_ASSERT(strcmp(keypad_key_name(KEY_F2), "F2") == 0);
    TEST_ASSERT(strcmp(keypad_key_name(KEY_NONE), "?") == 0);
    TEST_ASSERT(keypad_key_parse("f3", &k) && k == KEY_F3);
    TEST_ASSERT(keypad_key_parse("enter", &k) && k == KEY_ENTER);
    TEST_ASSERT(keypad_key_parse("a", &k) && k == KEY_A);
    TEST_ASSERT(keypad_key_parse("A0", &k) && k == KEY_A0);
    TEST_ASSERT(keypad_key_parse("F", &k) && k == KEY_F);
    TEST_ASSERT(!keypad_key_parse("F5", &k));
    TEST_ASSERT(!keypad_key_parse("", &k));
}

// Bounce is ignored, a press is reported once, a held key does not repeat.
static void test_debounce(void) {
    keypad_t kp;
    keypad_init(&kp);
    uint32_t t = 1000;
    keypad_update(&kp, 0, t);
    for (int i = 0; i < 10; i++, t += 1000) keypad_update(&kp, i % 2 ? BIT(0, 4) : 0, t);
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_next(&kp));
    for (int i = 0; i < 100; i++, t += 1000) keypad_update(&kp, BIT(0, 4), t);
    TEST_ASSERT_EQ_INT(KEY_F1, keypad_next(&kp));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_next(&kp));
    for (int i = 0; i < 50; i++, t += 1000) keypad_update(&kp, 0, t);
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_next(&kp));
    // two keys at once: both, in matrix order; then one more while the others are held
    for (int i = 0; i < 50; i++, t += 1000) keypad_update(&kp, BIT(3, 4) | BIT(1, 4), t);
    for (int i = 0; i < 50; i++, t += 1000)
        keypad_update(&kp, BIT(3, 4) | BIT(1, 4) | BIT(4, 4), t);
    TEST_ASSERT_EQ_INT(KEY_F2, keypad_next(&kp));
    TEST_ASSERT_EQ_INT(KEY_F4, keypad_next(&kp));
    TEST_ASSERT_EQ_INT(KEY_ENTER, keypad_next(&kp));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_next(&kp));
}

// A key held at start-up counts only after release; the microsecond counter may wrap.
static void test_start_and_wrap(void) {
    keypad_t kp;
    keypad_init(&kp);
    uint32_t t = 0xFFFF0000u;
    for (int i = 0; i < 50; i++, t += 1000) keypad_update(&kp, BIT(0, 0), t);
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_next(&kp));
    for (int i = 0; i < 50; i++, t += 1000) keypad_update(&kp, 0, t);
    for (int i = 0; i < 50; i++, t += 1000) keypad_update(&kp, BIT(0, 0), t);  // wraps here
    TEST_ASSERT_EQ_INT(KEY_0, keypad_next(&kp));
}

int main(void) {
    RUN_TEST(test_matrix);
    RUN_TEST(test_names);
    RUN_TEST(test_debounce);
    RUN_TEST(test_start_and_wrap);
    return TEST_REPORT();
}
