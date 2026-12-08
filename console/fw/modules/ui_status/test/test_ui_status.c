#include <string.h>

#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"
#include "ui_status.h"

static fake_pod_t pod;
static pod_client_t client;
static ui_status_t ui;
static char lines[UI_STATUS_ROWS][UI_STATUS_COLS + 1];

static void setup(bool fake) {
    fake_pod_init(&pod);
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    ui_status_init(&ui, &client, fake);
}

#define TEST_ROW(r, text)                                                      \
    do {                                                                       \
        char want_[UI_STATUS_COLS + 1];                                        \
        snprintf(want_, sizeof want_, "%-*s", UI_STATUS_COLS, text);           \
        if (strcmp(want_, lines[r]) != 0)                                      \
            TEST_FAIL_("row %d: expected '%s', got '%s'", r, want_, lines[r]); \
    } while (0)

static void test_waiting(void) {
    setup(false);
    ui_status_lines(&ui, lines);
    TEST_ROW(0, "WAITING   real");
    TEST_ROW(1, "");
}

static void test_connected(void) {
    setup(false);
    pod.tgt_power = true;
    pod.tgt_mv = 5020;
    TEST_ASSERT(ui_status_poll(&ui, 100, true));
    TEST_ASSERT_EQ_INT(UI_CONN_OK, ui.conn);
    ui_status_lines(&ui, lines);
    TEST_ROW(0, "CONNECTED real");
    TEST_ROW(1, "Z80 pod v0.3.0");
    TEST_ROW(2, "mode TEST");
    TEST_ROW(3, "clk internal");
    TEST_ROW(4, "tgt 5.02V ok");
    TEST_ROW(5, "pod link err 0");
}

static void test_poll_period(void) {
    setup(true);
    TEST_ASSERT(ui_status_poll(&ui, 1000, true));
    TEST_ASSERT(!ui_status_poll(&ui, 1000 + UI_STATUS_POLL_US - 1, true));
    TEST_ASSERT(ui_status_poll(&ui, 1000 + UI_STATUS_POLL_US, true));
    TEST_ASSERT_EQ_INT(2, ui.polls);
    ui_status_lines(&ui, lines);
    TEST_ROW(0, "CONNECTED fake");
}

static void test_no_reply_then_back(void) {
    setup(false);
    TEST_ASSERT(ui_status_poll(&ui, 0, true));
    pod.drop_responses = 1000;
    TEST_ASSERT(ui_status_poll(&ui, 12500000, true));
    TEST_ASSERT_EQ_INT(UI_CONN_NO_REPLY, ui.conn);
    ui_status_lines(&ui, lines);
    TEST_ROW(0, "NO POD    real");
    TEST_ROW(1, "timeout");
    TEST_ROW(2, "lost 12s");
    TEST_ROW(3, "fails 1");
    TEST_ROW(4, "check cable");
    pod.drop_responses = 0;
    TEST_ASSERT(ui_status_poll(&ui, 13000000, true));
    TEST_ASSERT_EQ_INT(UI_CONN_OK, ui.conn);
}

static void test_never_answered(void) {
    setup(false);
    pod.drop_responses = 1000;
    ui_status_poll(&ui, 0, true);
    ui_status_lines(&ui, lines);
    TEST_ROW(2, "never answered");
}

static void test_link_off(void) {
    setup(false);
    TEST_ASSERT(ui_status_poll(&ui, 0, false));
    TEST_ASSERT(!ui_status_poll(&ui, 1, false));
    TEST_ASSERT_EQ_INT(0, ui.polls);
    ui_status_lines(&ui, lines);
    TEST_ROW(0, "LINK OFF  real");
    TEST_ROW(3, "'link on'");
    TEST_ASSERT(ui_status_poll(&ui, 2, true));  // polls at once when the link comes back
    TEST_ASSERT_EQ_INT(UI_CONN_OK, ui.conn);
}

// Title bar is drawn inverted (ink background) on a monochrome display; rows 1-5 are not.
// Pod power states: the model reads pod_power_t's fields only, so set them directly.
static void test_pod_power_states(void) {
    static pod_power_t pw;
    memset(&pw, 0, sizeof pw);
    setup(false);
    ui.power = &pw;
    pw.mode = POD_POWER_MODE_AUTO;
    TEST_ASSERT(ui_status_poll(&ui, 0, true));
    TEST_ASSERT_EQ_INT(UI_CONN_POD_OFF, ui.conn);
    TEST_ASSERT_EQ_INT(0, ui.polls);  // not polled while unpowered
    ui_status_lines(&ui, lines);
    TEST_ROW(0, "POD OFF   real");
    TEST_ROW(1, "no pod on");
    TEST_ASSERT(strcmp(ui_power_str(&ui), "off (auto)") == 0);
    TEST_ASSERT(!ui_status_poll(&ui, 1000, true));  // no change

    pw.mode = POD_POWER_MODE_OFF;
    ui_status_lines(&ui, lines);
    TEST_ROW(1, "pod power off:");
    TEST_ROW(2, "'power auto'");

    pw.fault = true;
    TEST_ASSERT(ui_status_poll(&ui, 2000, true));
    TEST_ASSERT_EQ_INT(UI_CONN_PWR_FAULT, ui.conn);
    ui_status_lines(&ui, lines);
    TEST_ROW(0, "PWR FAULT real");
    TEST_ROW(1, "cable +5V");
    TEST_ASSERT(strcmp(ui_power_str(&ui), "FAULT") == 0);

    // powered and detected: polls straight away
    pw.fault = false;
    pw.mode = POD_POWER_MODE_AUTO;
    pw.on = true;
    pw.detected = true;
    TEST_ASSERT(ui_status_poll(&ui, 3000, true));
    TEST_ASSERT_EQ_INT(UI_CONN_OK, ui.conn);
    TEST_ASSERT(strcmp(ui_power_str(&ui), "on (auto)") == 0);

    // detected but silent: most likely a USB 2.0-only cable
    pod.drop_responses = 1000;
    TEST_ASSERT(ui_status_poll(&ui, 3000 + UI_STATUS_POLL_US, true));
    TEST_ASSERT_EQ_INT(UI_CONN_NO_REPLY, ui.conn);
    ui_status_lines(&ui, lines);
    TEST_ROW(4, "use a full-");
    TEST_ROW(5, "featured cable");
}

// The fake pod ignores pod power.
static void test_pod_power_ignored_for_fake(void) {
    static pod_power_t pw;
    memset(&pw, 0, sizeof pw);
    setup(true);
    ui.power = &pw;
    TEST_ASSERT(ui_status_poll(&ui, 0, false));
    TEST_ASSERT_EQ_INT(UI_CONN_OK, ui.conn);
}

static void test_draw_mono(void) {
    setup(false);
    ui_status_poll(&ui, 0, true);
    static uint8_t buf[84 * 6];
    static display_mono_t m;
    display_mono_init(&m, buf, 84, 48, NULL, NULL);
    ui_status_draw(&ui, &m.display);
    TEST_ASSERT(display_mono_pixel(&m, 83, 0));   // bar reaches the right edge
    TEST_ASSERT(display_mono_pixel(&m, 5, 7));    // bar, below the glyphs
    TEST_ASSERT(!display_mono_pixel(&m, 83, 8));  // row 1 background
    TEST_ASSERT(display_mono_pixel(&m, 0, 0));    // 'C' column 0 is 3E: top bit clear -> bar
    TEST_ASSERT(!display_mono_pixel(&m, 0, 1));   // its next bit is set -> white text
    TEST_ASSERT(!m.dirty);                        // flushed
}

// Larger displays scale the same screen up.
static void test_draw_scaled(void) {
    setup(false);
    ui_status_poll(&ui, 0, true);
    static uint8_t buf[168 * 12];
    static display_mono_t m;
    display_mono_init(&m, buf, 168, 96, NULL, NULL);
    ui_status_draw(&ui, &m.display);
    TEST_ASSERT(display_mono_pixel(&m, 167, 15));  // bar is 16 rows high
    TEST_ASSERT(!display_mono_pixel(&m, 167, 16));
}

// A panel 100 x 60: the screen sits top left, the margins are paper, the title bar spans the width.
static void test_draw_margins(void) {
    setup(false);
    ui_status_poll(&ui, 0, true);
    static uint8_t buf[100 * 8];
    static display_mono_t m;
    display_mono_init(&m, buf, 100, 60, NULL, NULL);
    display_fill_rect(&m.display, 0, 0, 100, 60, DISPLAY_BLACK);  // stale content everywhere
    ui_status_draw(&ui, &m.display);
    TEST_ASSERT(display_mono_pixel(&m, 99, 3));    // title bar to the right edge
    TEST_ASSERT(!display_mono_pixel(&m, 99, 20));  // right margin cleared
    TEST_ASSERT(!display_mono_pixel(&m, 0, 59));   // bottom margin cleared
}

// Counting display: how many draw operations reach the driver.
static int draw_ops;
static void count_fill(void *ctx, int x, int y, int w, int h, display_color_t c) {
    (void)ctx, (void)x, (void)y, (void)w, (void)h, (void)c;
    draw_ops++;
}
static void count_blit(void *ctx, int x, int y, int w, int h, const uint8_t *bits,
                       display_color_t fg, display_color_t bg) {
    (void)ctx, (void)x, (void)y, (void)w, (void)h, (void)bits, (void)fg, (void)bg;
    draw_ops++;
}
static void count_flush(void *ctx) { (void)ctx; }
static const display_ops_t kCountOps = {count_fill, count_blit, count_flush};

// Redraws send only what changed; invalidate or a new size redraws everything.
static void test_draw_only_changes(void) {
    setup(false);
    display_t d = {&kCountOps, NULL, 480, 320};
    ui_status_poll(&ui, 0, true);
    draw_ops = 0;
    ui_status_draw(&ui, &d);
    int full = draw_ops;
    TEST_ASSERT(full > 6 * 14);  // every glyph, plus margins
    draw_ops = 0;
    ui_status_poll(&ui, UI_STATUS_POLL_US, true);
    ui_status_draw(&ui, &d);  // nothing changed
    TEST_ASSERT_EQ_INT(0, draw_ops);
    pod.tgt_power = true;
    pod.tgt_mv = 4980;
    ui_status_poll(&ui, 2 * UI_STATUS_POLL_US, true);
    ui_status_draw(&ui, &d);  // one row: 14 glyphs + its right margin
    TEST_ASSERT_EQ_INT(15, draw_ops);
    draw_ops = 0;
    ui_status_invalidate(&ui);
    ui_status_draw(&ui, &d);
    TEST_ASSERT_EQ_INT(full, draw_ops);
    draw_ops = 0;
    d.width = 320;
    d.height = 480;
    ui_status_draw(&ui, &d);
    TEST_ASSERT(draw_ops > 6 * 14);
}

int main(void) {
    RUN_TEST(test_waiting);
    RUN_TEST(test_connected);
    RUN_TEST(test_poll_period);
    RUN_TEST(test_no_reply_then_back);
    RUN_TEST(test_never_answered);
    RUN_TEST(test_link_off);
    RUN_TEST(test_pod_power_states);
    RUN_TEST(test_pod_power_ignored_for_fake);
    RUN_TEST(test_draw_mono);
    RUN_TEST(test_draw_scaled);
    RUN_TEST(test_draw_margins);
    RUN_TEST(test_draw_only_changes);
    return TEST_REPORT();
}
