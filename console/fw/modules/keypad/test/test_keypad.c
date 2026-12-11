#include <string.h>

#include "keypad.h"
#include "mcd_test.h"

#define BIT(r, c) (1u << ((r) * KEYPAD_COLS + (c)))

static void test_matrix(void) {
    for (int n = 0; n < 16; n++) TEST_ASSERT_EQ_INT(n, keypad_key_at(n / 4, n % 4));
    TEST_ASSERT_EQ_INT(KEY_F1, keypad_key_at(0, 4));
    TEST_ASSERT_EQ_INT(KEY_F4, keypad_key_at(3, 4));
    TEST_ASSERT_EQ_INT(KEY_UP, keypad_key_at(4, 0));
    TEST_ASSERT_EQ_INT(KEY_LEFT, keypad_key_at(4, 1));
    TEST_ASSERT_EQ_INT(KEY_RIGHT, keypad_key_at(4, 2));
    TEST_ASSERT_EQ_INT(KEY_DOWN, keypad_key_at(4, 3));
    TEST_ASSERT_EQ_INT(KEY_ESC, keypad_key_at(4, 4));
    TEST_ASSERT_EQ_INT(KEY_ENTER, keypad_key_at(4, 5));
    for (int r = 0; r < 4; r++) TEST_ASSERT_EQ_INT(KEY_NONE, keypad_key_at(r, 5));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_key_at(5, 0));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_key_at(0, 6));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_key_at(0, -1));
}

static void test_names(void) {
    keypad_key_t k;
    TEST_ASSERT(strcmp(keypad_key_name(KEY_F2), "F2") == 0);
    TEST_ASSERT(strcmp(keypad_key_name(KEY_NONE), "?") == 0);
    TEST_ASSERT(keypad_key_parse("f3", &k) && k == KEY_F3);
    TEST_ASSERT(keypad_key_parse("enter", &k) && k == KEY_ENTER);
    TEST_ASSERT(keypad_key_parse("a", &k) && k == KEY_A);
    TEST_ASSERT(keypad_key_parse("down", &k) && k == KEY_DOWN);
    TEST_ASSERT(strcmp(keypad_key_name(KEY_RIGHT), "RIGHT") == 0);
    // the board labels of row 4
    TEST_ASSERT(keypad_key_parse("A1", &k) && k == KEY_UP);
    TEST_ASSERT(keypad_key_parse("a2", &k) && k == KEY_LEFT);
    TEST_ASSERT(keypad_key_parse("A3", &k) && k == KEY_RIGHT);
    TEST_ASSERT(keypad_key_parse("A4", &k) && k == KEY_DOWN);
    TEST_ASSERT(keypad_key_parse("A5", &k) && k == KEY_ESC);
    TEST_ASSERT(!keypad_key_parse("A6", &k));
    TEST_ASSERT(!keypad_key_parse("UPX", &k));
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
    TEST_ASSERT_EQ_INT(KEY_ESC, keypad_next(&kp));
    TEST_ASSERT_EQ_INT(KEY_NONE, keypad_next(&kp));
}

// Column 5: ENTER on row 4; the empty positions of rows 0-3 never report a key.
static void test_column5(void) {
    keypad_t kp;
    keypad_init(&kp);
    uint32_t t = 1000;
    keypad_update(&kp, 0, t);
    for (int i = 0; i < 50; i++, t += 1000) keypad_update(&kp, BIT(4, 5) | BIT(2, 5), t);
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
    RUN_TEST(test_column5);
    RUN_TEST(test_start_and_wrap);
    return TEST_REPORT();
}
