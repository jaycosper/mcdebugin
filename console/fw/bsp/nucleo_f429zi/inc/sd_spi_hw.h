// Bench only: SPI2 for an SPI-only microSD module (build option SD_BUS=spi; the console uses SDIO,
// sdio_hw.h). Pins: PB13 SCK (CN7-5), PB15 MOSI (CN7-3), PC2 MISO (CN10-9, pull-up), PB12 CS
// (CN7-7). Modules with a 3.3 V regulator and level shifter take +5 V (CN8-9).
#ifndef SD_SPI_HW_H
#define SD_SPI_HW_H

#include "sd_spi.h"

#define SD_SPI_HW_DATA_HZ 5625000u  // 45 MHz / 8: conservative for jumper wires and shifters

void sd_spi_hw_init(void);
const sd_spi_bus_t *sd_spi_hw_bus(void);

#endif  // SD_SPI_HW_H
