// SD card in SPI mode, for bench testing with SPI-only microSD modules (CS/SCK/MOSI/MISO). The
// console itself uses the 4-bit SD bus (sd_card + SDIO); this exists only so the field update can
// be tried on the Nucleo with such a module (build option SD_BUS=spi).
//
// SD Physical Layer Simplified Specification §7: CMD0 / CMD8 / ACMD41 / CMD58, CSD for the size,
// CMD17 / CMD18 + CMD12 reads; command CRC7 always sent, data CRC16 checked by the host (catches
// bad jumper wiring), one retry per read.
#ifndef SD_SPI_H
#define SD_SPI_H

#include <stdbool.h>
#include <stdint.h>

#include "sd_card.h"  // SD_BLOCK, sd_result_t

typedef struct {
    void *ctx;
    void (*set_clock)(void *ctx, uint32_t hz);
    void (*select)(void *ctx, bool on);                 // CS low (on) / high
    uint8_t (*xfer)(void *ctx, uint8_t out);            // one byte each way
    void (*recv)(void *ctx, uint8_t *buf, uint32_t n);  // n bytes in, sending 0xFF
    void (*delay_us)(void *ctx, uint32_t us);
} sd_spi_bus_t;

typedef struct {
    const sd_spi_bus_t *bus;
    bool ready;
    bool high_capacity;
    bool v2;
    uint32_t blocks;
    uint32_t retries;
    uint32_t crc_errors;
} sd_spi_t;

sd_result_t sd_spi_init(sd_spi_t *sd, const sd_spi_bus_t *bus, uint32_t data_hz);
sd_result_t sd_spi_read(sd_spi_t *sd, uint32_t lba, void *buf, uint32_t count);

// CRC-16/XMODEM (data blocks) and the command CRC7, for the tests too.
uint16_t sd_spi_crc16(const uint8_t *p, uint32_t n);
uint8_t sd_spi_crc7(const uint8_t *p, uint32_t n);

#endif  // SD_SPI_H
