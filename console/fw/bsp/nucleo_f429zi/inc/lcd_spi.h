// Display bus on the Nucleo-F429ZI: SPI1 transmit-only plus three GPIOs, all on CN7
// (console/docs/hw-spec.md §2):
//   PA5  SPI1_SCK   [CN7 pin 10, D13]
//   PB5  SPI1_MOSI  [CN7 pin 13, D22]   (not PA7/D11: shared with the Ethernet PHY via JP6)
//   PD14 CS, low active     [CN7 pin 16, D10]
//   PD15 D/C, high = data   [CN7 pin 18, D9]
//   PF12 RESET, low active  [CN7 pin 20, D8]
// SPI mode 0, MSB first, 8 bit. Writes are blocking (a full 480 x 320 RGB565 frame takes ~228 ms
// at 11.25 MHz).
#ifndef LCD_SPI_H
#define LCD_SPI_H

#include <stdint.h>

#include "display.h"

// Clock = PCLK2 (90 MHz) / 2^n, the fastest not above max_hz. Returns the actual SCK frequency.
uint32_t lcd_spi_init(uint32_t max_hz);
const display_bus_t *lcd_spi_bus(void);

#endif  // LCD_SPI_H
