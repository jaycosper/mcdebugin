#include "keypad_hw.h"

#include "bsp.h"
#include "gpio.h"

#define ROW_PORT  GPIOE
#define ROW_FIRST 2u  // PE2-PE6
#define COL_PORT  GPIOF
#define COL_FIRST 0u  // PF0-PF5
#define ROWS      5u  // = KEYPAD_ROWS / KEYPAD_COLS in modules/keypad (the mask layout)
#define COLS      6u
#define SETTLE_US 5u  // pull-up (~40 kOhm) against the column and diode capacitance

void keypad_hw_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOEEN | RCC_AHB1ENR_GPIOFEN;
    (void)RCC->AHB1ENR;
    for (unsigned i = 0; i < ROWS; i++) {
        const unsigned r = ROW_FIRST + i;
        ROW_PORT->BSRR = 1u << r;  // released (open drain: high impedance)
        gpio_config(ROW_PORT, r, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);
        ROW_PORT->OTYPER |= 1u << r;
    }
    for (unsigned i = 0; i < COLS; i++) {
        gpio_config(COL_PORT, COL_FIRST + i, GPIO_MODE_IN, 0, GPIO_PULL_UP, GPIO_SPEED_LOW);
    }
}

uint32_t keypad_hw_scan(void) {
    uint32_t mask = 0;
    for (unsigned i = 0; i < ROWS; i++) {
        const unsigned r = ROW_FIRST + i;
        ROW_PORT->BSRR = 1u << (r + 16u);  // this row low
        bsp_delay_us(SETTLE_US);
        const uint32_t cols = ~(COL_PORT->IDR >> COL_FIRST) & ((1u << COLS) - 1u);
        ROW_PORT->BSRR = 1u << r;
        mask |= cols << (i * COLS);
    }
    return mask;
}
