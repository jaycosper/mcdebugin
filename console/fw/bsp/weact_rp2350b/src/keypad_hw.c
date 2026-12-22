#include "keypad_hw.h"

#include "bsp.h"
#include "bsp_pins.h"
#include "hardware/gpio.h"

#define ROWS      5u  // = KEYPAD_ROWS / KEYPAD_COLS in modules/keypad (the mask layout)
#define COLS      6u
#define SETTLE_US 5u  // pull-up (~50 kOhm) against the column and diode capacitance

void keypad_hw_init(void) {
    for (unsigned r = 0; r < ROWS; r++) {
        gpio_init(PIN_KP_ROW0 + r);  // input: high impedance until its scan
        gpio_put(PIN_KP_ROW0 + r, false);
    }
    for (unsigned c = 0; c < COLS; c++) {
        gpio_init(PIN_KP_COL0 + c);
        gpio_pull_up(PIN_KP_COL0 + c);
    }
}

uint32_t keypad_hw_scan(void) {
    uint32_t mask = 0;
    for (unsigned r = 0; r < ROWS; r++) {
        gpio_set_dir(PIN_KP_ROW0 + r, GPIO_OUT);  // this row low (open drain: output only now)
        bsp_delay_us(SETTLE_US);
        for (unsigned c = 0; c < COLS; c++) {
            if (!gpio_get(PIN_KP_COL0 + c)) {
                mask |= 1u << (r * COLS + c);
            }
        }
        gpio_set_dir(PIN_KP_ROW0 + r, GPIO_IN);
    }
    return mask;
}
