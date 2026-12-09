// SD card protocol (SD Physical Layer Simplified Specification) over a host controller interface:
// identification at 400 kHz, SDSC (v1 / v2) and SDHC/SDXC, 4-bit bus when the card agrees,
// single and multiple block reads. Read only. The STM32's SDIO peripheral implements sd_host_t
// in the BSP (sdio_hw.c); the tests use a card model.
#ifndef SD_CARD_H
#define SD_CARD_H

#include <stdbool.h>
#include <stdint.h>

#define SD_BLOCK 512u

typedef enum {
    SD_RESP_NONE,
    SD_RESP_R1,   // card status
    SD_RESP_R1B,  // card status, then busy on DAT0
    SD_RESP_R2,   // 136 bit: CID / CSD
    SD_RESP_R3,   // OCR (no CRC)
    SD_RESP_R6,   // RCA
    SD_RESP_R7,   // interface condition
} sd_resp_t;

typedef enum { SD_HOST_OK, SD_HOST_TIMEOUT, SD_HOST_CRC, SD_HOST_ERROR } sd_host_res_t;

typedef struct {
    void *ctx;
    void (*set_clock)(void *ctx, uint32_t hz);  // clock on at (at most) hz
    void (*set_wide)(void *ctx, bool wide);     // 4-bit (true) or 1-bit bus
    // Command; resp[0] = bits 39:8 of a short response, resp[0..3] = bits 127:0 of R2 (resp[0]
    // the most significant word). R3: a CRC error is not an error (the response has no CRC).
    sd_host_res_t (*cmd)(void *ctx, uint8_t index, uint32_t arg, sd_resp_t type, uint32_t resp[4]);
    // CMD17 (count 1) or CMD18 (+ CMD12) with the data phase: count (<= max_blocks) blocks into
    // buf. *status = the command's R1.
    sd_host_res_t (*read)(void *ctx, uint32_t arg, uint8_t *buf, uint32_t count, uint32_t *status);
    void (*delay_us)(void *ctx, uint32_t us);
    uint32_t max_blocks;  // per read call (sd_card splits longer reads)
} sd_host_t;

typedef enum {
    SD_OK = 0,
    SD_ERR_NO_CARD,   // no answer to CMD0/CMD8/ACMD41
    SD_ERR_UNUSABLE,  // voltage range, or an MMC / unknown card
    SD_ERR_TIMEOUT,   // card stayed busy (ACMD41 > 1 s)
    SD_ERR_CMD,       // a command failed during identification
    SD_ERR_READ,      // block read failed (after a retry)
    SD_ERR_RANGE,     // past the end of the card
} sd_result_t;

typedef struct {
    const sd_host_t *host;
    bool ready;
    bool high_capacity;  // SDHC/SDXC: block addressing
    bool v2;
    bool wide;
    uint16_t rca;
    uint32_t blocks;  // capacity in 512-byte blocks
    uint32_t cid[4];
    uint32_t retries;  // block read retries so far
} sd_card_t;

#define SD_INIT_HZ 400000u

// Identify and select the card, then run at data_hz.
sd_result_t sd_card_init(sd_card_t *sd, const sd_host_t *host, uint32_t data_hz);

// Read count blocks from lba.
sd_result_t sd_card_read(sd_card_t *sd, uint32_t lba, void *buf, uint32_t count);

const char *sd_result_str(sd_result_t r);

#endif  // SD_CARD_H
