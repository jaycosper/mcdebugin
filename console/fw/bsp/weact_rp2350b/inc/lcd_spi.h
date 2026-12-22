// Display bus: SPI1 transmit-only plus three GPIOs (bsp_pins.h):
//   GP10 SCK, GP11 MOSI, GP9 CS (low active), GP8 D/C (high = data), GP14 RESET (low active)
// SPI mode 0, MSB first, 8 bit, blocking writes.
#ifndef LCD_SPI_H
#define LCD_SPI_H

#include <stdint.h>

#include "display.h"

// Clock = clk_peri (150 MHz) / an even divider, the fastest not above max_hz. Returns the actual
// SCK frequency.
uint32_t lcd_spi_init(uint32_t max_hz);
const display_bus_t *lcd_spi_bus(void);

#endif  // LCD_SPI_H
