#include "mcd_test.h"
#include "pcd8544.h"

// Fake bus: records commands and data, reset edges.
static uint8_t cmds[64];
static size_t ncmds;
static uint8_t data[1024];
static size_t ndata;
static int resets;
static bool in_reset;

static void bus_write(void *ctx, bool is_data, const uint8_t *bytes, size_t n) {
    (void)ctx;
    for (size_t i = 0; i < n; i++) {
        if (is_data) {
            if (ndata < sizeof data) data[ndata++] = bytes[i];
        } else if (ncmds < sizeof cmds) {
            cmds[ncmds++] = bytes[i];
        }
    }
}
static void bus_reset(void *ctx, bool active) {
    (void)ctx;
    if (active && !in_reset) resets++;
    in_reset = active;
}
static void bus_delay(void *ctx, uint32_t us) {
    (void)ctx;
    (void)us;
}
static const display_bus_t bus = {NULL, bus_write, bus_reset, bus_delay};

static pcd8544_t lcd;

static void setup(void) {
    ncmds = ndata = 0;
    resets = 0;
    in_reset = false;
    pcd8544_init(&lcd, &bus, 0x45);
}

static void test_init_sequence(void) {
    setup();
    TEST_ASSERT_EQ_INT(1, resets);
    TEST_ASSERT(!in_reset);
    static const uint8_t expect[] = {0x21, 0xC5, 0x04, 0x14, 0x20, 0x0C, 0x80, 0x40};
    TEST_ASSERT_EQ_INT(sizeof expect, ncmds);
    TEST_ASSERT_EQ_MEM(expect, cmds, sizeof expect);
    TEST_ASSERT_EQ_INT(PCD8544_FB_BYTES, ndata);  // blank frame
    for (size_t i = 0; i < ndata; i++) {
        TEST_ASSERT_EQ_U32(0, data[i]);
    }
}

static void test_flush_sends_frame(void) {
    setup();
    ncmds = ndata = 0;
    display_t *d = pcd8544_display(&lcd);
    TEST_ASSERT_EQ_INT(84, d->width);
    TEST_ASSERT_EQ_INT(48, d->height);
    display_fill_rect(d, 83, 47, 1, 1, DISPLAY_BLACK);
    display_flush(d);
    static const uint8_t home[] = {0x80, 0x40};
    TEST_ASSERT_EQ_INT(2, ncmds);
    TEST_ASSERT_EQ_MEM(home, cmds, 2);
    TEST_ASSERT_EQ_INT(504, ndata);
    TEST_ASSERT_EQ_U32(0x80u, data[503]);  // last page, last column, bottom bit
    ncmds = ndata = 0;
    display_flush(d);  // nothing new
    TEST_ASSERT_EQ_INT(0, ncmds + ndata);
}

static void test_contrast_and_inverse(void) {
    setup();
    ncmds = 0;
    pcd8544_set_contrast(&lcd, 0xFF);  // clipped to 7 bits
    static const uint8_t c[] = {0x21, 0xFF, 0x04, 0x14, 0x20, 0x0C};
    TEST_ASSERT_EQ_INT(sizeof c, ncmds);
    TEST_ASSERT_EQ_MEM(c, cmds, sizeof c);
    ncmds = 0;
    pcd8544_set_inverse(&lcd, true);
    TEST_ASSERT_EQ_U32(0x0Du, cmds[5]);
    TEST_ASSERT_EQ_INT(0, ndata - PCD8544_FB_BYTES);  // no frame resent
}

int main(void) {
    RUN_TEST(test_init_sequence);
    RUN_TEST(test_flush_sends_frame);
    RUN_TEST(test_contrast_and_inverse);
    return TEST_REPORT();
}
