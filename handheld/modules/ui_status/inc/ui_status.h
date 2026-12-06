// Status screen: link connection state and pod status, on any display_t.
//
// ui_status_poll() sends GET_STATUS every UI_STATUS_POLL_US (call it from the main loop while no
// command is running) and, while the pod answers, GET_CLOCK, UI_PIN_SAMPLES x GET_PINS,
// GET_TEST_STATUS and GET_IDLE (~0.6 ms in all). The result is the model the screens draw
// (modules/ui_screens). ui_status_draw() renders the compact 14 x 6 character screen, which
// fits the 84 x 48 Nokia 5110 at scale 1 and is scaled up on larger displays:
//
//   CONNECTED real      <- title bar: connection state, real pod or fake pod
//   Z80 pod v0.2.0
//   mode TEST
//   clk internal
//   tgt 5.02V ok        <- target +5 V and power good
//   pod link err 4      <- pod-side counters: rx errors + dropped commands/responses
//
// When the pod does not answer, rows 1-5 say why and for how long.
#ifndef UI_STATUS_H
#define UI_STATUS_H

#include "display.h"
#include "pod_cmd.h"

#define UI_STATUS_POLL_US 500000u
#define UI_PIN_SAMPLES    8u  // GET_PINS per poll: a line seen both high and low is toggling
#define UI_STATUS_ROWS    6
#define UI_STATUS_COLS    14

typedef enum {
    UI_CONN_UNKNOWN,   // not polled yet
    UI_CONN_OK,        // last GET_STATUS answered
    UI_CONN_NO_REPLY,  // time-out: no pod, cable or pod power
    UI_CONN_ERROR,     // answered, but with an error or a bad response
    UI_CONN_LINK_OFF,  // LVDS transceivers off: not polled
} ui_conn_t;

typedef struct {
    pod_cmd_t cmd;  // own command state, so polls leave the command line's last error alone
    bool fake;      // talking to the on-chip fake pod
    ui_conn_t conn;
    pod_result_t last;  // result of the last poll
    uint8_t pod_err;    // pod error code of the last poll, if last == POD_RES_POD_ERROR
    bool have_status;   // st is valid (from the last good poll)
    pod_status_info_t st;
    bool ever_ok;
    uint32_t last_poll_us;
    uint32_t last_ok_us;
    uint32_t now_us;  // time of the last ui_status_poll() call
    uint32_t polls;
    uint32_t fails;
    // the rest is from the last good poll; each have_* is false if its command failed
    bool have_clock;
    pod_clock_info_t clk;
    bool have_pins;
    pod_pins_t pins;      // last sample
    uint32_t lines_high;  // seen high in any sample (POD_PIN_* bits)
    uint32_t lines_low;   // seen low in any sample
    uint8_t inputs_high;  // POD_PINS_* bits
    uint8_t inputs_low;
    bool have_test;
    pod_test_status_t test;
    bool have_idle;
    pod_idle_cfg_t idle;
    // what is on the screen, so a redraw sends only the rows that changed
    bool shown_valid;
    int shown_width;
    int shown_height;
    display_color_t shown_bar;
    char shown[UI_STATUS_ROWS][UI_STATUS_COLS + 1];
} ui_status_t;

void ui_status_init(ui_status_t *u, pod_client_t *client, bool fake);
// Polls the pod if UI_STATUS_POLL_US has passed since the last poll (or it never polled).
// Returns true if anything shown may have changed.
bool ui_status_poll(ui_status_t *u, uint32_t now_us, bool link_on);
// Text of the screen, rows of exactly UI_STATUS_COLS characters (space padded).
void ui_status_lines(const ui_status_t *u, char lines[UI_STATUS_ROWS][UI_STATUS_COLS + 1]);
const char *ui_conn_str(ui_conn_t c);
// Draw the rows that changed since the last call (everything on the first call, after
// ui_status_invalidate() or when the display size changed) and flush the display.
void ui_status_draw(ui_status_t *u, display_t *d);
// The screen was drawn over or replaced: the next ui_status_draw() redraws all of it.
void ui_status_invalidate(ui_status_t *u);

#endif  // UI_STATUS_H
