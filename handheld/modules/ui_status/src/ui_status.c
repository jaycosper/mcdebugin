#include "ui_status.h"

#include <stdio.h>
#include <string.h>

void ui_status_init(ui_status_t *u, pod_client_t *client, bool fake) {
    memset(u, 0, sizeof *u);
    pod_cmd_init(&u->cmd, client);
    u->fake = fake;
    u->conn = UI_CONN_UNKNOWN;
    u->last = POD_RES_OK;
}

// The rest of the model, after a good GET_STATUS.
static void poll_details(ui_status_t *u) {
    u->have_clock = pod_cmd_get_clock(&u->cmd, &u->clk) == POD_RES_OK;
    u->have_pins = true;
    u->lines_high = u->lines_low = 0;
    u->inputs_high = u->inputs_low = 0;
    for (unsigned i = 0; i < UI_PIN_SAMPLES && u->have_pins; i++) {
        u->have_pins = pod_cmd_get_pins(&u->cmd, &u->pins) == POD_RES_OK;
        u->lines_high |= u->pins.lines;
        u->lines_low |= ~u->pins.lines;
        u->inputs_high |= u->pins.inputs;
        u->inputs_low |= (uint8_t)~u->pins.inputs;
    }
    u->have_test = pod_cmd_get_test_status(&u->cmd, &u->test) == POD_RES_OK;
    u->have_idle = pod_cmd_get_idle(&u->cmd, &u->idle) == POD_RES_OK;
}

bool ui_status_poll(ui_status_t *u, uint32_t now_us, bool link_on) {
    u->now_us = now_us;
    if (!link_on && !u->fake) {
        bool changed = u->conn != UI_CONN_LINK_OFF;
        u->conn = UI_CONN_LINK_OFF;
        return changed;
    }
    if (u->polls != 0 && u->conn != UI_CONN_LINK_OFF &&
        now_us - u->last_poll_us < UI_STATUS_POLL_US) {
        return false;
    }
    u->last_poll_us = now_us;
    u->polls++;
    pod_status_info_t st;
    u->last = pod_cmd_get_status(&u->cmd, &st);
    u->pod_err = u->cmd.err;
    if (u->last == POD_RES_OK) {
        u->conn = UI_CONN_OK;
        u->st = st;
        u->have_status = true;
        u->ever_ok = true;
        u->last_ok_us = now_us;
        poll_details(u);
    } else {
        u->fails++;
        u->conn = u->last == POD_RES_TIMEOUT ? UI_CONN_NO_REPLY : UI_CONN_ERROR;
    }
    return true;
}

const char *ui_conn_str(ui_conn_t c) {
    switch (c) {
        case UI_CONN_OK: return "CONNECTED";
        case UI_CONN_NO_REPLY: return "NO POD";
        case UI_CONN_ERROR: return "LINK ERROR";
        case UI_CONN_LINK_OFF: return "LINK OFF";
        case UI_CONN_UNKNOWN: break;
    }
    return "WAITING";
}

static const char *mode_str(uint8_t mode) {
    switch (mode) {
        case POD_MODE_TEST: return "TEST";
        case POD_MODE_RUN: return "RUN";
        case POD_MODE_STOP: return "STOP";
        default: return "?";
    }
}

// Copy text into a row, padded or cut to exactly UI_STATUS_COLS characters.
static void set_row(char row[UI_STATUS_COLS + 1], const char *text) {
    size_t n = strlen(text);
    if (n > UI_STATUS_COLS) {
        n = UI_STATUS_COLS;
    }
    memcpy(row, text, n);
    memset(row + n, ' ', UI_STATUS_COLS - n);
    row[UI_STATUS_COLS] = '\0';
}

static void pod_rows(const ui_status_t *u, char lines[UI_STATUS_ROWS][UI_STATUS_COLS + 1]) {
    const pod_status_info_t *st = &u->st;
    char t[32];
    if (st->pod_type == 1u) {
        snprintf(t, sizeof t, "Z80 pod v%u.%u.%u", st->fw_major, st->fw_minor, st->fw_patch);
    } else {
        snprintf(t, sizeof t, "pod %u v%u.%u.%u", st->pod_type, st->fw_major, st->fw_minor,
                 st->fw_patch);
    }
    set_row(lines[1], t);
    snprintf(t, sizeof t, "mode %s%s", mode_str(st->mode), st->test_running ? " busy" : "");
    set_row(lines[2], t);
    set_row(lines[3], st->clk_internal  ? "clk internal"
                      : st->clk_present ? "clk target"
                                        : "clk none");
    snprintf(t, sizeof t, "tgt %u.%02uV %s", st->tgt_mv / 1000u, st->tgt_mv % 1000u / 10u,
             st->tgt_power ? "ok" : "off");
    set_row(lines[4], t);
    unsigned errs = (unsigned)st->link_rx_errors + st->link_dropped_cmds + st->link_dropped_rsps;
    snprintf(t, sizeof t, "pod link err %u", errs);
    set_row(lines[5], t);
}

static void problem_rows(const ui_status_t *u, char lines[UI_STATUS_ROWS][UI_STATUS_COLS + 1]) {
    char t[32];
    if (u->conn == UI_CONN_LINK_OFF) {
        set_row(lines[1], "transceivers");
        set_row(lines[2], "are off:");
        set_row(lines[3], "'link on'");
        return;
    }
    if (u->conn == UI_CONN_UNKNOWN) {
        return;
    }
    if (u->last == POD_RES_POD_ERROR) {
        snprintf(t, sizeof t, "pod err %u", u->pod_err);
    } else {
        snprintf(t, sizeof t, "%s", pod_result_str(u->last));
    }
    set_row(lines[1], t);
    if (u->ever_ok) {
        snprintf(t, sizeof t, "lost %lus", (unsigned long)((u->now_us - u->last_ok_us) / 1000000u));
    } else {
        snprintf(t, sizeof t, "never answered");
    }
    set_row(lines[2], t);
    snprintf(t, sizeof t, "fails %lu", (unsigned long)u->fails);
    set_row(lines[3], t);
    if (u->conn == UI_CONN_NO_REPLY) {
        set_row(lines[4], "check cable");
        set_row(lines[5], "and pod power");
    }
}

void ui_status_lines(const ui_status_t *u, char lines[UI_STATUS_ROWS][UI_STATUS_COLS + 1]) {
    for (int r = 0; r < UI_STATUS_ROWS; r++) {
        set_row(lines[r], "");
    }
    char t[32];
    snprintf(t, sizeof t, "%-10s%4s", ui_conn_str(u->conn), u->fake ? "fake" : "real");
    set_row(lines[0], t);
    if (u->conn == UI_CONN_OK) {
        pod_rows(u, lines);
    } else {
        problem_rows(u, lines);
    }
}

static display_color_t title_color(ui_conn_t c) {
    switch (c) {
        case UI_CONN_OK: return DISPLAY_GREEN;
        case UI_CONN_NO_REPLY:
        case UI_CONN_ERROR: return DISPLAY_RED;
        case UI_CONN_LINK_OFF: return DISPLAY_YELLOW;
        case UI_CONN_UNKNOWN: break;
    }
    return DISPLAY_GREY;
}

// Every pixel is written once per full redraw (text cells with their background, then the
// margins), with no clear first, so panels that draw straight to the glass do not flicker. Later
// redraws send only the rows whose text or colour changed: on a 480 x 320 SPI TFT a full redraw
// takes ~0.2 s, a changed row ~15 ms.
void ui_status_draw(ui_status_t *u, display_t *d) {
    char lines[UI_STATUS_ROWS][UI_STATUS_COLS + 1];
    ui_status_lines(u, lines);
    int sx = d->width / (UI_STATUS_COLS * DISPLAY_FONT_W);
    int sy = d->height / (UI_STATUS_ROWS * DISPLAY_FONT_H);
    int scale = sx < sy ? sx : sy;
    scale = scale < 1 ? 1 : (scale > DISPLAY_MAX_SCALE ? DISPLAY_MAX_SCALE : scale);
    const int row_h = DISPLAY_FONT_H * scale;
    const int text_w = UI_STATUS_COLS * DISPLAY_FONT_W * scale;
    const display_color_t bar = title_color(u->conn);
    const bool full = !u->shown_valid || u->shown_width != d->width || u->shown_height != d->height;

    for (int r = 0; r < UI_STATUS_ROWS; r++) {
        display_color_t bg = r == 0 ? bar : DISPLAY_WHITE;
        display_color_t fg = r == 0 ? DISPLAY_WHITE : DISPLAY_BLACK;
        if (full || strcmp(lines[r], u->shown[r]) != 0 || (r == 0 && bar != u->shown_bar)) {
            display_text(d, 0, r * row_h, lines[r], fg, bg, scale);
            display_fill_rect(d, text_w, r * row_h, d->width - text_w, row_h, bg);
            memcpy(u->shown[r], lines[r], sizeof lines[r]);
        }
    }
    if (full) {
        display_fill_rect(d, 0, UI_STATUS_ROWS * row_h, d->width,
                          d->height - UI_STATUS_ROWS * row_h, DISPLAY_WHITE);
    }
    u->shown_valid = true;
    u->shown_width = d->width;
    u->shown_height = d->height;
    u->shown_bar = bar;
    display_flush(d);
}

void ui_status_invalidate(ui_status_t *u) { u->shown_valid = false; }
