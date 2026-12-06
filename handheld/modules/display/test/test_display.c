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
    TEST_ASSERT_EQ_INT(1, display_text(&mono.display, 0, 40, "\x80", DISPLAY_BLACK, DISPLAY_WHITE,
                                       1));  // shown as '?'
}

// Up-down arrow glyph: centre column full height, ends of the arrow heads at rows 2 and 4.
static void test_updown_glyph(void) {
    setup();
    display_text(&mono.display, 0, 0, DISPLAY_STR_UPDOWN, DISPLAY_BLACK, DISPLAY_WHITE, 1);
    for (int y = 0; y < 7; y++) {
        TEST_ASSERT(display_mono_pixel(&mono, 2, y));
    }
    TEST_ASSERT(display_mono_pixel(&mono, 0, 2));
    TEST_ASSERT(!display_mono_pixel(&mono, 0, 3));
    TEST_ASSERT(display_mono_pixel(&mono, 1, 1));
}

// Vertical text reads bottom to top: 'L' = 7F 40 40 40 40 (stem at column 0, foot at row 6).
// Rotated counter-clockwise the stem becomes the bottom row of the cell, the foot the right
// column; the cell is 8 wide and 6 high, its bottom left at (x, y).
static void test_text_up(void) {
    setup();
    TEST_ASSERT_EQ_INT(
        2, display_text_up(&mono.display, 10, 20, "LL", DISPLAY_BLACK, DISPLAY_WHITE, 1));
    for (int x = 10; x < 17; x++) {
        TEST_ASSERT(display_mono_pixel(&mono, x, 19));  // stem: bottom row of the first cell
    }
    TEST_ASSERT(!display_mono_pixel(&mono, 17, 19));  // row 7 of the glyph is blank
    for (int y = 14; y < 20; y++) {
        TEST_ASSERT(display_mono_pixel(&mono, 16, y) == (y >= 15));  // foot: glyph row 6
    }
    TEST_ASSERT(display_mono_pixel(&mono, 10, 13));  // second cell's stem, 6 rows up
    TEST_ASSERT_EQ_INT(1, display_text_up(&mono.display, 0, 6, "LL", DISPLAY_BLACK, DISPLAY_WHITE,
                                          1));  // stops at the top edge
}

static void test_rect_outline(void) {
    setup();
    display_rect(&mono.display, 10, 10, 10, 8, 2, DISPLAY_BLACK);
    TEST_ASSERT(display_mono_pixel(&mono, 10, 10));
    TEST_ASSERT(display_mono_pixel(&mono, 19, 17));
    TEST_ASSERT(display_mono_pixel(&mono, 11, 13));
    TEST_ASSERT(!display_mono_pixel(&mono, 12, 12));
    TEST_ASSERT(!display_mono_pixel(&mono, 20, 10));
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

static void test_fb16(void) {
    static uint16_t px[20 * 10];
    display_fb16_t f;
    display_fb16_init(&f, px, 20, 10);
    display_fill_rect(&f.display, 18, 8, 5, 5, DISPLAY_RED);  // clipped
    TEST_ASSERT_EQ_U32(DISPLAY_RED, display_fb16_pixel(&f, 19, 9));
    TEST_ASSERT_EQ_U32(0, display_fb16_pixel(&f, 17, 9));
    display_text(&f.display, 0, 0, "H", DISPLAY_GREEN, DISPLAY_BLUE, 1);
    TEST_ASSERT_EQ_U32(DISPLAY_GREEN, display_fb16_pixel(&f, 0, 0));
    TEST_ASSERT_EQ_U32(DISPLAY_BLUE, display_fb16_pixel(&f, 1, 0));
}

int main(void) {
    RUN_TEST(test_mono_layout);
    RUN_TEST(test_any_colour_is_ink);
    RUN_TEST(test_fill_clips);
    RUN_TEST(test_text_glyph);
    RUN_TEST(test_text_scale_and_colours);
    RUN_TEST(test_text_stops_at_edge);
    RUN_TEST(test_flush_only_when_dirty);
    RUN_TEST(test_updown_glyph);
    RUN_TEST(test_text_up);
    RUN_TEST(test_rect_outline);
    RUN_TEST(test_fb16);
    return TEST_REPORT();
}
