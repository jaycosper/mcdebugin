#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"
#include "pod_cmd.h"

static fake_pod_t pod;
static pod_client_t client;
static pod_cmd_t cmd;

static void setup(void) {
    fake_pod_init(&pod);
    pod_client_config_t cfg = {.timeout_us = 2000, .max_attempts = 3};
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, &cfg);
    pod_cmd_init(&cmd, &client);
}

static void test_get_status(void) {
    setup();
    pod_status_info_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_status(&cmd, &st));
    TEST_ASSERT_EQ_U32(1u, st.pod_type);
    TEST_ASSERT_EQ_U32(0u, st.fw_major);
    TEST_ASSERT_EQ_U32(1u, st.fw_minor);
    TEST_ASSERT_EQ_U32(0u, st.fw_patch);
    TEST_ASSERT_EQ_U32(POD_MODE_TEST, st.mode);
    TEST_ASSERT(st.clk_internal);
    TEST_ASSERT(!st.clk_present);
}

static void test_mode(void) {
    setup();
    uint8_t m = 0xFF;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_mode(&cmd, POD_MODE_STOP, &m));
    TEST_ASSERT_EQ_U32(POD_MODE_STOP, m);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_mode(&cmd, &m));
    TEST_ASSERT_EQ_U32(POD_MODE_STOP, m);
    // bus commands are refused outside TEST mode
    uint8_t buf[4];
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR,
                       pod_cmd_read(&cmd, POD_BA(0, POD_SPACE_MEM, 0), buf, 4, NULL));
    TEST_ASSERT_EQ_U32(POD_ERR_WRONG_MODE, cmd.err);
    // RUN is not implemented in v0.1, mode 7 is out of range
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_set_mode(&cmd, POD_MODE_RUN, NULL));
    TEST_ASSERT_EQ_U32(POD_ERR_NOT_IMPL, cmd.err);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_set_mode(&cmd, 7, NULL));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_PARAM, cmd.err);
    TEST_ASSERT_EQ_U32(0u, cmd.err_detail);
}

static void test_clock(void) {
    setup();
    pod_clock_info_t clk;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_clock(&cmd, &clk));
    TEST_ASSERT(!clk.present);
    TEST_ASSERT(clk.internal);
    TEST_ASSERT_EQ_U32(125000000u, clk.tick_hz);
    TEST_ASSERT_EQ_U32(0u, pod_clock_hz(&clk));

    pod_clock_info_t measured = {
        .present = true, .valid = true, .period = 31, .tick_hz = 125000000u};
    TEST_ASSERT_EQ_U32(4032258u, pod_clock_hz(&measured));  // 125 MHz / 31 ticks

    pod_clock_cfg_t cfg;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_clock_cfg(&cmd, &cfg));
    TEST_ASSERT_EQ_U32(POD_CLK_AUTO, cfg.source);
    TEST_ASSERT_EQ_U32(0x10624DD3u, cfg.nco_step);  // default 4 MHz
    TEST_ASSERT_EQ_U32(pod_nco_step(4000000u, 125000000u), cfg.nco_step);
    TEST_ASSERT_EQ_U32(1250u, cfg.loss_timeout);

    pod_clock_cfg_t set = {.source = POD_CLK_INTERNAL,
                           .nco_step = pod_nco_step(1000000u, clk.tick_hz),
                           .loss_timeout = 0};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_clock_cfg(&cmd, &set, true));
    TEST_ASSERT_EQ_U32(POD_CLK_INTERNAL | POD_CLKCFG_CLEAR_COUNTS, pod.last_rx[1]);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_clock_cfg(&cmd, &cfg));
    TEST_ASSERT_EQ_U32(POD_CLK_INTERNAL, cfg.source);
    TEST_ASSERT_EQ_U32(set.nco_step, cfg.nco_step);
    TEST_ASSERT_EQ_U32(0u, cfg.loss_timeout);
}

static void test_bus_cfg(void) {
    setup();
    uint16_t wl;
    uint8_t ireg;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_bus(&cmd, &wl, &ireg));
    TEST_ASSERT_EQ_U32(1024u, wl);
    TEST_ASSERT_EQ_U32(0u, ireg);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_bus(&cmd, 77, 0x3C));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_bus(&cmd, &wl, &ireg));
    TEST_ASSERT_EQ_U32(77u, wl);
    TEST_ASSERT_EQ_U32(0x3Cu, ireg);
}

static void test_read_unwritten_is_ff(void) {
    setup();
    uint8_t buf[POD_MAX_RW_BYTES];
    uint32_t bs = 0;
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_read(&cmd, POD_BA(0, POD_SPACE_MEM, 0), buf, sizeof buf, &bs));
    for (size_t i = 0; i < sizeof buf; i++) TEST_ASSERT_EQ_U32(0xFFu, buf[i]);
    TEST_ASSERT(bs & POD_BS_INTERNAL);
    // wire format: BA, count
    TEST_ASSERT_EQ_U32(pod_hdr_pack(POD_CMD_READ, 0, 2), pod.last_rx[0]);
    TEST_ASSERT_EQ_U32(128u, pod.last_rx[2]);
}

static void test_write_read_roundtrip_odd_length(void) {
    setup();
    const uint8_t data[7] = {1, 2, 3, 4, 5, 6, 7};
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_write(&cmd, POD_BA(0xFFFE, POD_SPACE_MEM, 0), data, 7, NULL));
    // 2 + ceil(7/4) = 4 payload words, bytes packed LSB first, last word zero padded
    TEST_ASSERT_EQ_U32(pod_hdr_pack(POD_CMD_WRITE, 0, 4), pod.last_rx[0]);
    TEST_ASSERT_EQ_U32(0x04030201u, pod.last_rx[3]);
    TEST_ASSERT_EQ_U32(0x00070605u, pod.last_rx[4]);
    // addresses wrap from 0xFFFF to 0x0000
    TEST_ASSERT_EQ_U32(1u, pod.mem[0xFFFE]);
    TEST_ASSERT_EQ_U32(3u, pod.mem[0x0000]);
    uint8_t back[7] = {0};
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_read(&cmd, POD_BA(0xFFFE, POD_SPACE_MEM, 0), back, 7, NULL));
    TEST_ASSERT_EQ_MEM(data, back, 7);
}

static void test_io_fixed_address(void) {
    setup();
    const uint8_t data[3] = {0x10, 0x20, 0x30};
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_write(&cmd, POD_BA(0x40, POD_SPACE_IO, 1), data, 3, NULL));
    TEST_ASSERT_EQ_U32(0x30u, pod.io[0x40]);
    TEST_ASSERT_EQ_U32(0xFFu, pod.io[0x41]);
    TEST_ASSERT_EQ_U32(0xFFu, pod.mem[0x40]);
}

static void test_fill(void) {
    setup();
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_fill(&cmd, POD_BA(0x8000, POD_SPACE_MEM, 0), 65536u, 0x5A, NULL));
    TEST_ASSERT_EQ_U32(0x5Au, pod.mem[0x0000]);
    TEST_ASSERT_EQ_U32(0x5Au, pod.mem[0xFFFF]);
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_cmd_fill(&cmd, 0, 65537u, 0, NULL));
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_cmd_fill(&cmd, 0, 0, 0, NULL));
}

// A long FILL gets a time-out scaled to its cycle count.
static void test_fill_timeout_scales(void) {
    setup();
    pod.response_delay_us = 300000;  // 300 ms: longer than the 2 ms base time-out
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_fill(&cmd, 0, 65536u, 0, NULL));
    TEST_ASSERT_EQ_U32(0u, client.stats.retries);
    TEST_ASSERT_EQ_U32(2000u, client.cfg.timeout_us);  // restored
    TEST_ASSERT_EQ_INT(POD_RES_TIMEOUT, pod_cmd_get_status(&cmd, &(pod_status_info_t){0}));
}

static void test_bad_params(void) {
    setup();
    uint8_t buf[POD_MAX_RW_BYTES + 1];
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_cmd_read(&cmd, 0, buf, 0, NULL));
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_cmd_read(&cmd, 0, buf, POD_MAX_RW_BYTES + 1, NULL));
    TEST_ASSERT_EQ_U32(0u, client.stats.sends);
    // M1 space is read-only: the pod rejects the write
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR,
                       pod_cmd_write(&cmd, POD_BA(0, POD_SPACE_M1, 0), buf, 1, NULL));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_PARAM, cmd.err);
    TEST_ASSERT_EQ_U32(0u, cmd.err_detail);
    // M1 reads are allowed
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_read(&cmd, POD_BA(0, POD_SPACE_M1, 0), buf, 1, NULL));
}

static void test_error_responses(void) {
    setup();
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, 0x7E, NULL, 0, -1, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_UNKNOWN_CMD, cmd.err);
    TEST_ASSERT_EQ_U32(0x7Eu | 0x80u, cmd.rsp.code);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, POD_CMD_SIG_CONFIG, NULL, 0, -1, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_NOT_IMPL, cmd.err);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, POD_CMD_RAM_TEST, NULL, 0, -1, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_LENGTH, cmd.err);
    const uint32_t extra = 0;
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, POD_CMD_GET_STATUS, &extra, 1, 4, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_LENGTH, cmd.err);
    // a success clears the error fields
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_raw(&cmd, POD_CMD_GET_MODE, NULL, 0, 1, 0));
    TEST_ASSERT_EQ_U32(0u, cmd.err);
    TEST_ASSERT(strcmp(pod_err_str(POD_ERR_WRONG_MODE), "wrong mode") == 0);
    TEST_ASSERT(strcmp(pod_err_str(0), "?") == 0);
}

static void test_bad_response_length(void) {
    setup();
    // GET_MODE answers 1 word; insisting on 2 makes it a bad response
    TEST_ASSERT_EQ_INT(POD_RES_BAD_RESPONSE, pod_cmd_raw(&cmd, POD_CMD_GET_MODE, NULL, 0, 2, 0));
}

static void test_echo(void) {
    setup();
    uint32_t p[POD_MAX_PAYLOAD_WORDS];
    for (unsigned i = 0; i < POD_MAX_PAYLOAD_WORDS; i++) p[i] = ~i;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_echo(&cmd, p, POD_MAX_PAYLOAD_WORDS));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_echo(&cmd, NULL, 0));
    pod.rewrite_response = 1;
    pod.rewrite_xor = 1;
    TEST_ASSERT_EQ_INT(POD_RES_MISMATCH, pod_cmd_echo(&cmd, p, 3));
}

// ---- Tests and loops ----

// Run a started test to completion and read its status.
static pod_result_t finish(pod_test_status_t *st) {
    return pod_cmd_test_wait(&cmd, st, 100, 10000000u);
}

static void test_ram_test_clean(void) {
    setup();
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_ram_test(&cmd, 0x1000, 0x10FF, PODT_RAM_ALL, 2, 7));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_U32(PODT_RAM, st.kind);
    TEST_ASSERT(!st.running);
    TEST_ASSERT(st.done);
    TEST_ASSERT(!st.err_stopped);
    TEST_ASSERT_EQ_U32(2u, st.passes);
    TEST_ASSERT_EQ_U32(0u, st.err_count);
    TEST_ASSERT(st.bs & POD_BS_INTERNAL);
    size_t n = 99;
    pod_test_err_t errs[4];
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_test_errors(&cmd, errs, 4, &n));
    TEST_ASSERT_EQ_U32(0u, n);
    // the range outside the test is untouched
    TEST_ASSERT_EQ_U32(0xFFu, pod.mem[0x0FFF]);
    TEST_ASSERT_EQ_U32(0xFFu, pod.mem[0x1100]);
}

// The random sub-test leaves the xorshift32 sequence (seed + pass index) in memory.
static void test_ram_test_random_pattern(void) {
    setup();
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_ram_test(&cmd, 0x2000, 0x203F, PODT_RAM_RANDOM, 2, 0x1233));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    uint32_t x = 0x1234u;  // seed + 1 for the second (last) pass
    for (unsigned i = 0; i < 0x40; i++) {
        TEST_ASSERT_EQ_U32(x & 0xFFu, pod.mem[0x2000 + i]);
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
    }
}

static void test_ram_test_stuck_bit(void) {
    setup();
    pod.stuck1 = 0x04;  // D2 stuck high
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_ram_test(&cmd, 0x1000, 0x10FF,
                                                    PODT_RAM_ALL | PODT_RAM_STOP_ON_ERR, 0, 1));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT(st.err_stopped);
    TEST_ASSERT(!st.done);
    TEST_ASSERT(st.err_count >= 1u);
    // walking 0s, bit 2 at the first address: wrote 0xFB, read 0xFF
    TEST_ASSERT_EQ_U32(0x1000u, st.first_err.addr);
    TEST_ASSERT_EQ_U32(0xFBu, st.first_err.expected);
    TEST_ASSERT_EQ_U32(0xFFu, st.first_err.actual);
    pod_test_err_t errs[PODT_LOG_DEPTH];
    size_t n = 0;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_test_errors(&cmd, errs, PODT_LOG_DEPTH, &n));
    TEST_ASSERT(n >= 1u);
    TEST_ASSERT_EQ_U32(0xFBu, errs[0].expected);
}

static void test_ram_test_error_log(void) {
    setup();
    pod.stuck0 = 0x80;  // D7 stuck low, no stop: one error per address in walking 1s, bit 7
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_ram_test(&cmd, 0x0000, 0x003F, PODT_RAM_WALK1, 1, 1));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT(st.done);
    TEST_ASSERT_EQ_U32(64u, st.err_count);
    TEST_ASSERT_EQ_U32(0x003Fu, st.last_err.addr);
    TEST_ASSERT_EQ_U32(0x80u, st.last_err.expected);
    TEST_ASSERT_EQ_U32(0x00u, st.last_err.actual);
    pod_test_err_t errs[PODT_LOG_DEPTH];
    size_t n = 0;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_test_errors(&cmd, errs, PODT_LOG_DEPTH, &n));
    TEST_ASSERT_EQ_U32(PODT_LOG_DEPTH, n);  // only the first 32 are kept
    TEST_ASSERT_EQ_U32(31u, errs[31].addr);
    // a smaller buffer gets the first ones
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_test_errors(&cmd, errs, 2, &n));
    TEST_ASSERT_EQ_U32(2u, n);
    TEST_ASSERT_EQ_U32(1u, errs[1].addr);
}

// An open address line: every address reads back what was written to it, so only the random
// sub-test (whole range written, then read) sees the aliasing.
static void test_ram_test_address_fault(void) {
    setup();
    pod.addr_mask = 0xFFEF;  // A4 stuck low
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_ram_test(&cmd, 0, 0xFF, PODT_RAM_WALK0 | PODT_RAM_WALK1, 1, 1));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_U32(0u, st.err_count);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_ram_test(&cmd, 0, 0xFF, PODT_RAM_RANDOM, 1, 1));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT(st.err_count > 0u);
}

static void test_rom_crc(void) {
    setup();
    for (unsigned i = 0; i < 0x200; i++) pod.mem[0x8000 + i] = (uint8_t)(i * 7u + 3u);
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_rom_crc(&cmd, 0x8000, 0x81FF, 3));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_U32(PODT_ROM_CRC, st.kind);
    TEST_ASSERT_EQ_U32(3u, st.passes);
    TEST_ASSERT(st.done);
    TEST_ASSERT_EQ_U32(crc32_mpeg2_bytes(&pod.mem[0x8000], 0x200), st.crc_last);
    TEST_ASSERT_EQ_U32(st.crc_last, st.crc_first);
    TEST_ASSERT(!st.crc_changed);
    // an unstable byte changes the CRC between passes
    pod.flaky = true;
    pod.flaky_addr = 0x8010;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_rom_crc(&cmd, 0x8000, 0x81FF, 3));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT(st.crc_changed);
}

static void test_read_and_write_loops(void) {
    setup();
    pod_test_status_t st;
    // write loop, alternating: pass 0 value, pass 1 ~value
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_write_loop(&cmd, POD_BA(0x40, POD_SPACE_IO, 0), 16, 1, 0x5A, true));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_U32(PODT_WRITE_LOOP, st.kind);
    TEST_ASSERT_EQ_U32(0x5Au, pod.io[0x4F]);
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_write_loop(&cmd, POD_BA(0x40, POD_SPACE_IO, 0), 16, 2, 0x5A, true));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_U32(0xA5u, pod.io[0x40]);
    TEST_ASSERT_EQ_U32(0xFFu, pod.io[0x50]);
    // read loop on one fixed port: CRC of n copies of the byte
    pod.io[0x40] = 0x12;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_read_loop(&cmd, POD_BA(0x40, POD_SPACE_IO, 1), 100, 2));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    uint8_t same[100];
    memset(same, 0x12, sizeof same);
    TEST_ASSERT_EQ_U32(crc32_mpeg2_bytes(same, sizeof same), st.crc_last);
    TEST_ASSERT_EQ_U32(2u, st.passes);
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_cmd_read_loop(&cmd, POD_BA(0, 0, 0), 0, 1));
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_cmd_write_loop(&cmd, POD_BA(0, 0, 0), 65537, 1, 0, false));
}

static void test_busy_and_stop(void) {
    setup();
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_read_loop(&cmd, POD_BA(0, POD_SPACE_MEM, 0), 256, 0));
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_TIMEOUT, pod_cmd_test_wait(&cmd, &st, 100, 2000));
    TEST_ASSERT(st.running);
    TEST_ASSERT(!st.done);
    pod_status_info_t info;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_status(&cmd, &info));
    TEST_ASSERT(info.test_running);
    uint8_t buf[4];
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR,
                       pod_cmd_read(&cmd, POD_BA(0, POD_SPACE_MEM, 0), buf, 4, NULL));
    TEST_ASSERT_EQ_U32(POD_ERR_BUSY, cmd.err);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_set_mode(&cmd, POD_MODE_STOP, NULL));
    TEST_ASSERT_EQ_U32(POD_ERR_BUSY, cmd.err);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_rom_crc(&cmd, 0, 1, 1));
    TEST_ASSERT_EQ_U32(POD_ERR_BUSY, cmd.err);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_stop_test(&cmd, &st));
    TEST_ASSERT(!st.running);
    TEST_ASSERT(!st.done);
    TEST_ASSERT(st.passes > 0u);
    // status stays readable; the bus is free again
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_test_status(&cmd, &st));
    TEST_ASSERT_EQ_U32(PODT_READ_LOOP, st.kind);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_read(&cmd, POD_BA(0, POD_SPACE_MEM, 0), buf, 4, NULL));
    // stop with nothing running just reports
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_stop_test(&cmd, &st));
}

static void test_test_bad_params(void) {
    setup();
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_ram_test(&cmd, 0x100, 0x0FF, PODT_RAM_ALL, 1, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_PARAM, cmd.err);
    TEST_ASSERT_EQ_U32(1u, cmd.err_detail);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR,
                       pod_cmd_ram_test(&cmd, 0, 0xFF, PODT_RAM_STOP_ON_ERR, 1, 0));
    TEST_ASSERT_EQ_U32(2u, cmd.err_detail);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_rom_crc(&cmd, 2, 1, 1));
    TEST_ASSERT_EQ_U32(1u, cmd.err_detail);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR,
                       pod_cmd_write_loop(&cmd, POD_BA(0, POD_SPACE_M1, 0), 1, 1, 0, false));
    TEST_ASSERT_EQ_U32(0u, cmd.err_detail);
    const uint32_t big[3] = {0, 65537u, 1};
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, POD_CMD_READ_LOOP, big, 3, 0, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_PARAM, cmd.err);
    TEST_ASSERT_EQ_U32(1u, cmd.err_detail);
    // M1 read loop is fine; a full 64 KB ROM CRC is accepted
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_read_loop(&cmd, POD_BA(0, POD_SPACE_M1, 0), 4, 1));
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_rom_crc(&cmd, 0, 0xFFFF, 1));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    uint32_t crc = CRC32_MPEG2_INIT;
    for (unsigned i = 0; i < 256; i++)
        for (unsigned j = 0; j < 256; j++) crc = crc32_mpeg2_update_byte(crc, 0xFF);
    TEST_ASSERT_EQ_U32(crc, st.crc_last);
    // tests need TEST mode
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_mode(&cmd, POD_MODE_STOP, NULL));
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_rom_crc(&cmd, 0, 1, 1));
    TEST_ASSERT_EQ_U32(POD_ERR_WRONG_MODE, cmd.err);
    TEST_ASSERT(strcmp(pod_test_kind_str(PODT_ROM_CRC), "ROM CRC") == 0);
}

int main(void) {
    RUN_TEST(test_get_status);
    RUN_TEST(test_mode);
    RUN_TEST(test_clock);
    RUN_TEST(test_bus_cfg);
    RUN_TEST(test_read_unwritten_is_ff);
    RUN_TEST(test_write_read_roundtrip_odd_length);
    RUN_TEST(test_io_fixed_address);
    RUN_TEST(test_fill);
    RUN_TEST(test_fill_timeout_scales);
    RUN_TEST(test_bad_params);
    RUN_TEST(test_error_responses);
    RUN_TEST(test_bad_response_length);
    RUN_TEST(test_echo);
    RUN_TEST(test_ram_test_clean);
    RUN_TEST(test_ram_test_random_pattern);
    RUN_TEST(test_ram_test_stuck_bit);
    RUN_TEST(test_ram_test_error_log);
    RUN_TEST(test_ram_test_address_fault);
    RUN_TEST(test_rom_crc);
    RUN_TEST(test_read_and_write_loops);
    RUN_TEST(test_busy_and_stop);
    RUN_TEST(test_test_bad_params);
    return TEST_REPORT();
}
