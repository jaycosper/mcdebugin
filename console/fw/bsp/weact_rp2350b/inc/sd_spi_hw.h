// microSD in SPI mode on SPI0 (the RP2350 has no SD bus peripheral): GP18 SCK, GP19 MOSI,
// GP16 MISO (pull-up), GP17 CS. A microSD breakout with its own 3.3 V regulator takes +5 V (VBUS);
// a bare socket takes 3.3 V.
#ifndef SD_SPI_HW_H
#define SD_SPI_HW_H

#include "sd_spi.h"

#define SD_SPI_HW_DATA_HZ 7500000u  // 150 MHz / 20: conservative for jumper wires and shifters

void sd_spi_hw_init(void);
const sd_spi_bus_t *sd_spi_hw_bus(void);

#endif  // SD_SPI_HW_H
