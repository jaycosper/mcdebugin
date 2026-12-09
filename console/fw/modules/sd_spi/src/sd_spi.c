#include "sd_spi.h"

#include <string.h>

#define R1_IDLE      0x01u
#define R1_ILLEGAL   0x04u
#define TOKEN_DATA   0xFEu
#define READY_TRIES  50000u  // bytes clocked while waiting for not-busy
#define TOKEN_TRIES  50000u  // ~100 ms at 4 MHz byte rate and above
#define ACMD41_TRIES 100u    // x 10 ms
#define OCR_CCS      (1u << 30)

uint8_t sd_spi_crc7(const uint8_t *p, uint32_t n) {
    uint8_t crc = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t d = p[i];
        for (int b = 0; b < 8; b++) {
            crc <<= 1;
            if ((d ^ crc) & 0x80u) crc ^= 0x09u;
            d <<= 1;
        }
    }
    return (uint8_t)(crc & 0x7Fu);
}

uint16_t sd_spi_crc16(const uint8_t *p, uint32_t n) {
    uint16_t crc = 0;
    for (uint32_t i = 0; i < n; i++) {
        crc ^= (uint16_t)(p[i] << 8);
        for (int b = 0; b < 8; b++)
            crc = (uint16_t)((crc & 0x8000u) ? ((unsigned)crc << 1) ^ 0x1021u : (unsigned)crc << 1);
    }
    return crc;
}

static uint8_t x(const sd_spi_t *sd, uint8_t b) { return sd->bus->xfer(sd->bus->ctx, b); }

static void deselect(const sd_spi_t *sd) {
    sd->bus->select(sd->bus->ctx, false);
    (void)x(sd, 0xFF);  // the card releases MISO after one more byte
}

static bool wait_ready(const sd_spi_t *sd) {
    for (uint32_t i = 0; i < READY_TRIES; i++) {
        if (x(sd, 0xFF) == 0xFFu) return true;
    }
    return false;
}

// Select, send a command, return R1 (0xFF: no answer). The card stays selected.
static uint8_t command(const sd_spi_t *sd, uint8_t idx, uint32_t arg) {
    sd->bus->select(sd->bus->ctx, true);
    if (idx != 0u && !wait_ready(sd)) return 0xFF;
    uint8_t f[6] = {(uint8_t)(0x40u | idx), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16),
                    (uint8_t)(arg >> 8),    (uint8_t)arg,         0};
    f[5] = (uint8_t)((sd_spi_crc7(f, 5) << 1) | 1u);
    for (int i = 0; i < 6; i++) (void)x(sd, f[i]);
    if (idx == 12u) (void)x(sd, 0xFF);  // stuff byte after CMD12
    for (int i = 0; i < 10; i++) {
        uint8_t r = x(sd, 0xFF);
        if ((r & 0x80u) == 0u) return r;
    }
    return 0xFF;
}

static uint8_t app_command(const sd_spi_t *sd, uint8_t idx, uint32_t arg) {
    uint8_t r = command(sd, 55, 0);
    deselect(sd);
    if (r > R1_IDLE) return r;
    return command(sd, idx, arg);
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// One data block after a read command: token, data, CRC16. 0 ok, 1 no token, 2 CRC.
static int data_block(sd_spi_t *sd, uint8_t *buf, uint32_t n) {
    uint8_t t = 0xFF;
    for (uint32_t i = 0; i < TOKEN_TRIES && t == 0xFFu; i++) t = x(sd, 0xFF);
    if (t != TOKEN_DATA) return 1;
    sd->bus->recv(sd->bus->ctx, buf, n);
    uint16_t crc = (uint16_t)(x(sd, 0xFF) << 8);
    crc |= x(sd, 0xFF);
    if (crc != sd_spi_crc16(buf, n)) {
        sd->crc_errors++;
        return 2;
    }
    return 0;
}

static uint32_t csd_blocks(const uint8_t c[16]) {
    const uint32_t w[4] = {be32(c), be32(c + 4), be32(c + 8), be32(c + 12)};
    if ((w[0] >> 30) == 1u) return ((((w[1] & 0x3Fu) << 16) | (w[2] >> 16)) + 1u) * 1024u;
    uint32_t read_bl_len = (w[1] >> 16) & 0xFu;
    uint32_t c_size = ((w[1] & 0x3FFu) << 2) | (w[2] >> 30);
    uint32_t mult = (w[2] >> 15) & 0x7u;
    return (uint32_t)(((uint64_t)(c_size + 1u) << (mult + 2u + read_bl_len)) / SD_BLOCK);
}

sd_result_t sd_spi_init(sd_spi_t *sd, const sd_spi_bus_t *bus, uint32_t data_hz) {
    memset(sd, 0, sizeof *sd);
    sd->bus = bus;
    bus->set_clock(bus->ctx, SD_INIT_HZ);
    bus->select(bus->ctx, false);
    bus->delay_us(bus->ctx, 1000);
    for (int i = 0; i < 10; i++) (void)x(sd, 0xFF);  // >= 74 clocks with CS high
    uint8_t r = 0xFF;
    for (int i = 0; i < 10 && r != R1_IDLE; i++) {
        r = command(sd, 0, 0);
        deselect(sd);
    }
    if (r != R1_IDLE) return SD_ERR_NO_CARD;
    r = command(sd, 8, 0x1AAu);
    if (r == R1_IDLE) {
        uint8_t r7[4];
        for (int i = 0; i < 4; i++) r7[i] = x(sd, 0xFF);
        deselect(sd);
        if ((be32(r7) & 0xFFFu) != 0x1AAu) return SD_ERR_UNUSABLE;
        sd->v2 = true;
    } else {
        deselect(sd);
        if (!(r & R1_ILLEGAL)) return SD_ERR_NO_CARD;  // v1 cards reject CMD8
    }
    for (unsigned tries = 0;; tries++) {
        r = app_command(sd, 41, sd->v2 ? (1u << 30) : 0u);
        deselect(sd);
        if (r == 0u) break;
        if (r != R1_IDLE) return SD_ERR_CMD;
        if (tries >= ACMD41_TRIES) return SD_ERR_TIMEOUT;
        bus->delay_us(bus->ctx, 10000);
    }
    if (sd->v2) {
        r = command(sd, 58, 0);
        uint8_t ocr[4];
        for (int i = 0; i < 4; i++) ocr[i] = x(sd, 0xFF);
        deselect(sd);
        if (r != 0u) return SD_ERR_CMD;
        sd->high_capacity = (be32(ocr) & OCR_CCS) != 0u;
    }
    if (!sd->high_capacity) {
        r = command(sd, 16, SD_BLOCK);
        deselect(sd);
        if (r != 0u) return SD_ERR_CMD;
    }
    bus->set_clock(bus->ctx, data_hz);
    uint8_t csd[16];
    int d = 1;
    for (int attempt = 0; attempt < 2 && d != 0; attempt++) {
        r = command(sd, 9, 0);
        d = r == 0u ? data_block(sd, csd, sizeof csd) : 1;
        deselect(sd);
    }
    if (d != 0) return SD_ERR_CMD;
    sd->blocks = csd_blocks(csd);
    sd->ready = true;
    return SD_OK;
}

static bool read_once(sd_spi_t *sd, uint32_t lba, uint8_t *buf, uint32_t count) {
    uint32_t arg = sd->high_capacity ? lba : lba * SD_BLOCK;
    uint8_t r = command(sd, count > 1u ? 18 : 17, arg);
    bool ok = r == 0u;
    uint32_t i = 0;
    for (; ok && i < count; i++) ok = data_block(sd, buf + i * SD_BLOCK, SD_BLOCK) == 0;
    if (count > 1u && r == 0u) {
        (void)command(sd, 12, 0);
        (void)wait_ready(sd);
    }
    deselect(sd);
    return ok;
}

sd_result_t sd_spi_read(sd_spi_t *sd, uint32_t lba, void *buf, uint32_t count) {
    if (!sd->ready) return SD_ERR_NO_CARD;
    if (lba > sd->blocks || count > sd->blocks - lba) return SD_ERR_RANGE;
    if (count == 0u) return SD_OK;
    for (unsigned attempt = 0; attempt < 2u; attempt++) {
        if (read_once(sd, lba, buf, count)) return SD_OK;
        sd->retries++;
    }
    return SD_ERR_READ;
}
