#include "bsp.h"
#include "bsp_pins.h"
#include "console.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/structs/m33.h"
#include "hardware/timer.h"

static const uint kLedPin[] = {PIN_LED_GREEN, PIN_LED_BLUE, PIN_LED_RED};

void bsp_init(void) {
    // The SDK's runtime has already set the clocks (clk_sys 150 MHz from the crystal PLL).
    for (unsigned i = 0; i < sizeof kLedPin / sizeof kLedPin[0]; i++) {
        gpio_init(kLedPin[i]);
        gpio_put(kLedPin[i], false);
        gpio_set_dir(kLedPin[i], GPIO_OUT);
    }
    gpio_init(PIN_BUTTON);
    gpio_pull_up(PIN_BUTTON);
    // DWT cycle counter
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
    m33_hw->dwt_cyccnt = 0;
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
    console_init();
}

bool bsp_clock_from_hse(void) {
    return clock_get_hz(clk_sys) == BSP_SYSCLK_HZ &&
           (clocks_hw->clk[clk_ref].selected & 0x4u) != 0u;  // clk_ref on XOSC (source 2)
}

uint32_t bsp_now_us(void) { return time_us_32(); }

void bsp_delay_us(uint32_t us) { busy_wait_us_32(us); }

uint32_t bsp_cycles(void) { return m33_hw->dwt_cyccnt; }

void bsp_led_set(bsp_led_t led, bool on) { gpio_put(kLedPin[led], on); }

void bsp_led_toggle(bsp_led_t led) { gpio_xor_mask64(1ull << kLedPin[led]); }

bool bsp_button_pressed(void) { return !gpio_get(PIN_BUTTON); }
