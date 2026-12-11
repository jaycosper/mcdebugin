#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"
#include "ui_screens.h"

static fake_pod_t pod;
static pod_client_t client;
static ui_status_t m;
static ui_screens_t scr;
static uint16_t px[480 * 480];
static display_fb16_t fb;

// Counts driver operations, then forwards to the framebuffer.
static int ops;
static void c_fill(void *ctx, int x, int y, int w, int h, display_color_t c) {
    ops++;
    fb.display.ops->fill_rect(ctx, x, y, w, h, c);
}
static void c_blit(void *ctx, int x, int y, int w, int h, const uint8_t *b, display_color_t fg,
                   display_color_t bg) {
    ops++;
    fb.display.ops->blit_mono(ctx, x, y, w, h, b, fg, bg);
}
static void c_flush(void *ctx) { (void)ctx; }
static const display_ops_t kCount = {c_fill, c_blit, c_flush};
static display_t d;

static void setup(int w, int h) {
    fake_pod_init(&pod);
    pod.tgt_power = true;
    pod.tgt_mv = 4950;
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    ui_status_init(&m, &client, false);
    ui_screens_init(&scr, "abc1234");
    display_fb16_init(&fb, px, w, h);
    d = (display_t){&kCount, &fb, w, h};
    ops = 0;
}

static void test_pinout(void) {
    TEST_ASSERT(strcmp(ui_z80_pin_name(1), "A11") == 0);
    TEST_ASSERT(strcmp(ui_z80_pin_name(6), "CLK") == 0);
    TEST_ASSERT(strcmp(ui_z80_pin_name(11), "+5V") == 0);
    TEST_ASSERT(strcmp(ui_z80_pin_name(29), "GND") == 0);
    TEST_ASSERT(strcmp(ui_z80_pin_name(30), "A0") == 0);
    TEST_ASSERT(strcmp(ui_z80_pin_name(40), "A10") == 0);
    TEST_ASSERT(ui_z80_pin_active_low(21));   // /RD
    TEST_ASSERT(!ui_z80_pin_active_low(14));  // D0
    TEST_ASSERT(strcmp(ui_z80_pin_name(0), "?") == 0);
}

static void test_pin_states(void) {
    setup(480, 320);
    TEST_ASSERT_EQ_INT(UI_PIN_UNKNOWN, ui_z80_pin_state(&m, 30));  // not polled yet
    ui_status_poll(&m, 0, true);
    TEST_ASSERT_EQ_INT(UI_PIN_POWER, ui_z80_pin_state(&m, 11));
    TEST_ASSERT_EQ_INT(UI_PIN_GROUND, ui_z80_pin_state(&m, 29));
    // force levels and activity: A0 high, A1 low, A2 active (now high), /INT active (now low)
    m.pins.lines = POD_PIN_A(0) | POD_PIN_A(2);
    m.pins.lines_act = POD_PIN_A(2);
    m.pins.inputs = 0;
    m.pins.inputs_act = POD_PINS_INT;
    TEST_ASSERT_EQ_INT(UI_PIN_HIGH, ui_z80_pin_state(&m, 30));
    TEST_ASSERT_EQ_INT(UI_PIN_LOW, ui_z80_pin_state(&m, 31));
    TEST_ASSERT_EQ_INT(UI_PIN_TOGGLING, ui_z80_pin_state(&m, 32));
    TEST_ASSERT_EQ_INT(UI_PIN_TOGGLING, ui_z80_pin_state(&m, 16));
    pod.tgt_power = false;
    ui_status_poll(&m, UI_STATUS_POLL_US, true);
    TEST_ASSERT_EQ_INT(UI_PIN_LOW, ui_z80_pin_state(&m, 11));
    pod.drop_responses = 1000;
    ui_status_poll(&m, 2 * UI_STATUS_POLL_US, true);
    TEST_ASSERT_EQ_INT(UI_PIN_UNKNOWN, ui_z80_pin_state(&m, 30));  // stale data not shown
}

static void test_model_polls_details(void) {
    setup(480, 320);
    ui_status_poll(&m, 0, true);
    TEST_ASSERT(m.have_clock);
    TEST_ASSERT(m.have_pins);
    TEST_ASSERT(m.have_test);
    TEST_ASSERT(m.have_idle);
    // the poll's own GET_STATUS etc. drive no bus cycles; a read in between shows as activity
    uint8_t b;
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_read(&m.cmd, POD_BA(0x0001, POD_SPACE_MEM, 0), &b, 1, NULL));
    ui_status_poll(&m, UI_STATUS_POLL_US, true);
    TEST_ASSERT_EQ_INT(UI_PIN_TOGGLING, ui_z80_pin_state(&m, 30));  // A0 changed
    TEST_ASSERT_EQ_INT(UI_PIN_TOGGLING, ui_z80_pin_state(&m, 21));  // /RD pulsed
    TEST_ASSERT_EQ_INT(UI_PIN_HIGH, ui_z80_pin_state(&m, 22));      // /WR idle high
    ui_status_poll(&m, 2 * UI_STATUS_POLL_US, true);
    TEST_ASSERT_EQ_INT(UI_PIN_HIGH, ui_z80_pin_state(&m, 30));  // read cleared it; A0 now 1
}

static void test_next_screen(void) {
    setup(480, 320);
    TEST_ASSERT_EQ_INT(UI_SCREEN_MENU, scr.screen);  // starts on the menu
    ui_screens_next(&scr);
    TEST_ASSERT_EQ_INT(UI_SCREEN_STATUS, scr.screen);
    TEST_ASSERT(scr.full);
    ui_screens_next(&scr);
    TEST_ASSERT_EQ_INT(UI_SCREEN_MP, scr.screen);
    ui_screens_next(&scr);
    TEST_ASSERT_EQ_INT(UI_SCREEN_MENU, scr.screen);
}

// Menu: F1 STATUS, F2 MP; status and mp: F4 BACK; other keys do nothing.
static void test_fkeys(void) {
    setup(480, 320);
    TEST_ASSERT(strcmp(ui_screens_softkey(UI_SCREEN_MENU, 0), "STATUS") == 0);
    TEST_ASSERT(strcmp(ui_screens_softkey(UI_SCREEN_MENU, 1), "MP") == 0);
    TEST_ASSERT(ui_screens_softkey(UI_SCREEN_MENU, 3) == NULL);
    TEST_ASSERT(ui_screens_softkey(UI_SCREEN_MENU, 4) == NULL);
    TEST_ASSERT(!ui_screens_fkey(&scr, 2));
    TEST_ASSERT(!ui_screens_fkey(&scr, 3));
    TEST_ASSERT_EQ_INT(UI_SCREEN_MENU, scr.screen);
    TEST_ASSERT(ui_screens_fkey(&scr, 0));
    TEST_ASSERT_EQ_INT(UI_SCREEN_STATUS, scr.screen);
    TEST_ASSERT(!ui_screens_fkey(&scr, 0));
    TEST_ASSERT(!ui_screens_fkey(&scr, 1));
    TEST_ASSERT(ui_screens_fkey(&scr, 3));
    TEST_ASSERT_EQ_INT(UI_SCREEN_MENU, scr.screen);
    TEST_ASSERT(ui_screens_fkey(&scr, 1));
    TEST_ASSERT_EQ_INT(UI_SCREEN_MP, scr.screen);
    TEST_ASSERT(strcmp(ui_screens_softkey(UI_SCREEN_MP, 3), "BACK") == 0);
    TEST_ASSERT(ui_screens_fkey(&scr, 3));
    TEST_ASSERT_EQ_INT(UI_SCREEN_MENU, scr.screen);
    // ESC: back to the menu, nothing on the menu itself
    TEST_ASSERT(!ui_screens_back(&scr));
    TEST_ASSERT(ui_screens_fkey(&scr, 1));
    TEST_ASSERT(ui_screens_back(&scr));
    TEST_ASSERT_EQ_INT(UI_SCREEN_MENU, scr.screen);
}

// Is there a pixel of colour c in the rectangle?
static bool has_color(int x0, int y0, int w, int h, display_color_t c) {
    for (int y = y0; y < y0 + h; y++) {
        for (int x = x0; x < x0 + w; x++) {
            if (display_fb16_pixel(&fb, x, y) == c) return true;
        }
    }
    return false;
}

// Menu on 480 x 320: title bar, logo, version line, key bar with STATUS and MP under F1/F2 only.
static void test_menu_tft(void) {
    setup(480, 320);
    ui_status_poll(&m, 0, true);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT_EQ_U32(DISPLAY_GREEN, display_fb16_pixel(&fb, 479, 0));  // title bar
    TEST_ASSERT(strstr(scr.field[1].text, "console abc1234  pod 0.3.0") != NULL);
    // logo: bun in the middle, the chip's pins and body left and right of it
    TEST_ASSERT(has_color(200, 60, 80, 60, DISPLAY_RGB(222, 146, 48)));
    TEST_ASSERT(has_color(60, 100, 120, 120, DISPLAY_RGB(214, 214, 220)));
    TEST_ASSERT(has_color(320, 140, 100, 80, DISPLAY_RGB(34, 34, 38)));
    // key bar: F1 and F2 slots blue, F3 and F4 empty
    const int y = 320 - UI_SOFTKEY_BAR_H + 6;
    TEST_ASSERT_EQ_U32(DISPLAY_BLUE, display_fb16_pixel(&fb, 8, y));
    TEST_ASSERT_EQ_U32(DISPLAY_BLUE, display_fb16_pixel(&fb, 128, y));
    TEST_ASSERT_EQ_U32(DISPLAY_WHITE, display_fb16_pixel(&fb, 248, y));
    TEST_ASSERT_EQ_U32(DISPLAY_WHITE, display_fb16_pixel(&fb, 368, y));
    // nothing changed: nothing redrawn
    ops = 0;
    ui_status_poll(&m, UI_STATUS_POLL_US, true);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT_EQ_INT(0, ops);
    // status and mp: only BACK, under F4
    ui_screens_fkey(&scr, 0);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT_EQ_U32(DISPLAY_WHITE, display_fb16_pixel(&fb, 8, y));
    TEST_ASSERT_EQ_U32(DISPLAY_BLUE, display_fb16_pixel(&fb, 368, y));
    TEST_ASSERT(
        !has_color(0, 320 - UI_SOFTKEY_BAR_H + 1, 240, UI_SOFTKEY_BAR_H - 1, DISPLAY_BLACK));
}

// Bounces shorter than the debounce time are ignored; one press is reported once, on press.
static void test_button_debounce(void) {
    ui_button_t b = {0};
    uint32_t t = 1000;
    int presses = 0;
    // bounce: 1 ms pulses
    for (int i = 0; i < 10; i++, t += 1000) presses += ui_button_update(&b, i % 2 == 0, t);
    TEST_ASSERT_EQ_INT(0, presses);
    // held: counts once after 20 ms steady
    for (int i = 0; i < 100; i++, t += 1000) presses += ui_button_update(&b, true, t);
    TEST_ASSERT_EQ_INT(1, presses);
    // release with bounce, then a second press
    for (int i = 0; i < 10; i++, t += 1000) presses += ui_button_update(&b, i % 2 != 0, t);
    for (int i = 0; i < 50; i++, t += 1000) presses += ui_button_update(&b, false, t);
    TEST_ASSERT_EQ_INT(1, presses);
    TEST_ASSERT(!b.stable);
    for (int i = 0; i < 50; i++, t += 1000) presses += ui_button_update(&b, true, t);
    TEST_ASSERT_EQ_INT(2, presses);
    // wrap of the microsecond counter
    ui_button_t w = {0};
    TEST_ASSERT(!ui_button_update(&w, true, 0xFFFFF000u));
    TEST_ASSERT(ui_button_update(&w, true, 0xFFFFF000u + UI_BUTTON_DEBOUNCE_US));
}

static void test_screen_names(void) {
    ui_screen_t s;
    TEST_ASSERT(ui_screen_parse("menu", &s) && s == UI_SCREEN_MENU);
    TEST_ASSERT(ui_screen_parse("status", &s) && s == UI_SCREEN_STATUS);
    TEST_ASSERT(ui_screen_parse("mp", &s) && s == UI_SCREEN_MP);
    TEST_ASSERT(ui_screen_parse("z80", &s) && s == UI_SCREEN_MP);       // earlier name
    TEST_ASSERT(ui_screen_parse("home", &s) && s == UI_SCREEN_STATUS);  // earlier name
    TEST_ASSERT(!ui_screen_parse("x", &s));
    TEST_ASSERT(strcmp(ui_screen_name(UI_SCREEN_MP), "mp") == 0);
}

// Z80 monitor on 480 x 320: badge green at the top right, pin boxes red (high) on both rows,
// nothing redrawn when nothing changed, one pin redrawn when one changes.
static void test_z80_tft(void) {
    setup(480, 320);
    ui_screens_select(&scr, UI_SCREEN_MP);
    ui_status_poll(&m, 0, true);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT(ops > 100);
    TEST_ASSERT_EQ_U32(DISPLAY_GREEN, display_fb16_pixel(&fb, 477, 2));  // badge
    // pitch 22, x0 = 20, box 18 wide: pin 30 (A0) is top-row column 10, x 242-259, y 26-45;
    // pin 1 (A11) bottom-left, bottom row y = 26 + 20 + 10 + 76 + 10 = 142. Red high, green low.
    const display_color_t hi = DISPLAY_RGB(0xD0, 0x20, 0x20);
    const display_color_t lo = DISPLAY_RGB(0x10, 0x90, 0x10);
    TEST_ASSERT_EQ_U32(ui_z80_pin_state(&m, 30) == UI_PIN_HIGH ? hi : lo,
                       display_fb16_pixel(&fb, 243, 27));
    TEST_ASSERT_EQ_U32(ui_z80_pin_state(&m, 1) == UI_PIN_HIGH ? hi : lo,
                       display_fb16_pixel(&fb, 23, 143));
    // pin 29 GND (top-row column 11, x 264) grey
    TEST_ASSERT_EQ_U32(DISPLAY_GREY, display_fb16_pixel(&fb, 265, 27));
    for (int y = 24; y < 170; y++) {  // the body outline: 76 px between the number bands
        TEST_ASSERT((display_fb16_pixel(&fb, 20, y) == DISPLAY_BLACK) == (y >= 56 && y < 132));
    }
    // pin numbers: "1" below the body at the left, "40" above it (grey text)
    bool one = false;
    bool forty = false;
    for (int y = 133; y < 141; y++) {
        for (int x = 20; x < 42; x++) one |= display_fb16_pixel(&fb, x, y) == DISPLAY_GREY;
    }
    for (int y = 47; y < 55; y++) {
        for (int x = 20; x < 42; x++) forty |= display_fb16_pixel(&fb, x, y) == DISPLAY_GREY;
    }
    TEST_ASSERT(one && forty);
    ops = 0;
    ui_status_poll(&m, UI_STATUS_POLL_US, true);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT_EQ_INT(0, ops);
    pod.tgt_power = false;
    pod.tgt_mv = 100;
    ui_status_poll(&m, 2 * UI_STATUS_POLL_US, true);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT(ops > 0 && ops < 30);  // +5V pin and the VCC field
}

static void test_z80_no_pod(void) {
    setup(480, 320);
    ui_screens_select(&scr, UI_SCREEN_MP);
    pod.drop_responses = 1000;
    ui_status_poll(&m, 0, true);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT_EQ_U32(DISPLAY_RED, display_fb16_pixel(&fb, 477, 2));
    TEST_ASSERT_EQ_U32(DISPLAY_LIGHT, display_fb16_pixel(&fb, 243, 27));  // unknown pins
}

static void test_home_tft(void) {
    setup(480, 320);
    ui_screens_select(&scr, UI_SCREEN_STATUS);
    ui_status_poll(&m, 0, true);
    scr.uptime_s = 3725;
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT_EQ_U32(DISPLAY_GREEN, display_fb16_pixel(&fb, 479, 0));  // title bar
    TEST_ASSERT(strstr(scr.field[16].text, "abc1234, up 1:02:05") != NULL);
    TEST_ASSERT(strstr(scr.field[2].text, "firmware 0.3.0") != NULL);
    TEST_ASSERT(strstr(scr.field[5].text, "power 4.95 V (good)") != NULL);
    TEST_ASSERT(strstr(scr.field[10].text, "none") != NULL);
    ops = 0;
    ui_status_poll(&m, UI_STATUS_POLL_US, true);
    ui_screens_draw(&scr, &m, &d);
    TEST_ASSERT(ops > 0 && ops <= 2 * 31);  // only the two link counter rows (31 glyphs each)
}

// An 84 x 48 display gets the compact screens.
static void test_other_sizes(void) {
    setup(480, 320);
    ui_screens_select(&scr, UI_SCREEN_MP);
    ui_status_poll(&m, 0, true);
    static uint8_t mbuf[84 * 6];
    static display_mono_t mono;
    display_mono_init(&mono, mbuf, 84, 48, NULL, NULL);
    ui_screens_draw(&scr, &m, &mono.display);
    TEST_ASSERT(strcmp(scr.field[3].text, "M1 MR IO RD WR") == 0);
    TEST_ASSERT(strcmp(scr.field[4].text, "H  H  H  H  H ") == 0);
    ui_screens_select(&scr, UI_SCREEN_STATUS);
    ui_screens_draw(&scr, &m, &mono.display);  // compact status screen
    TEST_ASSERT(display_mono_pixel(&mono, 83, 0));
    ui_screens_select(&scr, UI_SCREEN_MENU);
    ui_screens_draw(&scr, &m, &mono.display);  // compact menu, no logo
    TEST_ASSERT(strcmp(scr.field[1].text, "F1 STATUS     ") == 0);
}

int main(void) {
    RUN_TEST(test_pinout);
    RUN_TEST(test_pin_states);
    RUN_TEST(test_model_polls_details);
    RUN_TEST(test_screen_names);
    RUN_TEST(test_next_screen);
    RUN_TEST(test_fkeys);
    RUN_TEST(test_menu_tft);
    RUN_TEST(test_button_debounce);
    RUN_TEST(test_z80_tft);
    RUN_TEST(test_z80_no_pod);
    RUN_TEST(test_home_tft);
    RUN_TEST(test_other_sizes);
    return TEST_REPORT();
}
