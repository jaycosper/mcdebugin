#include "display.h"
#include "mcd_test.h"

static uint8_t buf[84 * 6];
static display_mono_t mono;
static int flushes;

static void count_flush(void *ctx, const display_mono_t *m) {
    (void)ctx;
    (void)m;
    flushes++;
}

static void setup(void) {
    flushes = 0;
    display_mono_init(&mono, buf, 84, 48, count_flush, NULL);
}

static void test_mono_layout(void) {
    setup();
    TEST_ASSERT_EQ_INT(504, mono.size);
    display_fill_rect(&mono.display, 3, 9, 1, 1, DISPLAY_BLACK);
    TEST_ASSERT_EQ_U32(0x02u, buf[84 + 3]);  // page 1, bit 1
    TEST_ASSERT(display_mono_pixel(&mono, 3, 9));
    TEST_ASSERT(!display_mono_pixel(&mono, 3, 8));
    display_fill_rect(&mono.display, 3, 9, 1, 1, DISPLAY_WHITE);
    TEST_ASSERT_EQ_U32(0x00u, buf[84 + 3]);
}

static void test_any_colour_is_ink(void) {
    setup();
    display_fill_rect(&mono.display, 0, 0, 1, 1, DISPLAY_GREEN);
    TEST_ASSERT(display_mono_pixel(&mono, 0, 0));
}

static void test_fill_clips(void) {
    setup();
    display_fill_rect(&mono.display, -5, -5, 200, 200, DISPLAY_BLACK);
    for (size_t i = 0; i < mono.size; i++) {
        TEST_ASSERT_EQ_U32(0xFFu, buf[i]);
    }
    display_fill_rect(&mono.display, 90, 0, 5, 5, DISPLAY_WHITE);  // off screen: nothing
    TEST_ASSERT_EQ_U32(0xFFu, buf[83]);
}

// 'H' = 7F 08 08 08 7F: columns 0 and 4 full height (rows 0-6), row 3 across.
static void test_text_glyph(void) {
    setup();
    TEST_ASSERT_EQ_INT(1, display_text(&mono.display, 6, 8, "H", DISPLAY_BLACK, DISPLAY_WHITE, 1));
    for (int y = 0; y < 7; y++) {
        TEST_ASSERT(display_mono_pixel(&mono, 6, 8 + y));
        TEST_ASSERT(display_mono_pixel(&mono, 10, 8 + y));
        TEST_ASSERT(display_mono_pixel(&mono, 8, 8 + y) == (y == 3));
    }
    TEST_ASSERT(!display_mono_pixel(&mono, 6, 15));  // row 7 of the cell is blank
    TEST_ASSERT(!display_mono_pixel(&mono, 11, 8));  // column 5 is the gap
    TEST_ASSERT_EQ_U32(0x7Fu, buf[84 + 6]);          // page aligned: the column byte as is
}

static void test_text_scale_and_colours(void) {
    setup();
    display_fill_rect(&mono.display, 0, 0, 84, 48, DISPLAY_BLACK);
    // white on black, scale 2: '.' = 00 60 60 00 00 -> columns 1-2, rows 5-6
    TEST_ASSERT_EQ_INT(1, display_text(&mono.display, 0, 0, ".", DISPLAY_WHITE, DISPLAY_BLACK, 2));
    TEST_ASSERT(!display_mono_pixel(&mono, 2, 10));  // col 1, row 5 -> paper (fg white)
    TEST_ASSERT(!display_mono_pixel(&mono, 5, 13));
    TEST_ASSERT(display_mono_pixel(&mono, 0, 0));   // background -> ink
    TEST_ASSERT(display_mono_pixel(&mono, 6, 10));  // col 3
}

static void test_text_stops_at_edge(void) {
    setup();
    TEST_ASSERT_EQ_INT(14, display_text(&mono.display, 0, 0, "0123456789ABCDEFG", DISPLAY_BLACK,
                                        DISPLAY_WHITE, 1));
    TEST_ASSERT_EQ_INT(0, display_text(&mono.display, 0, 41, "x", DISPLAY_BLACK, DISPLAY_WHITE, 1));
    TEST_ASSERT_EQ_INT(1, display_text(&mono.display, 0, 40, "\x7f", DISPLAY_BLACK, DISPLAY_WHITE,
                                       1));  // shown as '?'
}

static void test_flush_only_when_dirty(void) {
    setup();
    display_flush(&mono.display);
    TEST_ASSERT_EQ_INT(1, flushes);
    display_flush(&mono.display);
    TEST_ASSERT_EQ_INT(1, flushes);
    display_text(&mono.display, 0, 0, "a", DISPLAY_BLACK, DISPLAY_WHITE, 1);
    display_flush(&mono.display);
    TEST_ASSERT_EQ_INT(2, flushes);
}

int main(void) {
    RUN_TEST(test_mono_layout);
    RUN_TEST(test_any_colour_is_ink);
    RUN_TEST(test_fill_clips);
    RUN_TEST(test_text_glyph);
    RUN_TEST(test_text_scale_and_colours);
    RUN_TEST(test_text_stops_at_edge);
    RUN_TEST(test_flush_only_when_dirty);
    return TEST_REPORT();
}
