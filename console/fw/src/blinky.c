// Hello-world image: proves the toolchain, startup code, 180 MHz clock tree, TIM2 timebase,
// GPIO and console before any link hardware is attached.
//
// LEDs chase green -> blue -> red every 250 ms (100 ms while B1 is held). The console
// (ST-LINK virtual COM port, 115200 8N1) prints a banner, then the uptime once per second
// along with the CPU cycles counted over that second. Should be ~180000000, which checks the
// clock against TIM2.
#include "bsp.h"
#include "console.h"
#include "mcd_version.h"

int main(void) {
    bsp_init();
    console_printf("\r\nMcDebugin console blinky %s%s on %s - SYSCLK %lu Hz from %s\r\n",
                   MCD_GIT_SHA, MCD_GIT_DIRTY ? "-dirty" : "", BSP_BOARD_NAME,
                   (unsigned long)BSP_SYSCLK_HZ,
                   bsp_clock_from_hse() ? BSP_CLOCK_OK_NAME : BSP_CLOCK_BAD_NAME);

    static const bsp_led_t kChase[] = {BSP_LED_GREEN, BSP_LED_BLUE, BSP_LED_RED};
    unsigned step = 0;
    uint32_t seconds = 0;
    uint32_t last_step = bsp_now_us();
    uint32_t last_second = last_step;
    uint32_t cycles_at_second = bsp_cycles();

    for (;;) {
        uint32_t now = bsp_now_us();
        uint32_t period = bsp_button_pressed() ? 100000u : 250000u;
        if ((uint32_t)(now - last_step) >= period) {
            last_step = now;
            bsp_led_set(kChase[step], false);
            step = (step + 1u) % 3u;
            bsp_led_set(kChase[step], true);
        }
        if ((uint32_t)(now - last_second) >= 1000000u) {
            last_second += 1000000u;
            uint32_t cycles = bsp_cycles();
            seconds++;
            console_printf("hello %lu s, %lu cycles/s\r\n", (unsigned long)seconds,
                           (unsigned long)(cycles - cycles_at_second));
            cycles_at_second = cycles;
        }
    }
}
