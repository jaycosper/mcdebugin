#include "sd_card.h"

#include <string.h>

#define R1_ERRORS     0xFDFFE008u  // card status error bits
#define R1_READY      (1u << 8)    // READY_FOR_DATA
#define R1_STATE(s)   (((s) >> 9) & 0xFu)
#define OCR_BUSY_DONE (1u << 31)
#define OCR_CCS       (1u << 30)
#define OCR_HCS       (1u << 30)
#define OCR_VOLTAGES  0x00FF8000u  // 2.7-3.6 V
#define ACMD41_TRIES  100u         // x 10 ms: 1 s

static sd_host_res_t cmd(const sd_card_t *sd, uint8_t idx, uint32_t arg, sd_resp_t t,
                         uint32_t r[4]) {
    return sd->host->cmd(sd->host->ctx, idx, arg, t, r);
}

static bool r1_ok(sd_host_res_t h, const uint32_t r[4]) {
    return h == SD_HOST_OK && (r[0] & R1_ERRORS) == 0u;
}

static sd_host_res_t app_cmd(const sd_card_t *sd, uint8_t idx, uint32_t arg, sd_resp_t t,
                             uint32_t r[4]) {
    uint32_t r55[4];
    sd_host_res_t h = cmd(sd, 55, (uint32_t)sd->rca << 16, SD_RESP_R1, r55);
    if (h != SD_HOST_OK) return h;
    if ((r55[0] & (1u << 5)) == 0u) return SD_HOST_ERROR;  // APP_CMD not accepted
    return cmd(sd, idx, arg, t, r);
}

// Wait for READY_FOR_DATA in the transfer state (after R1b commands and reads).
static bool wait_ready(const sd_card_t *sd) {
    for (unsigned i = 0; i < 500u; i++) {
        uint32_t r[4];
        sd_host_res_t h = cmd(sd, 13, (uint32_t)sd->rca << 16, SD_RESP_R1, r);
        if (h == SD_HOST_OK && (r[0] & R1_READY) && R1_STATE(r[0]) == 4u) return true;
        sd->host->delay_us(sd->host->ctx, 1000);
    }
    return false;
}

// Capacity from the CSD (r[0] = bits 127:96).
static uint32_t csd_blocks(const uint32_t r[4]) {
    uint32_t structure = r[0] >> 30;
    if (structure == 1u) {  // CSD 2.0: C_SIZE bits 69:48, (C_SIZE + 1) x 512 KB
        uint32_t c_size = ((r[1] & 0x3Fu) << 16) | (r[2] >> 16);
        return (c_size + 1u) * 1024u;
    }
    // CSD 1.0: READ_BL_LEN 83:80, C_SIZE 73:62, C_SIZE_MULT 49:47
    uint32_t read_bl_len = (r[1] >> 16) & 0xFu;
    uint32_t c_size = ((r[1] & 0x3FFu) << 2) | (r[2] >> 30);
    uint32_t mult = (r[2] >> 15) & 0x7u;
    uint64_t bytes = (uint64_t)(c_size + 1u) << (mult + 2u + read_bl_len);
    return (uint32_t)(bytes / SD_BLOCK);
}

sd_result_t sd_card_init(sd_card_t *sd, const sd_host_t *host, uint32_t data_hz) {
    memset(sd, 0, sizeof *sd);
    sd->host = host;
    uint32_t r[4];
    host->set_wide(host->ctx, false);
    host->set_clock(host->ctx, SD_INIT_HZ);
    host->delay_us(host->ctx, 1000);  // >= 74 clocks after power-up
    if (cmd(sd, 0, 0, SD_RESP_NONE, r) != SD_HOST_OK) return SD_ERR_NO_CARD;
    sd_host_res_t h = cmd(sd, 8, 0x1AAu, SD_RESP_R7, r);
    if (h == SD_HOST_OK) {
        if ((r[0] & 0xFFFu) != 0x1AAu) return SD_ERR_UNUSABLE;
        sd->v2 = true;
    } else if (h != SD_HOST_TIMEOUT) {
        return SD_ERR_NO_CARD;
    }  // timeout: a version 1 card
    uint32_t ocr = 0;
    unsigned tries = 0;
    for (;; tries++) {
        h = app_cmd(sd, 41, OCR_VOLTAGES | (sd->v2 ? OCR_HCS : 0u), SD_RESP_R3, r);
        if (h != SD_HOST_OK) return tries == 0u ? SD_ERR_NO_CARD : SD_ERR_CMD;
        ocr = r[0];
        if ((ocr & OCR_VOLTAGES) == 0u) return SD_ERR_UNUSABLE;
        if (ocr & OCR_BUSY_DONE) break;
        if (tries >= ACMD41_TRIES) return SD_ERR_TIMEOUT;
        host->delay_us(host->ctx, 10000);
    }
    sd->high_capacity = sd->v2 && (ocr & OCR_CCS);
    if (cmd(sd, 2, 0, SD_RESP_R2, sd->cid) != SD_HOST_OK) return SD_ERR_CMD;
    if (cmd(sd, 3, 0, SD_RESP_R6, r) != SD_HOST_OK) return SD_ERR_CMD;
    sd->rca = (uint16_t)(r[0] >> 16);
    if (cmd(sd, 9, (uint32_t)sd->rca << 16, SD_RESP_R2, r) != SD_HOST_OK) return SD_ERR_CMD;
    sd->blocks = csd_blocks(r);
    h = cmd(sd, 7, (uint32_t)sd->rca << 16, SD_RESP_R1B, r);
    if (!r1_ok(h, r) || !wait_ready(sd)) return SD_ERR_CMD;
    if (!sd->high_capacity) {
        h = cmd(sd, 16, SD_BLOCK, SD_RESP_R1, r);
        if (!r1_ok(h, r)) return SD_ERR_CMD;
    }
    h = app_cmd(sd, 6, 2, SD_RESP_R1, r);  // 4-bit bus (every SD card supports it)
    if (r1_ok(h, r)) {
        host->set_wide(host->ctx, true);
        sd->wide = true;
    }
    host->set_clock(host->ctx, data_hz);
    sd->ready = true;
    return SD_OK;
}

sd_result_t sd_card_read(sd_card_t *sd, uint32_t lba, void *buf, uint32_t count) {
    if (!sd->ready) return SD_ERR_NO_CARD;
    if (lba > sd->blocks || count > sd->blocks - lba) return SD_ERR_RANGE;
    if (count == 0u) return SD_OK;
    uint8_t *out = buf;
    const uint32_t max = sd->host->max_blocks ? sd->host->max_blocks : count;
    while (count > 0u) {
        uint32_t n = count < max ? count : max;
        uint32_t arg = sd->high_capacity ? lba : lba * SD_BLOCK;
        bool ok = false;
        for (unsigned attempt = 0; attempt < 2u && !ok; attempt++) {
            uint32_t status = 0;
            sd_host_res_t h = sd->host->read(sd->host->ctx, arg, out, n, &status);
            ok = h == SD_HOST_OK && (status & R1_ERRORS) == 0u;
            // after CMD18 + CMD12 (busy) or an error: back in the transfer state first
            if ((n > 1u || !ok) && !wait_ready(sd)) return SD_ERR_READ;
            if (!ok) sd->retries++;
        }
        if (!ok) return SD_ERR_READ;
        out += n * SD_BLOCK;
        lba += n;
        count -= n;
    }
    return SD_OK;
}

const char *sd_result_str(sd_result_t r) {
    switch (r) {
        case SD_OK: return "ok";
        case SD_ERR_NO_CARD: return "no card (or not wired)";
        case SD_ERR_UNUSABLE: return "card not usable (voltage / not an SD card)";
        case SD_ERR_TIMEOUT: return "card stayed busy";
        case SD_ERR_CMD: return "card command failed";
        case SD_ERR_READ: return "card read failed";
        case SD_ERR_RANGE: return "past the end of the card";
    }
    return "?";
}
