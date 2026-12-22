// Nucleo-F429ZI board support.
//
// Clocks: SYSCLK 180 MHz (PLL from the ST-LINK's 8 MHz MCO via HSE bypass, falling back to HSI),
// HCLK 180 MHz, PCLK1 45 MHz, PCLK2 90 MHz. PCLK2 = 90 MHz gives exactly 10 Mbit/s on USART6
// with OVER8 = 1 (protocol/pod-link-protocol.md §1).
//
// Pin use (Zio connector names in brackets):
//   PG14 USART6_TX  -> pod link TX (to LVDS driver)       [CN10 D1]
//   PG9  USART6_RX  <- pod link RX (from LVDS receiver)   [CN10 D0], pull-up so it idles high
//   PD8/PD9 USART3  console, ST-LINK virtual COM port, 115200 8N1
//   PB0 LD1 green, PB7 LD2 blue, PB14 LD3 red, PC13 B1 user button
#ifndef BSP_H
#define BSP_H

#include <stdbool.h>
#include <stdint.h>

#define BSP_SYSCLK_HZ 180000000u
#define BSP_PCLK1_HZ  45000000u
#define BSP_PCLK2_HZ  90000000u

#define BSP_BOARD_NAME     "Nucleo-F429ZI"
#define BSP_POD_LINK_NAME  "USART6"
#define BSP_CLOCK_OK_NAME  "HSE"
#define BSP_CLOCK_BAD_NAME "HSI (no ST-LINK MCO)"

// Clocks, timebase, LEDs, button, console. Call first.
void bsp_init(void);

// true if the PLL runs from the 8 MHz HSE (ST-LINK MCO); false if it fell back to HSI.
bool bsp_clock_from_hse(void);

// Free-running 1 MHz counter (TIM2, 32 bit, wraps after ~71 minutes).
uint32_t bsp_now_us(void);
void bsp_delay_us(uint32_t us);

// CPU cycle counter (DWT->CYCCNT, 180 per microsecond).
uint32_t bsp_cycles(void);

typedef enum { BSP_LED_GREEN, BSP_LED_BLUE, BSP_LED_RED } bsp_led_t;
void bsp_led_set(bsp_led_t led, bool on);
void bsp_led_toggle(bsp_led_t led);

bool bsp_button_pressed(void);

#endif  // BSP_H
