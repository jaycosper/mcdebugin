// WeAct Studio RP2350B core board support (bench port; pins in bsp_pins.h).
//
// Clocks: clk_sys = clk_peri = 150 MHz from the 12 MHz crystal (the Pico SDK's default). The pod
// link runs on PIO0 at 15 PIO clocks per bit: exactly 10 Mbit/s (protocol/pod-link-protocol.md §1).
// Same API as bsp/nucleo_f429zi, so src/ and the modules build for either board.
#ifndef BSP_H
#define BSP_H

#include <stdbool.h>
#include <stdint.h>

#define BSP_SYSCLK_HZ 150000000u

#define BSP_BOARD_NAME     "WeAct RP2350B"
#define BSP_POD_LINK_NAME  "PIO0"
#define BSP_CLOCK_OK_NAME  "XOSC 12 MHz"
#define BSP_CLOCK_BAD_NAME "ROSC (crystal not running)"

// Clocks, timebase, LEDs, button, console. Call first.
void bsp_init(void);

// true if clk_sys runs from the crystal PLL (always, once the SDK's start-up succeeded).
bool bsp_clock_from_hse(void);

// Free-running 1 MHz counter (the RP2350 timer, 32-bit view, wraps after ~71 minutes).
uint32_t bsp_now_us(void);
void bsp_delay_us(uint32_t us);

// CPU cycle counter (DWT->CYCCNT, 150 per microsecond).
uint32_t bsp_cycles(void);

typedef enum { BSP_LED_GREEN, BSP_LED_BLUE, BSP_LED_RED } bsp_led_t;
void bsp_led_set(bsp_led_t led, bool on);
void bsp_led_toggle(bsp_led_t led);

bool bsp_button_pressed(void);

#endif  // BSP_H
