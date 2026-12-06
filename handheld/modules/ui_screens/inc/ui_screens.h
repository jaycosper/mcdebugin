// Screens of the handheld, drawn from the ui_status model on any display_t.
//
//   home  everything at a glance: link, pod, target power and clock, bus, test, idle, handheld
//   z80   Z80 monitor: a 40-pin DIP outline with the state of every pin (H high, L low, an
//         up-down arrow for a line seen toggling, ? unknown), clock, link badge, VCC, mode, bus
//         and the connected pod (name, HW and FW version)
//
// Both are laid out for a landscape colour TFT (480 x 320; anything 240 pixels wide and up
// draws, scaled to fit the width). On a smaller display (the 84 x 48 Nokia 5110), home is the
// compact ui_status screen and z80 a 14 x 6 character summary.
//
// Drawing is incremental: the static parts (labels, chip outline) are drawn when the screen is
// first shown, and afterwards only text fields and pins whose content changed are sent, so a
// redraw on an SPI TFT usually costs a few milliseconds.
#ifndef UI_SCREENS_H
#define UI_SCREENS_H

#include "display.h"
#include "ui_status.h"

typedef enum { UI_SCREEN_HOME, UI_SCREEN_Z80, UI_SCREEN_COUNT } ui_screen_t;

typedef enum {
    UI_PIN_UNKNOWN,   // no GET_PINS data
    UI_PIN_LOW,       // low, no activity since the last poll
    UI_PIN_HIGH,      // high, no activity
    UI_PIN_TOGGLING,  // the pod saw it change since the last poll (GET_PINS activity)
    UI_PIN_POWER,     // +5 V: high if the pod reports target power good
    UI_PIN_GROUND,
} ui_pin_kind_t;

#define UI_FIELDS_MAX 40
#define UI_FIELD_LEN  48

typedef struct {
    char text[UI_FIELD_LEN];
    display_color_t fg;
    display_color_t bg;
} ui_field_t;

typedef struct {
    ui_screen_t screen;
    const char *handheld_version;  // shown on home, e.g. the git id
    uint32_t uptime_s;             // set by the caller before drawing
    // drawing state
    bool full;  // next draw redraws everything
    int shown_width;
    int shown_height;
    ui_field_t field[UI_FIELDS_MAX];
    uint8_t pin_shown[40];  // state drawn per pin (ui_pin_kind_t, 0xFF = not drawn)
} ui_screens_t;

void ui_screens_init(ui_screens_t *s, const char *handheld_version);
void ui_screens_select(ui_screens_t *s, ui_screen_t screen);
// The next screen, wrapping around (home -> z80 -> home): the screen button.
void ui_screens_next(ui_screens_t *s);
// The display was drawn over or changed: the next draw redraws everything.
void ui_screens_invalidate(ui_screens_t *s);
// Draw the selected screen (incrementally) and flush.
void ui_screens_draw(ui_screens_t *s, ui_status_t *m, display_t *d);

// Push-button debouncer: call often (every main-loop pass) with the raw level. A level counts
// once it has been steady for UI_BUTTON_DEBOUNCE_US. Returns true once per press (released ->
// pressed). Starts released, so a button held at power-up does not count until released.
#define UI_BUTTON_DEBOUNCE_US 20000u

typedef struct {
    bool stable;  // debounced level, true = pressed
    bool raw;     // last raw level
    uint32_t since_us;
} ui_button_t;

bool ui_button_update(ui_button_t *b, bool down, uint32_t now_us);

const char *ui_screen_name(ui_screen_t screen);
bool ui_screen_parse(const char *name, ui_screen_t *out);

// Z80 DIP-40 pins, 1..40: name without the active-low slash, whether it is active low, and its
// state in the model. Exposed for tests.
const char *ui_z80_pin_name(int pin);
bool ui_z80_pin_active_low(int pin);
ui_pin_kind_t ui_z80_pin_state(const ui_status_t *m, int pin);

#endif  // UI_SCREENS_H
