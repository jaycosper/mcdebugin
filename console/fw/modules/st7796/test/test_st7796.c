#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"
#include "st7796.h"
#include "ui_status.h"

// Controller model: decodes the byte stream like an ST7796S does from the host's side (CASET /
// RASET / RAMWR in the rotated coordinate space MADCTL selects), and logs commands.
static uint16_t ram[480][480];  // [y][x]
static uint8_t cmd_log[256];
static size_t ncmd;
static uint8_t cur;
static uint8_t args[8];
static size_t nargs;
static unsigned xs, xe, ys, ye, cx, cy;
static bool have_hi;
static uint8_t hi;
static uint8_t madctl;
static uint8_t colmod;
static int resets;
static uint32_t waited_us;

static void model_write(void *ctx, bool data, const uint8_t *b, size_t n) {
    (void)ctx;
    for (size_t i = 0; i < n; i++) {
        if (!data) {
            cur = b[i];
            nargs = 0;
            have_hi = false;
            if (ncmd < sizeof cmd_log) cmd_log[ncmd++] = cur;
            if (cur == 0x2Cu) {
                cx = xs;
                cy = ys;
            }
            continue;
        }
        if (cur == 0x2Cu) {
            if (!have_hi) {
                hi = b[i];
                have_hi = true;
                continue;
            }
            have_hi = false;
            if (cy <= ye && cx < 480 && cy < 480) ram[cy][cx] = (uint16_t)(hi << 8 | b[i]);
            if (++cx > xe) {
                cx = xs;
                cy++;
            }
            continue;
        }
        if (nargs < sizeof args) args[nargs++] = b[i];
        if (cur == 0x2Au && nargs == 4) {
            xs = (unsigned)args[0] << 8 | args[1];
            xe = (unsigned)args[2] << 8 | args[3];
        } else if (cur == 0x2Bu && nargs == 4) {
            ys = (unsigned)args[0] << 8 | args[1];
            ye = (unsigned)args[2] << 8 | args[3];
        } else if (cur == 0x36u) {
            madctl = args[0];
        } else if (cur == 0x3Au) {
            colmod = args[0];
        }
    }
}
static void model_reset(void *ctx, bool active) {
    (void)ctx;
    resets += active ? 1 : 0;
}
static void model_delay(void *ctx, uint32_t us) {
    (void)ctx;
    waited_us += us;
}
static const display_bus_t bus = {NULL, model_write, model_reset, model_delay};

static st7796_t tft;

static void setup(void) {
    memset(ram, 0xAA, sizeof ram);
    ncmd = 0;
    resets = 0;
    waited_us = 0;
    st7796_init(&tft, &bus, &ST7796_DEFAULT_CONFIG);
}

static bool cmd_seen(uint8_t c) { return memchr(cmd_log, c, ncmd) != NULL; }

static void test_init(void) {
    setup();
    TEST_ASSERT_EQ_INT(1, resets);
    TEST_ASSERT_EQ_U32(0x01u, cmd_log[0]);  // SWRESET
    TEST_ASSERT_EQ_U32(0x11u, cmd_log[1]);  // SLPOUT
    TEST_ASSERT_EQ_U32(0x55u, colmod);
    TEST_ASSERT_EQ_U32(0x28u, madctl);             // MV | BGR: landscape
    TEST_ASSERT(cmd_seen(0x20u));                  // INVOFF
    TEST_ASSERT_EQ_U32(0x29u, cmd_log[ncmd - 1]);  // DISPON last
    TEST_ASSERT(waited_us >= 3u * 120000u);
    display_t *d = st7796_display(&tft);
    TEST_ASSERT_EQ_INT(480, d->width);
    TEST_ASSERT_EQ_INT(320, d->height);
    TEST_ASSERT_EQ_U32(0x0000u, ram[0][0]);  // cleared to black
    TEST_ASSERT_EQ_U32(0x0000u, ram[319][479]);
    TEST_ASSERT_EQ_U32(0xAAAAu, ram[320][0]);  // nothing outside the screen
}

static void test_fill_rect(void) {
    setup();
    display_t *d = st7796_display(&tft);
    display_fill_rect(d, 100, 50, 70, 3, 0xF800u);  // more than one 64-pixel chunk per row
    TEST_ASSERT_EQ_U32(0xF800u, ram[50][100]);
    TEST_ASSERT_EQ_U32(0xF800u, ram[52][169]);
    TEST_ASSERT_EQ_U32(0x0000u, ram[52][170]);
    TEST_ASSERT_EQ_U32(0x0000u, ram[53][100]);
    TEST_ASSERT_EQ_U32(0x0000u, ram[49][100]);
}

// 'H' at scale 2: column 0 and 4 lit, row 3 across; fg/bg colours as given.
static void test_text(void) {
    setup();
    display_t *d = st7796_display(&tft);
    TEST_ASSERT_EQ_INT(1, display_text(d, 300, 200, "H", 0x07E0u, 0x001Fu, 2));
    TEST_ASSERT_EQ_U32(0x07E0u, ram[200][300]);
    TEST_ASSERT_EQ_U32(0x07E0u, ram[213][309]);  // col 4, row 6
    TEST_ASSERT_EQ_U32(0x001Fu, ram[200][302]);  // col 1, row 0
    TEST_ASSERT_EQ_U32(0x07E0u, ram[206][304]);  // col 2, row 3
    TEST_ASSERT_EQ_U32(0x001Fu, ram[215][311]);  // gap column, last row
    TEST_ASSERT_EQ_U32(0x0000u, ram[216][300]);  // below the cell
}

static void test_settings(void) {
    setup();
    st7796_set_rotation(&tft, 0);
    TEST_ASSERT_EQ_U32(0x48u, madctl);  // MX | BGR: portrait
    TEST_ASSERT_EQ_INT(320, tft.display.width);
    TEST_ASSERT_EQ_INT(480, tft.display.height);
    st7796_set_rotation(&tft, 7);  // only 0-3
    TEST_ASSERT_EQ_U32(0xE8u, madctl);
    st7796_set_bgr(&tft, false);
    TEST_ASSERT_EQ_U32(0xE0u, madctl);
    ncmd = 0;
    st7796_set_invert(&tft, true);
    TEST_ASSERT_EQ_INT(1, ncmd);
    TEST_ASSERT_EQ_U32(0x21u, cmd_log[0]);
}

// The status screen at 480 x 320: scale 4, green title bar with white text.
static void test_status_screen(void) {
    setup();
    static fake_pod_t pod;
    static pod_client_t client;
    static ui_status_t ui;
    fake_pod_init(&pod);
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    ui_status_init(&ui, &client, false);
    ui_status_poll(&ui, 0, true);
    ui_status_draw(&ui, st7796_display(&tft));
    TEST_ASSERT_EQ_U32(DISPLAY_GREEN, ram[0][479]);    // bar to the right edge
    TEST_ASSERT_EQ_U32(DISPLAY_GREEN, ram[31][0]);     // 32 rows high
    TEST_ASSERT_EQ_U32(DISPLAY_WHITE, ram[4][0]);      // 'C' column 0, row 1 (scale 4)
    TEST_ASSERT_EQ_U32(DISPLAY_WHITE, ram[32][479]);   // row 1 background
    TEST_ASSERT_EQ_U32(DISPLAY_WHITE, ram[319][479]);  // bottom margin
}

int main(void) {
    RUN_TEST(test_init);
    RUN_TEST(test_fill_rect);
    RUN_TEST(test_text);
    RUN_TEST(test_settings);
    RUN_TEST(test_status_screen);
    return TEST_REPORT();
}
