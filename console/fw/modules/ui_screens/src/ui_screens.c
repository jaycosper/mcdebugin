#include "ui_screens.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ui_logo.h"

// ---- Colours ----------------------------------------------------------------------------------

#define COL_TEXT   DISPLAY_BLACK
#define COL_PAPER  DISPLAY_WHITE
#define COL_LABEL  DISPLAY_BLUE
#define COL_HIGH   DISPLAY_RGB(0xD0, 0x20, 0x20)  // logic-probe colours: red high,
#define COL_LOW    DISPLAY_RGB(0x10, 0x90, 0x10)  // green low,
#define COL_TOGGLE DISPLAY_RGB(0xE0, 0xA0, 0x00)  // yellow pulsing
#define COL_SUPPLY DISPLAY_GREY

// ---- Z80 pin-out --------------------------------------------------------------------------------

enum { SRC_LINE, SRC_INPUT, SRC_POWER, SRC_GROUND };

typedef struct {
    const char *name;
    uint8_t src;
    uint8_t bit;  // POD_PIN_* bit number (SRC_LINE) or POD_PINS_* bit number (SRC_INPUT)
    bool low;     // active low
} z80_pin_t;

static const z80_pin_t kPins[40] = {
    {"A11", SRC_LINE, 11, false},   {"A12", SRC_LINE, 12, false},   {"A13", SRC_LINE, 13, false},
    {"A14", SRC_LINE, 14, false},   {"A15", SRC_LINE, 15, false},   {"CLK", SRC_INPUT, 5, false},
    {"D4", SRC_LINE, 20, false},    {"D3", SRC_LINE, 19, false},    {"D5", SRC_LINE, 21, false},
    {"D6", SRC_LINE, 22, false},    {"+5V", SRC_POWER, 0, false},   {"D2", SRC_LINE, 18, false},
    {"D7", SRC_LINE, 23, false},    {"D0", SRC_LINE, 16, false},    {"D1", SRC_LINE, 17, false},
    {"INT", SRC_INPUT, 1, true},    {"NMI", SRC_INPUT, 2, true},    {"HALT", SRC_LINE, 30, true},
    {"MREQ", SRC_LINE, 25, true},   {"IORQ", SRC_LINE, 26, true},   {"RD", SRC_LINE, 27, true},
    {"WR", SRC_LINE, 28, true},     {"BUSACK", SRC_LINE, 31, true}, {"WAIT", SRC_INPUT, 0, true},
    {"BUSREQ", SRC_INPUT, 4, true}, {"RESET", SRC_INPUT, 3, true},  {"M1", SRC_LINE, 24, true},
    {"RFSH", SRC_LINE, 29, true},   {"GND", SRC_GROUND, 0, false},  {"A0", SRC_LINE, 0, false},
    {"A1", SRC_LINE, 1, false},     {"A2", SRC_LINE, 2, false},     {"A3", SRC_LINE, 3, false},
    {"A4", SRC_LINE, 4, false},     {"A5", SRC_LINE, 5, false},     {"A6", SRC_LINE, 6, false},
    {"A7", SRC_LINE, 7, false},     {"A8", SRC_LINE, 8, false},     {"A9", SRC_LINE, 9, false},
    {"A10", SRC_LINE, 10, false},
};

const char *ui_z80_pin_name(int pin) { return pin >= 1 && pin <= 40 ? kPins[pin - 1].name : "?"; }

bool ui_z80_pin_active_low(int pin) { return pin >= 1 && pin <= 40 && kPins[pin - 1].low; }

ui_pin_kind_t ui_z80_pin_state(const ui_status_t *m, int pin) {
    if (pin < 1 || pin > 40 || m->conn != UI_CONN_OK) {
        return UI_PIN_UNKNOWN;
    }
    const z80_pin_t *p = &kPins[pin - 1];
    pod_pin_state_t st;
    switch (p->src) {
        case SRC_POWER: return m->st.tgt_power ? UI_PIN_POWER : UI_PIN_LOW;
        case SRC_GROUND: return UI_PIN_GROUND;
        case SRC_INPUT: st = pod_pin_state(m->pins.inputs, m->pins.inputs_act, 1u << p->bit); break;
        default: st = pod_pin_state(m->pins.lines, m->pins.lines_act, 1u << p->bit); break;
    }
    if (!m->have_pins) {
        return UI_PIN_UNKNOWN;
    }
    return st == POD_PIN_TOGGLING ? UI_PIN_TOGGLING
                                  : (st == POD_PIN_HIGH ? UI_PIN_HIGH : UI_PIN_LOW);
}

static void pin_look(ui_pin_kind_t k, const char **letter, display_color_t *fg,
                     display_color_t *bg) {
    *fg = DISPLAY_WHITE;
    switch (k) {
        case UI_PIN_HIGH: *letter = "H", *bg = COL_HIGH; break;
        case UI_PIN_LOW: *letter = "L", *bg = COL_LOW; break;
        case UI_PIN_TOGGLING: *letter = DISPLAY_STR_UPDOWN, *bg = COL_TOGGLE, *fg = COL_TEXT; break;
        case UI_PIN_POWER: *letter = "H", *bg = COL_SUPPLY; break;
        case UI_PIN_GROUND: *letter = "L", *bg = COL_SUPPLY; break;
        case UI_PIN_UNKNOWN:
        default: *letter = "?", *bg = DISPLAY_LIGHT, *fg = COL_TEXT; break;
    }
}

// ---- Common -------------------------------------------------------------------------------------

static const char *const kNames[UI_SCREEN_COUNT] = {"menu", "status", "mp"};

// function key labels per screen, F1..F4
static const char *const kSoftkeys[UI_SCREEN_COUNT][UI_SOFTKEYS] = {
    [UI_SCREEN_MENU] = {"STATUS", "MP", NULL, NULL},
    [UI_SCREEN_STATUS] = {NULL, NULL, NULL, "BACK"},
    [UI_SCREEN_MP] = {NULL, NULL, NULL, "BACK"},
};

const char *ui_screen_name(ui_screen_t screen) {
    return screen < UI_SCREEN_COUNT ? kNames[screen] : "?";
}

bool ui_screen_parse(const char *name, ui_screen_t *out) {
    for (int i = 0; i < UI_SCREEN_COUNT; i++) {
        if (strcmp(name, kNames[i]) == 0) {
            *out = (ui_screen_t)i;
            return true;
        }
    }
    // earlier names of status and mp
    if (strcmp(name, "home") == 0) {
        *out = UI_SCREEN_STATUS;
        return true;
    }
    if (strcmp(name, "z80") == 0) {
        *out = UI_SCREEN_MP;
        return true;
    }
    return false;
}

const char *ui_screens_softkey(ui_screen_t screen, int fkey) {
    if (screen >= UI_SCREEN_COUNT || fkey < 0 || fkey >= UI_SOFTKEYS) {
        return NULL;
    }
    return kSoftkeys[screen][fkey];
}

bool ui_screens_fkey(ui_screens_t *s, int fkey) {
    const char *k = ui_screens_softkey(s->screen, fkey);
    ui_screen_t to;
    if (k == NULL) {
        return false;
    }
    if (strcmp(k, "BACK") == 0) {
        to = UI_SCREEN_MENU;
    } else if (strcmp(k, "STATUS") == 0) {
        to = UI_SCREEN_STATUS;
    } else if (strcmp(k, "MP") == 0) {
        to = UI_SCREEN_MP;
    } else {
        return false;
    }
    ui_screens_select(s, to);
    return true;
}

bool ui_screens_back(ui_screens_t *s) {
    if (s->screen == UI_SCREEN_MENU) {
        return false;
    }
    ui_screens_select(s, UI_SCREEN_MENU);
    return true;
}

void ui_screens_init(ui_screens_t *s, const char *console_version) {
    memset(s, 0, sizeof *s);
    s->screen = UI_SCREEN_MENU;
    s->console_version = console_version;
    s->full = true;
}

void ui_screens_invalidate(ui_screens_t *s) { s->full = true; }

void ui_screens_select(ui_screens_t *s, ui_screen_t screen) {
    if (screen < UI_SCREEN_COUNT) {
        s->screen = screen;
        s->full = true;
    }
}

void ui_screens_next(ui_screens_t *s) {
    ui_screens_select(s, (ui_screen_t)((s->screen + 1) % UI_SCREEN_COUNT));
}

bool ui_button_update(ui_button_t *b, bool down, uint32_t now_us) {
    if (down != b->raw) {
        b->raw = down;
        b->since_us = now_us;
        return false;
    }
    if (down != b->stable && now_us - b->since_us >= UI_BUTTON_DEBOUNCE_US) {
        b->stable = down;
        return down;
    }
    return false;
}

// A text field: drawn only if its text or colours changed (or on a full redraw). Padded or cut
// to cols characters, so the previous text is always covered.
static void field(ui_screens_t *s, display_t *d, int id, int x, int y, int cols, int scale,
                  display_color_t fg, display_color_t bg, const char *fmt, ...)
    __attribute__((format(printf, 10, 11)));

static void field(ui_screens_t *s, display_t *d, int id, int x, int y, int cols, int scale,
                  display_color_t fg, display_color_t bg, const char *fmt, ...) {
    char t[UI_FIELD_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    if (cols > UI_FIELD_LEN - 1) {
        cols = UI_FIELD_LEN - 1;
    }
    size_t n = strlen(t);
    if (n > (size_t)cols) {
        n = (size_t)cols;
    }
    memset(t + n, ' ', (size_t)cols - n);
    t[cols] = '\0';
    ui_field_t *f = &s->field[id];
    if (!s->full && f->fg == fg && f->bg == bg && strcmp(f->text, t) == 0) {
        return;
    }
    display_text(d, x, y, t, fg, bg, scale);
    memcpy(f->text, t, (size_t)cols + 1u);
    f->fg = fg;
    f->bg = bg;
}

static display_color_t conn_color(ui_conn_t c) {
    switch (c) {
        case UI_CONN_OK: return DISPLAY_GREEN;
        case UI_CONN_NO_REPLY:
        case UI_CONN_ERROR: return DISPLAY_RED;
        case UI_CONN_LINK_OFF:
        case UI_CONN_POD_OFF: return DISPLAY_YELLOW;
        case UI_CONN_PWR_FAULT: return DISPLAY_RED;
        case UI_CONN_UNKNOWN: break;
    }
    return DISPLAY_GREY;
}

static const char *badge_text(const ui_status_t *m) {
    switch (m->conn) {
        case UI_CONN_OK: return m->fake ? "FAKE POD" : "LINKED OK";
        case UI_CONN_NO_REPLY: return "NO POD";
        case UI_CONN_ERROR: return "LINK ERR";
        case UI_CONN_LINK_OFF: return "LINK OFF";
        case UI_CONN_POD_OFF: return "POD OFF";
        case UI_CONN_PWR_FAULT: return "PWR FAULT";
        case UI_CONN_UNKNOWN: break;
    }
    return "WAIT";
}

static bool ok(const ui_status_t *m) { return m->conn == UI_CONN_OK; }

static const char *mode_name(uint8_t mode) {
    switch (mode) {
        case POD_MODE_TEST: return "TEST";
        case POD_MODE_RUN: return "RUN";
        case POD_MODE_STOP: return "STOP";
        default: return "?";
    }
}

// "4.00 MHz", "no target", "--"
static void clock_text(const ui_status_t *m, char *t, size_t n) {
    uint32_t hz = ok(m) && m->have_clock ? pod_clock_hz(&m->clk) : 0;
    if (!ok(m) || !m->have_clock) {
        snprintf(t, n, "--");
    } else if (hz == 0) {
        snprintf(t, n, "no target");
    } else {
        snprintf(t, n, "%lu.%02lu MHz", (unsigned long)(hz / 1000000u),
                 (unsigned long)(hz % 1000000u / 10000u));
    }
}

static void fw_text(const ui_status_t *m, char *t, size_t n) {
    snprintf(t, n, "%u.%u.%u %07lx%s", m->st.fw_major, m->st.fw_minor, m->st.fw_patch,
             (unsigned long)m->st.git_hash, m->st.git_state ? "+" : "");
}

static void test_text(const ui_status_t *m, char *t, size_t n) {
    const pod_test_status_t *ts = &m->test;
    if (!ok(m) || !m->have_test) {
        snprintf(t, n, "--");
    } else if (ts->kind == PODT_NONE) {
        snprintf(t, n, "none");
    } else {
        snprintf(t, n, "%s %s, pass %lu, err %lu", pod_test_kind_str(ts->kind),
                 ts->running ? "running" : (ts->done ? "done" : "stopped"),
                 (unsigned long)ts->passes, (unsigned long)ts->err_count);
    }
}

// ---- Z80 monitor, TFT -------------------------------------------------------------------------

typedef struct {
    int s;      // text scale of header and info rows
    int pitch;  // pin spacing
    int box_w, box_h, ls;
    int x0;  // left edge of the pin row and the body
    int y_top, body_top, body_bot, y_bot, y_info, row_h;
} z80_layout_t;

// Body height: the longest name (6 characters, vertical, 36 px) on one side and the longest
// opposite it (4 characters) leave a gap; the middle columns have names of at most 3 characters,
// which leaves room for "Z80" at scale 3 between them.
#define BODY_PX 76
#define NUM_PX  10  // band between a pin box and the body, holding the pin number

static void z80_layout(const display_t *d, z80_layout_t *l) {
    l->s = 2;
    l->pitch = (d->width - 8) / 20;
    l->pitch = l->pitch > 22 ? 22 : l->pitch;
    l->box_w = l->pitch - 4;
    l->ls = l->box_w >= 14 ? 2 : 1;
    l->box_h = DISPLAY_FONT_H * l->ls + 4;
    l->x0 = (d->width - 20 * l->pitch) / 2;
    l->row_h = DISPLAY_FONT_H * l->s + 4;
    l->y_top = 2 + DISPLAY_FONT_H * l->s + 8;
    l->body_top = l->y_top + l->box_h + NUM_PX;
    l->body_bot = l->body_top + BODY_PX;
    l->y_bot = l->body_bot + NUM_PX;
    l->y_info = l->y_bot + l->box_h + 12;
}

// Column (0 = left) of a pin: notch on the left, pins 1-20 along the bottom from the left,
// 21-40 along the top from the right.
static int pin_column(int pin) { return pin <= 20 ? pin - 1 : 40 - pin; }

static int pin_x(const z80_layout_t *l, int pin) {
    return l->x0 + pin_column(pin) * l->pitch + (l->pitch - l->box_w) / 2;
}

static void z80_static(display_t *d, const z80_layout_t *l) {
    display_clear(d, COL_PAPER);
    const int bx = l->x0;
    const int bw = 20 * l->pitch;
    display_rect(d, bx, l->body_top, bw, BODY_PX, 2, COL_TEXT);
    // notch: a half disc of radius 8 on the left edge (pin 1 is below it, bottom left)
    static const uint8_t kNotch[17] = {2, 4, 5, 6, 7, 7, 8, 8, 8, 8, 8, 7, 7, 6, 5, 4, 2};
    for (int i = 0; i < 17; i++) {
        display_fill_rect(d, bx, l->body_top + BODY_PX / 2 - 8 + i, kNotch[i], 1, COL_TEXT);
    }
    display_text(d, bx + (bw - 3 * DISPLAY_FONT_W * 3) / 2, l->body_top + BODY_PX / 2 - 12, "Z80",
                 COL_TEXT, COL_PAPER, 3);
    for (int pin = 1; pin <= 40; pin++) {
        const bool top = pin > 20;
        const int cx = pin_x(l, pin) + l->box_w / 2;
        // pin number, between the state box and the body
        char num[4];
        snprintf(num, sizeof num, "%d", pin);
        display_text(d, cx - (int)strlen(num) * DISPLAY_FONT_W / 2 + 1,
                     top ? l->y_top + l->box_h + 1 : l->body_bot + 1, num, COL_SUPPLY, COL_PAPER,
                     1);
        // name inside the body, reading upwards, next to its pin
        const char *name = kPins[pin - 1].name;
        const int len = (int)strlen(name) * DISPLAY_FONT_W;
        const int ny = top ? l->body_top + 4 + len : l->body_bot - 4;
        display_text_up(d, cx - 4, ny, name, COL_TEXT, COL_PAPER, 1);
        if (kPins[pin - 1].low) {  // overbar: the tops of the letters face left
            display_fill_rect(d, cx - 6, ny - len, 1, len, COL_TEXT);
        }
    }
    display_rect(d, d->width / 2 + 4, l->y_info - 4, d->width / 2 - 6, 3 * l->row_h + 6, 1,
                 COL_LABEL);
}

static void pin_cell(display_t *d, const z80_layout_t *l, int pin, ui_pin_kind_t k) {
    const char *letter;
    display_color_t fg;
    display_color_t bg;
    pin_look(k, &letter, &fg, &bg);
    const int x = pin_x(l, pin);
    const int y = pin > 20 ? l->y_top : l->y_bot;
    display_fill_rect(d, x, y, l->box_w, l->box_h, bg);
    display_text(d, x + (l->box_w - 5 * l->ls) / 2, y + 2, letter, fg, bg, l->ls);
}

enum { Z_CLOCK, Z_BADGE, Z_VCC, Z_MODE, Z_BUS, Z_TEST, Z_NAME, Z_HW, Z_FW };

static void z80_draw_tft(ui_screens_t *s, const ui_status_t *m, display_t *d) {
    z80_layout_t l;
    z80_layout(d, &l);
    if (s->full) {
        z80_static(d, &l);
        memset(s->pin_shown, 0xFF, sizeof s->pin_shown);
    }
    const int cw = DISPLAY_FONT_W * l.s;
    char t[UI_FIELD_LEN];

    clock_text(m, t, sizeof t);
    field(s, d, Z_CLOCK, 4, 2, 16, l.s, COL_TEXT, COL_PAPER, "CLK %s", t);
    const display_color_t bc = conn_color(m->conn);
    field(s, d, Z_BADGE, d->width - 11 * cw - 2, 2, 11, l.s, DISPLAY_WHITE, bc, " %s",
          badge_text(m));

    for (int pin = 1; pin <= 40; pin++) {
        ui_pin_kind_t k = ui_z80_pin_state(m, pin);
        if (s->pin_shown[pin - 1] != (uint8_t)k) {
            pin_cell(d, &l, pin, k);
            s->pin_shown[pin - 1] = (uint8_t)k;
        }
    }

    const int lcols = (d->width / 2 - 8) / cw;
    int y = l.y_info;
    if (ok(m)) {
        field(s, d, Z_VCC, 4, y, lcols, l.s, m->st.tgt_power ? COL_TEXT : COL_HIGH, COL_PAPER,
              "VCC: %u.%02uV%s", m->st.tgt_mv / 1000u, m->st.tgt_mv % 1000u / 10u,
              m->st.tgt_power ? "" : " LOW");
        field(s, d, Z_MODE, 4, y + l.row_h, lcols, l.s, COL_TEXT, COL_PAPER, "MODE: %s",
              mode_name(m->st.mode));
    } else {
        field(s, d, Z_VCC, 4, y, lcols, l.s, COL_TEXT, COL_PAPER, "VCC: --");
        field(s, d, Z_MODE, 4, y + l.row_h, lcols, l.s, COL_TEXT, COL_PAPER, "MODE: --");
    }
    if (ok(m) && m->have_pins) {
        field(s, d, Z_BUS, 4, y + 2 * l.row_h, lcols, l.s, COL_TEXT, COL_PAPER, "A:%04X D:%02X",
              (unsigned)POD_PINS_ADDR(m->pins.lines), (unsigned)POD_PINS_DATA(m->pins.lines));
    } else {
        field(s, d, Z_BUS, 4, y + 2 * l.row_h, lcols, l.s, COL_TEXT, COL_PAPER, "A:---- D:--");
    }
    test_text(m, t, sizeof t);
    field(s, d, Z_TEST, 4, y + 3 * l.row_h, lcols, l.s, COL_TEXT, COL_PAPER, "TEST: %s", t);

    // connected board: name, hardware version, firmware version
    const int bx = d->width / 2 + 8;
    const int by = l.y_info;
    const int bcols = (d->width - bx - 6) / cw;
    if (ok(m)) {
        fw_text(m, t, sizeof t);
        field(s, d, Z_NAME, bx, by, bcols, l.s, COL_LABEL, COL_PAPER, "%s",
              m->st.pod_type == 1u ? "Z80 POD" : "POD ?");
        field(s, d, Z_HW, bx, by + l.row_h, bcols, l.s, COL_TEXT, COL_PAPER, "HW n/a");
        field(s, d, Z_FW, bx, by + 2 * l.row_h, bcols, l.s, COL_TEXT, COL_PAPER, "FW %s", t);
    } else {
        field(s, d, Z_NAME, bx, by, bcols, l.s, COL_LABEL, COL_PAPER, "no pod");
        field(s, d, Z_HW, bx, by + l.row_h, bcols, l.s, COL_TEXT, COL_PAPER, " ");
        field(s, d, Z_FW, bx, by + 2 * l.row_h, bcols, l.s, COL_TEXT, COL_PAPER, " ");
    }
}

// ---- Z80 monitor, small display (14 x 6 characters) -----------------------------------------

static char pin_char(ui_pin_kind_t k) {
    switch (k) {
        case UI_PIN_HIGH:
        case UI_PIN_POWER: return 'H';
        case UI_PIN_LOW:
        case UI_PIN_GROUND: return 'L';
        case UI_PIN_TOGGLING: return DISPLAY_CHAR_UPDOWN;
        case UI_PIN_UNKNOWN:
        default: return '?';
    }
}

static void z80_draw_small(ui_screens_t *s, const ui_status_t *m, display_t *d) {
    if (s->full) {
        display_clear(d, COL_PAPER);
    }
    static const char *const kShort[] = {"WAIT", "OK", "NOPOD", "ERR", "OFF", "PWROFF", "PWRFLT"};
    const display_color_t bc = conn_color(m->conn);
    field(s, d, 0, 0, 0, 14, 1, DISPLAY_WHITE, bc, "Z80 %10s",
          m->conn == UI_CONN_OK && m->fake ? "FAKE" : kShort[m->conn]);
    char t[UI_FIELD_LEN];
    clock_text(m, t, sizeof t);
    field(s, d, 1, 0, 8, 14, 1, COL_TEXT, COL_PAPER, "CLK %s", t);
    if (ok(m) && m->have_pins) {
        field(s, d, 2, 0, 16, 14, 1, COL_TEXT, COL_PAPER, "A %04X  D %02X",
              (unsigned)POD_PINS_ADDR(m->pins.lines), (unsigned)POD_PINS_DATA(m->pins.lines));
    } else {
        field(s, d, 2, 0, 16, 14, 1, COL_TEXT, COL_PAPER, "A ----  D --");
    }
    field(s, d, 3, 0, 24, 14, 1, COL_LABEL, COL_PAPER, "M1 MR IO RD WR");
    static const int kCtl[5] = {27, 19, 20, 21, 22};
    char st[16];
    memset(st, ' ', sizeof st);
    for (int i = 0; i < 5; i++) {
        st[i * 3] = pin_char(ui_z80_pin_state(m, kCtl[i]));
    }
    st[14] = '\0';
    field(s, d, 4, 0, 32, 14, 1, COL_TEXT, COL_PAPER, "%s", st);
    if (ok(m)) {
        field(s, d, 5, 0, 40, 14, 1, COL_TEXT, COL_PAPER, "%u.%02uV %s", m->st.tgt_mv / 1000u,
              m->st.tgt_mv % 1000u / 10u, mode_name(m->st.mode));
    } else {
        field(s, d, 5, 0, 40, 14, 1, COL_TEXT, COL_PAPER, "--");
    }
}

// ---- Home, TFT ----------------------------------------------------------------------------------

#define HOME_LABEL_COLS 9

static void home_row(ui_screens_t *s, display_t *d, int row, const char *label, int scale,
                     const char *fmt, ...) __attribute__((format(printf, 6, 7)));

// One row: a label (static, drawn on full redraws) and a value field (id = row). 17 rows; on a
// 320-line TFT they leave the bottom UI_SOFTKEY_BAR_H lines to the function key bar.
static void home_row(ui_screens_t *s, display_t *d, int row, const char *label, int scale,
                     const char *fmt, ...) {
    const int rh = DISPLAY_FONT_H * scale + (d->height - UI_SOFTKEY_BAR_H >= 17 * 18 ? 2 : 1);
    const int cw = DISPLAY_FONT_W * scale;
    const int y = row * rh + 2;
    if (s->full && label != NULL) {
        display_text(d, 0, y, label, COL_LABEL, COL_PAPER, scale);
    }
    char t[UI_FIELD_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    field(s, d, row, HOME_LABEL_COLS * cw, y, d->width / cw - HOME_LABEL_COLS, scale, COL_TEXT,
          COL_PAPER, "%s", t);
}

static void home_draw_tft(ui_screens_t *s, const ui_status_t *m, display_t *d) {
    const int scale = d->width / (DISPLAY_FONT_W * 2) >= 38 ? 2 : 1;
    const int cw = DISPLAY_FONT_W * scale;
    const int cols = d->width / cw;
    if (s->full) {
        display_clear(d, COL_PAPER);
    }
    const display_color_t bc = conn_color(m->conn);
    char badge[24];
    snprintf(badge, sizeof badge, "%s", badge_text(m));
    field(s, d, 0, 0, 0, cols, scale, DISPLAY_WHITE, bc, " McDebugin%*s ",
          cols - 11 > 0 ? cols - 11 : 0, badge);
    // keep the title bar full width below the text
    if (s->full) {
        display_fill_rect(d, cols * cw, 0, d->width - cols * cw, DISPLAY_FONT_H * scale, bc);
    }

    char t[UI_FIELD_LEN];
    const bool k = ok(m);
    const pod_status_info_t *st = &m->st;
    fw_text(m, t, sizeof t);
    home_row(s, d, 1, "POD", scale, "%s",
             k ? (st->pod_type == 1u ? "Z80 pod" : "unknown pod") : "--");
    home_row(s, d, 2, NULL, scale, k ? "firmware %s" : "--", t);
    home_row(s, d, 3, NULL, scale, k ? "mode %s%s" : "--", mode_name(st->mode),
             st->test_running ? ", test running" : "");
    home_row(s, d, 4, NULL, scale, k ? "link rx err %u, dropped %u/%u" : "--", st->link_rx_errors,
             st->link_dropped_cmds, st->link_dropped_rsps);

    home_row(s, d, 5, "TARGET", scale, k ? "power %u.%02u V %s" : "--", st->tgt_mv / 1000u,
             st->tgt_mv % 1000u / 10u, st->tgt_power ? "(good)" : "(off/low)");
    clock_text(m, t, sizeof t);
    home_row(s, d, 6, NULL, scale, "clock %s%s", t,
             k && m->have_clock ? (m->clk.internal ? ", pod internal" : ", from target") : "");
    if (k && m->have_clock) {
        home_row(s, d, 7, NULL, scale, "clock losses %u, glitches %u", m->clk.losses,
                 m->clk.glitches);
    } else {
        home_row(s, d, 7, NULL, scale, " ");
    }
    if (k && m->have_pins) {
        const uint32_t w = m->pins.lines;
        const uint8_t in = m->pins.inputs;
        home_row(s, d, 8, NULL, scale, "bus A=%04X D=%02X probe %u", (unsigned)POD_PINS_ADDR(w),
                 (unsigned)POD_PINS_DATA(w), (in & POD_PINS_PROBE) ? 1u : 0u);
        home_row(s, d, 9, NULL, scale, "WAIT %c INT %c NMI %c RES %c BRQ %c",
                 pin_char(ui_z80_pin_state(m, 24)), pin_char(ui_z80_pin_state(m, 16)),
                 pin_char(ui_z80_pin_state(m, 17)), pin_char(ui_z80_pin_state(m, 26)),
                 pin_char(ui_z80_pin_state(m, 25)));
    } else {
        home_row(s, d, 8, NULL, scale, "bus --");
        home_row(s, d, 9, NULL, scale, " ");
    }

    test_text(m, t, sizeof t);
    home_row(s, d, 10, "TEST", scale, "%s", t);
    const pod_test_status_t *ts = &m->test;
    if (k && m->have_test && ts->kind != PODT_NONE && ts->err_count > 0) {
        home_row(s, d, 11, NULL, scale, "first error %04X: exp %02X got %02X", ts->first_err.addr,
                 ts->first_err.expected, ts->first_err.actual);
    } else if (k && m->have_test && (ts->kind == PODT_ROM_CRC || ts->kind == PODT_READ_LOOP)) {
        home_row(s, d, 11, NULL, scale, "CRC %08lX%s", (unsigned long)ts->crc_last,
                 ts->crc_changed ? " (changed!)" : "");
    } else {
        home_row(s, d, 11, NULL, scale, " ");
    }

    const pod_idle_cfg_t *id = &m->idle;
    if (k && m->have_idle && id->wd_en) {
        home_row(s, d, 12, "IDLE", scale, "kick %s%04X=%02X /%lu us, %lu",
                 id->wd_space == POD_SPACE_IO ? "io:" : "", id->wd_addr, id->wd_value,
                 (unsigned long)id->wd_period_us, (unsigned long)id->kicks);
    } else {
        home_row(s, d, 12, "IDLE", scale, k && m->have_idle ? "kick off" : "--");
    }
    if (k && m->have_idle && id->refresh_en) {
        home_row(s, d, 13, NULL, scale, "refresh on, M1 at %04X", id->refresh_addr);
    } else {
        home_row(s, d, 13, NULL, scale, k && m->have_idle ? "refresh off" : " ");
    }

    const pod_client_stats_t *cs = &m->cmd.client->stats;
    home_row(s, d, 14, "LINK", scale, "%s, pod power %s, sent %lu, retries %lu",
             m->fake ? "fake" : "real", ui_power_str(m), (unsigned long)cs->sends,
             (unsigned long)cs->retries);
    home_row(s, d, 15, NULL, scale, "crc %lu frm %lu tmo %lu, polls %lu/%lu",
             (unsigned long)cs->rx_crc, (unsigned long)cs->rx_framing, (unsigned long)cs->timeouts,
             (unsigned long)m->polls, (unsigned long)m->fails);
    const uint32_t up = s->uptime_s;
    home_row(s, d, 16, "CONSOLE", scale, "%s, up %lu:%02lu:%02lu",
             s->console_version != NULL ? s->console_version : "?", (unsigned long)(up / 3600u),
             (unsigned long)(up / 60u % 60u), (unsigned long)(up % 60u));
}

// ---- Menu -------------------------------------------------------------------------------------

// The logo as colour runs; transparent runs are left as they are (the screen was cleared).
static void logo_draw(display_t *d, int x0, int y0) {
    for (int y = 0; y < UI_LOGO_HEIGHT; y++) {
        int x = x0;
        for (unsigned i = ui_logo_row[y]; i < ui_logo_row[y + 1]; i += 2) {
            const int n = ui_logo_runs[i];
            const unsigned c = ui_logo_runs[i + 1];
            if (c != 0 && c < UI_LOGO_COLORS) {
                display_fill_rect(d, x, y0 + y, n, 1, ui_logo_palette[c]);
            }
            x += n;
        }
    }
}

enum { M_TITLE, M_VERSION };

static void menu_draw_tft(ui_screens_t *s, const ui_status_t *m, display_t *d) {
    const int scale = 2;
    const int cw = DISPLAY_FONT_W * scale;
    const int cols = d->width / cw;
    const int bottom = d->height - UI_SOFTKEY_BAR_H;
    const int text_h = DISPLAY_FONT_H * scale;
    if (s->full) {
        display_clear(d, COL_PAPER);
    }
    const display_color_t bc = conn_color(m->conn);
    field(s, d, M_TITLE, 0, 0, cols, scale, DISPLAY_WHITE, bc, " McDebugin%*s ",
          cols - 11 > 0 ? cols - 11 : 0, badge_text(m));
    // logo centred between the title bar and the version line, if it fits
    const int y_ver = bottom - text_h - 6;
    if (s->full) {
        display_fill_rect(d, cols * cw, 0, d->width - cols * cw, text_h, bc);
        const int room = y_ver - text_h;
        if (d->width >= UI_LOGO_WIDTH && room >= UI_LOGO_HEIGHT) {
            logo_draw(d, (d->width - UI_LOGO_WIDTH) / 2, text_h + (room - UI_LOGO_HEIGHT) / 2);
        }
    }
    char t[UI_FIELD_LEN];
    char line[2 * UI_FIELD_LEN];
    if (ok(m)) {
        fw_text(m, t, sizeof t);
    } else {
        snprintf(t, sizeof t, "--");
    }
    snprintf(line, sizeof line, "console %s  pod %s",
             s->console_version != NULL ? s->console_version : "?", t);
    // centred, in a full-width field so a shorter text covers a longer one
    const int n = (int)strlen(line);
    const int pad = n < cols ? (cols - n) / 2 : 0;
    field(s, d, M_VERSION, (d->width - cols * cw) / 2, y_ver, cols, scale, COL_TEXT, COL_PAPER,
          "%*s%s", pad, "", line);
}

static void menu_draw_small(ui_screens_t *s, const ui_status_t *m, display_t *d) {
    if (s->full) {
        display_clear(d, COL_PAPER);
    }
    field(s, d, 0, 0, 0, 14, 1, DISPLAY_WHITE, conn_color(m->conn), "McDebugin");
    field(s, d, 1, 0, 24, 14, 1, COL_TEXT, COL_PAPER, "F1 STATUS");
    field(s, d, 2, 0, 32, 14, 1, COL_TEXT, COL_PAPER, "F2 MP");
}

// ---- Function key bar ---------------------------------------------------------------------------

static void softkey_bar(const ui_screens_t *s, display_t *d) {
    const int y0 = d->height - UI_SOFTKEY_BAR_H;
    const int w = d->width / UI_SOFTKEYS;
    display_fill_rect(d, 0, y0, d->width, UI_SOFTKEY_BAR_H, COL_PAPER);
    display_fill_rect(d, 0, y0, d->width, 1, COL_SUPPLY);
    for (int i = 0; i < UI_SOFTKEYS; i++) {
        const char *label = ui_screens_softkey(s->screen, i);
        if (label == NULL) {
            continue;
        }
        const int x = i * w;
        display_fill_rect(d, x + 4, y0 + 4, w - 8, UI_SOFTKEY_BAR_H - 6, COL_LABEL);
        const int tw = (int)strlen(label) * DISPLAY_FONT_W * 2;
        display_text(d, x + (w - tw) / 2, y0 + 4 + (UI_SOFTKEY_BAR_H - 6 - 16) / 2, label,
                     DISPLAY_WHITE, COL_LABEL, 2);
    }
}

// ---- Entry --------------------------------------------------------------------------------------

#define TFT_MIN_WIDTH 240

void ui_screens_draw(ui_screens_t *s, ui_status_t *m, display_t *d) {
    if (d->width != s->shown_width || d->height != s->shown_height) {
        s->full = true;
    }
    const bool small = d->width < TFT_MIN_WIDTH;
    if (s->screen == UI_SCREEN_STATUS && small) {
        if (s->full) {
            ui_status_invalidate(m);
        }
        ui_status_draw(m, d);  // flushes
    } else {
        const bool full = s->full;
        if (s->screen == UI_SCREEN_MP) {
            small ? z80_draw_small(s, m, d) : z80_draw_tft(s, m, d);
        } else if (s->screen == UI_SCREEN_MENU) {
            small ? menu_draw_small(s, m, d) : menu_draw_tft(s, m, d);
        } else {
            home_draw_tft(s, m, d);
        }
        if (full && !small) {
            softkey_bar(s, d);
        }
        display_flush(d);
    }
    s->full = false;
    s->shown_width = d->width;
    s->shown_height = d->height;
}
