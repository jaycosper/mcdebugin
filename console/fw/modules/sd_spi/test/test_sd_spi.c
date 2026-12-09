// sd_spi against a byte-level model of an SD card in SPI mode.
#include <string.h>

#include "mcd_test.h"
#include "sd_spi.h"

typedef enum { CARD_SDHC, CARD_SDSC_V1, CARD_NONE } kind_t;

#define CARD_BLOCKS 2048u
static uint8_t mem[CARD_BLOCKS * SD_BLOCK];

static struct {
    kind_t kind;
    bool selected, idle, app, multi;
    uint8_t cmd[6];
    unsigned cmd_n;
    uint8_t q[700];  // bytes to send
    unsigned q_head, q_len;
    uint32_t next_lba;
    unsigned busy_polls, corrupt_reads, crc_bad_cmds, cmds, cmd12s;
    uint32_t hz;
} c;

static void push(uint8_t b) { c.q[(c.q_head + c.q_len++) % sizeof c.q] = b; }
static void push_block(const uint8_t *d, uint32_t n) {
    push(0xFF);
    push(0xFF);
    push(0xFE);
    for (uint32_t i = 0; i < n; i++) push(d[i]);
    uint16_t crc = sd_spi_crc16(d, n);
    if (c.corrupt_reads) {
        c.corrupt_reads--;
        crc ^= 1u;
    }
    push((uint8_t)(crc >> 8));
    push((uint8_t)crc);
}
static void push_mem_block(void) {
    push_block(mem + (size_t)c.next_lba * SD_BLOCK, SD_BLOCK);
    c.next_lba++;
}

static void execute(void) {
    c.cmds++;
    uint8_t idx = c.cmd[0] & 0x3Fu;
    uint32_t arg = ((uint32_t)c.cmd[1] << 24) | ((uint32_t)c.cmd[2] << 16) |
                   ((uint32_t)c.cmd[3] << 8) | c.cmd[4];
    push(0xFF);  // Ncr
    if (((sd_spi_crc7(c.cmd, 5) << 1) | 1u) != c.cmd[5]) {
        c.crc_bad_cmds++;
        push(0x08);
        return;
    }
    bool app = c.app;
    c.app = false;
    uint8_t r1 = c.idle ? 0x01 : 0x00;
    if (app && idx == 41) {
        if (c.busy_polls) {
            c.busy_polls--;
        } else {
            c.idle = false;
        }
        push(c.idle ? 0x01 : 0x00);
        return;
    }
    switch (idx) {
        case 0:
            c.idle = true;
            push(0x01);
            break;
        case 8:
            if (c.kind == CARD_SDSC_V1) {
                push(0x05);
            } else {
                push(r1);
                push(0);
                push(0);
                push((uint8_t)(arg >> 8 & 0xFu));
                push((uint8_t)arg);
            }
            break;
        case 55:
            c.app = true;
            push(r1);
            break;
        case 58:
            push(r1);
            push(c.kind == CARD_SDHC ? 0xC0 : 0x80);
            push(0xFF);
            push(0x80);
            push(0x00);
            break;
        case 16: push(r1); break;
        case 9: {
            uint8_t csd[16] = {0};
            if (c.kind == CARD_SDHC) {  // CSD 2.0, C_SIZE 1 -> 2 x 512 KB = 2048 blocks
                csd[0] = 0x40;
                csd[9] = 1;
            } else {  // CSD 1.0: READ_BL_LEN 9, C_SIZE 511, MULT 0 -> 512 x 4 blocks
                csd[5] = 9;
                csd[6] = (uint8_t)(511u >> 10);
                csd[7] = (uint8_t)(511u >> 2);
                csd[8] = (uint8_t)((511u & 3u) << 6);
            }
            push(r1);
            push_block(csd, 16);
            break;
        }
        case 17:
        case 18:
            c.next_lba = c.kind == CARD_SDHC ? arg : arg / SD_BLOCK;
            push(r1);
            push_mem_block();
            c.multi = idx == 18;
            break;
        case 12:
            c.cmd12s++;
            c.multi = false;
            c.q_len = 0;
            push(0xFF);  // stuff
            push(0x00);
            push(0x00);  // busy
            push(0x00);
            break;
        default: push(0x04); break;
    }
}

static uint8_t xfer(void *ctx, uint8_t out) {
    (void)ctx;
    if (!c.selected || c.kind == CARD_NONE) return 0xFF;
    uint8_t in = 0xFF;
    if (c.q_len) {
        in = c.q[c.q_head];
        c.q_head = (c.q_head + 1u) % sizeof c.q;
        c.q_len--;
        if (c.multi && c.q_len == 0) push_mem_block();
    }
    if (c.cmd_n || (out & 0xC0u) == 0x40u) {
        c.cmd[c.cmd_n++] = out;
        if (c.cmd_n == 6) {
            c.cmd_n = 0;
            if ((c.cmd[0] & 0x3Fu) != 12u) c.q_len = 0;
            execute();
        }
    }
    return in;
}
static void recv(void *ctx, uint8_t *buf, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) buf[i] = xfer(ctx, 0xFF);
}
static void sel(void *ctx, bool on) {
    (void)ctx;
    c.selected = on;
}
static void clk(void *ctx, uint32_t hz) {
    (void)ctx;
    c.hz = hz;
}
static void delay(void *ctx, uint32_t us) { (void)ctx, (void)us; }

static const sd_spi_bus_t bus = {NULL, clk, sel, xfer, recv, delay};

static void setup(kind_t k) {
    memset(&c, 0, sizeof c);
    c.kind = k;
    for (uint32_t i = 0; i < sizeof mem; i++) mem[i] = (uint8_t)(i * 13u ^ (i >> 9));
}

static void test_crc(void) {
    static const uint8_t cmd0[5] = {0x40, 0, 0, 0, 0};
    static const uint8_t cmd8[5] = {0x48, 0, 0, 1, 0xAA};
    TEST_ASSERT_EQ_U32(0x4A, sd_spi_crc7(cmd0, 5));  // 0x95 on the wire
    TEST_ASSERT_EQ_U32(0x43, sd_spi_crc7(cmd8, 5));  // 0x87 on the wire
    static uint8_t ff[512];
    memset(ff, 0xFF, sizeof ff);
    TEST_ASSERT_EQ_U32(0x7FA1, sd_spi_crc16(ff, 512));  // spec example
}

static void test_sdhc(void) {
    setup(CARD_SDHC);
    c.busy_polls = 4;
    sd_spi_t sd;
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_init(&sd, &bus, 11000000u));
    TEST_ASSERT(sd.v2 && sd.high_capacity);
    TEST_ASSERT_EQ_U32(2048u, sd.blocks);
    TEST_ASSERT_EQ_U32(11000000u, c.hz);
    static uint8_t buf[5 * SD_BLOCK];
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_read(&sd, 10, buf, 1));
    TEST_ASSERT_EQ_MEM(mem + 10 * SD_BLOCK, buf, SD_BLOCK);
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_read(&sd, 100, buf, 5));
    TEST_ASSERT_EQ_MEM(mem + 100 * SD_BLOCK, buf, sizeof buf);
    TEST_ASSERT_EQ_U32(1, c.cmd12s);                         // multi-block read stopped
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_read(&sd, 7, buf, 1));  // card still in step after CMD12
    TEST_ASSERT_EQ_MEM(mem + 7 * SD_BLOCK, buf, SD_BLOCK);
    TEST_ASSERT_EQ_U32(0, c.crc_bad_cmds);
    TEST_ASSERT_EQ_INT(SD_ERR_RANGE, sd_spi_read(&sd, 2047, buf, 2));
}

static void test_sdsc_v1(void) {
    setup(CARD_SDSC_V1);
    sd_spi_t sd;
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_init(&sd, &bus, 11000000u));
    TEST_ASSERT(!sd.v2 && !sd.high_capacity);
    TEST_ASSERT_EQ_U32(2048u, sd.blocks);
    static uint8_t buf[3 * SD_BLOCK];
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_read(&sd, 33, buf, 3));  // byte addressing
    TEST_ASSERT_EQ_MEM(mem + 33 * SD_BLOCK, buf, sizeof buf);
}

static void test_errors(void) {
    sd_spi_t sd;
    static uint8_t buf[2 * SD_BLOCK];
    setup(CARD_NONE);
    TEST_ASSERT_EQ_INT(SD_ERR_NO_CARD, sd_spi_init(&sd, &bus, 11000000u));
    TEST_ASSERT_EQ_INT(SD_ERR_NO_CARD, sd_spi_read(&sd, 0, buf, 1));
    setup(CARD_SDHC);
    c.busy_polls = 1000;
    TEST_ASSERT_EQ_INT(SD_ERR_TIMEOUT, sd_spi_init(&sd, &bus, 11000000u));
    setup(CARD_SDHC);
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_init(&sd, &bus, 11000000u));
    c.corrupt_reads = 1;  // a CRC16 mismatch: retried
    TEST_ASSERT_EQ_INT(SD_OK, sd_spi_read(&sd, 3, buf, 2));
    TEST_ASSERT_EQ_MEM(mem + 3 * SD_BLOCK, buf, sizeof buf);
    TEST_ASSERT_EQ_U32(1, sd.crc_errors);
    TEST_ASSERT_EQ_U32(1, sd.retries);
    c.corrupt_reads = 2;
    TEST_ASSERT_EQ_INT(SD_ERR_READ, sd_spi_read(&sd, 3, buf, 1));
}

int main(void) {
    RUN_TEST(test_crc);
    RUN_TEST(test_sdhc);
    RUN_TEST(test_sdsc_v1);
    RUN_TEST(test_errors);
    return TEST_REPORT();
}
