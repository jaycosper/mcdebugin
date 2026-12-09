// sd_card against a model of an SD card behind the host interface.
#include <stdlib.h>
#include <string.h>

#include "mcd_test.h"
#include "sd_card.h"

typedef enum { CARD_SDHC, CARD_SDSC_V2, CARD_SDSC_V1, CARD_NONE } card_kind_t;

static struct {
    card_kind_t kind;
    unsigned busy_polls;  // ACMD41 answers busy this many times
    bool reject_acmd6;
    bool app;  // CMD55 seen
    uint16_t rca;
    unsigned state;  // 0 idle, 3 stby, 4 tran
    uint32_t hz;
    bool wide;
    bool blocklen_set;
    unsigned read_errors;  // next reads that fail
    unsigned reads, cmds;
    uint32_t last_arg;
} card;

#define CARD_BLOCKS 4096u  // 2 MB model memory
static uint8_t mem[CARD_BLOCKS * SD_BLOCK];

static void set_clock(void *ctx, uint32_t hz) {
    (void)ctx;
    card.hz = hz;
}
static void set_wide(void *ctx, bool w) {
    (void)ctx;
    card.wide = w;
}
static void delay(void *ctx, uint32_t us) { (void)ctx, (void)us; }

static uint32_t status(void) { return (card.state << 9) | (1u << 8) | (card.app ? 1u << 5 : 0u); }

static sd_host_res_t host_cmd(void *ctx, uint8_t idx, uint32_t arg, sd_resp_t t, uint32_t r[4]) {
    (void)ctx;
    (void)t;
    card.cmds++;
    memset(r, 0, 4 * sizeof r[0]);
    if (card.kind == CARD_NONE) return idx == 0 ? SD_HOST_OK : SD_HOST_TIMEOUT;
    bool app = card.app;
    card.app = false;
    if (app) {
        switch (idx) {
            case 41: {
                if (card.busy_polls) {
                    card.busy_polls--;
                    r[0] = 0x00FF8000u;
                    return SD_HOST_OK;
                }
                bool hcs = (arg >> 30) & 1u;
                r[0] = 0x80FF8000u | ((card.kind == CARD_SDHC && hcs) ? 1u << 30 : 0u);
                card.state = 1;
                return SD_HOST_OK;
            }
            case 6:
                if (card.reject_acmd6 || card.state != 4) {
                    r[0] = status() | (1u << 22);  // ILLEGAL_COMMAND
                    return SD_HOST_OK;
                }
                r[0] = status();
                return SD_HOST_OK;
            default: return SD_HOST_TIMEOUT;
        }
    }
    switch (idx) {
        case 0: card.state = 0; return SD_HOST_OK;
        case 8:
            if (card.kind == CARD_SDSC_V1) return SD_HOST_TIMEOUT;
            r[0] = arg & 0xFFFu;
            return SD_HOST_OK;
        case 55:
            card.app = true;
            r[0] = status();
            return SD_HOST_OK;
        case 2: r[0] = 0x03534453u; return SD_HOST_OK;  // CID
        case 3:
            card.rca = 0x1234;
            card.state = 3;
            r[0] = (uint32_t)card.rca << 16;
            return SD_HOST_OK;
        case 9:
            if (arg >> 16 != card.rca) return SD_HOST_TIMEOUT;
            if (card.kind == CARD_SDHC) {  // CSD 2.0, C_SIZE = 3 -> 4 x 512 KB
                r[0] = 0x40000000u;
                r[1] = 0;
                r[2] = 3u << 16;
            } else {  // CSD 1.0: READ_BL_LEN 9, C_SIZE 1023, MULT 0 -> 1024 x 4 x 512 B
                r[0] = 0;
                r[1] = (9u << 16) | (1023u >> 2);
                r[2] = (1023u & 3u) << 30;
            }
            return SD_HOST_OK;
        case 7:
            if (arg >> 16 != card.rca) return SD_HOST_TIMEOUT;
            r[0] = status();
            card.state = 4;
            return SD_HOST_OK;
        case 13: r[0] = status(); return SD_HOST_OK;
        case 16:
            card.blocklen_set = arg == SD_BLOCK;
            r[0] = status();
            return SD_HOST_OK;
        default: return SD_HOST_TIMEOUT;
    }
}

static sd_host_res_t host_read(void *ctx, uint32_t arg, uint8_t *buf, uint32_t count,
                               uint32_t *st) {
    (void)ctx;
    card.reads++;
    card.last_arg = arg;
    *st = status();
    if (card.read_errors) {
        card.read_errors--;
        return SD_HOST_CRC;
    }
    uint32_t lba = card.kind == CARD_SDHC ? arg : arg / SD_BLOCK;
    if (card.kind != CARD_SDHC && arg % SD_BLOCK) return SD_HOST_ERROR;
    if (lba + count > CARD_BLOCKS) {
        *st |= 1u << 31;  // OUT_OF_RANGE
        return SD_HOST_OK;
    }
    memcpy(buf, mem + (size_t)lba * SD_BLOCK, (size_t)count * SD_BLOCK);
    return SD_HOST_OK;
}

static const sd_host_t host = {NULL, set_clock, set_wide, host_cmd, host_read, delay, 2};

static void setup(card_kind_t k) {
    memset(&card, 0, sizeof card);
    card.kind = k;
    for (uint32_t i = 0; i < sizeof mem; i++) mem[i] = (uint8_t)(i ^ (i >> 9));
}

static void test_sdhc(void) {
    setup(CARD_SDHC);
    card.busy_polls = 5;
    sd_card_t sd;
    TEST_ASSERT_EQ_INT(SD_OK, sd_card_init(&sd, &host, 12000000u));
    TEST_ASSERT(sd.high_capacity);
    TEST_ASSERT(sd.wide && card.wide);
    TEST_ASSERT_EQ_U32(12000000u, card.hz);
    TEST_ASSERT_EQ_U32(4096u, sd.blocks);
    static uint8_t buf[3 * SD_BLOCK];
    TEST_ASSERT_EQ_INT(SD_OK, sd_card_read(&sd, 100, buf, 3));
    TEST_ASSERT_EQ_U32(2, card.reads);       // split: max_blocks 2
    TEST_ASSERT_EQ_U32(102, card.last_arg);  // block address
    TEST_ASSERT_EQ_MEM(mem + 100 * SD_BLOCK, buf, sizeof buf);
    TEST_ASSERT_EQ_INT(SD_ERR_RANGE, sd_card_read(&sd, 4095, buf, 2));
}

static void test_sdsc(void) {
    static const card_kind_t kinds[] = {CARD_SDSC_V2, CARD_SDSC_V1};
    for (unsigned i = 0; i < 2u; i++) {
        setup(kinds[i]);
        sd_card_t sd;
        TEST_ASSERT_EQ_INT(SD_OK, sd_card_init(&sd, &host, 12000000u));
        TEST_ASSERT(!sd.high_capacity);
        TEST_ASSERT_EQ_INT(kinds[i] == CARD_SDSC_V2, sd.v2);
        TEST_ASSERT(card.blocklen_set);
        TEST_ASSERT_EQ_U32(4096u, sd.blocks);
        static uint8_t buf[3 * SD_BLOCK];
        TEST_ASSERT_EQ_INT(SD_OK, sd_card_read(&sd, 7, buf, 3));
        TEST_ASSERT_EQ_U32(9u * SD_BLOCK, card.last_arg);  // byte address, second burst
        TEST_ASSERT_EQ_MEM(mem + 7 * SD_BLOCK, buf, sizeof buf);
    }
}

static void test_errors(void) {
    sd_card_t sd;
    static uint8_t buf[SD_BLOCK];
    setup(CARD_NONE);
    TEST_ASSERT_EQ_INT(SD_ERR_NO_CARD, sd_card_init(&sd, &host, 12000000u));
    TEST_ASSERT_EQ_INT(SD_ERR_NO_CARD, sd_card_read(&sd, 0, buf, 1));
    setup(CARD_SDHC);
    card.busy_polls = 1000;
    TEST_ASSERT_EQ_INT(SD_ERR_TIMEOUT, sd_card_init(&sd, &host, 12000000u));
    setup(CARD_SDHC);
    card.reject_acmd6 = true;  // stays 1-bit, still works
    TEST_ASSERT_EQ_INT(SD_OK, sd_card_init(&sd, &host, 12000000u));
    TEST_ASSERT(!sd.wide && !card.wide);
    card.read_errors = 1;  // one CRC error: retried
    TEST_ASSERT_EQ_INT(SD_OK, sd_card_read(&sd, 1, buf, 1));
    TEST_ASSERT_EQ_U32(1, sd.retries);
    card.read_errors = 2;
    TEST_ASSERT_EQ_INT(SD_ERR_READ, sd_card_read(&sd, 1, buf, 1));
}

int main(void) {
    RUN_TEST(test_sdhc);
    RUN_TEST(test_sdsc);
    RUN_TEST(test_errors);
    return TEST_REPORT();
}
