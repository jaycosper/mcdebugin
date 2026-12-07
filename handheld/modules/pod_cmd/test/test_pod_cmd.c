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

// Counts since the baseline; a pod restart (counts below the baseline) clears it.
static void test_link_base(void) {
    pod_status_info_t st = {0};
    pod_link_base_t b = {0};
    st.link_dropped_cmds = 4;
    pod_link_base_apply(&b, &st);  // not valid: unchanged
    TEST_ASSERT_EQ_U32(4u, st.link_dropped_cmds);
    pod_link_base_set(&b, &st);
    st.link_dropped_cmds = 6;
    st.link_rx_errors = 1;
    pod_link_base_apply(&b, &st);
    TEST_ASSERT_EQ_U32(2u, st.link_dropped_cmds);
    TEST_ASSERT_EQ_U32(1u, st.link_rx_errors);
    st.link_dropped_cmds = 1;  // pod restarted: raw counts from now on
    st.link_rx_errors = 0;
    pod_link_base_apply(&b, &st);
    TEST_ASSERT_EQ_U32(1u, st.link_dropped_cmds);
    TEST_ASSERT_EQ_U32(0u, b.dropped_cmds);
    pod_link_base_apply(NULL, &st);
    // the fake pod counts the dropped commands of injected faults in w3 bits 15:8
    setup();
    pod.rx_crc_errors = 3;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_status(&cmd, &st));
    TEST_ASSERT_EQ_U32(3u, st.link_dropped_cmds);
    TEST_ASSERT_EQ_U32(0u, st.link_rx_errors);
}

static void test_get_status(void) {
    setup();
    pod_status_info_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_status(&cmd, &st));
    TEST_ASSERT_EQ_U32(1u, st.pod_type);
    TEST_ASSERT_EQ_U32(0u, st.fw_major);
    TEST_ASSERT_EQ_U32(3u, st.fw_minor);
    TEST_ASSERT_EQ_U32(0u, st.fw_patch);
    TEST_ASSERT_EQ_U32(POD_MODE_TEST, st.mode);
    TEST_ASSERT(st.clk_internal);
    TEST_ASSERT(!st.clk_present);
    TEST_ASSERT(!st.tgt_power);
    pod.tgt_power = true;
    pod.tgt_mv = 5020;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_status(&cmd, &st));
    TEST_ASSERT(st.tgt_power);
    TEST_ASSERT_EQ_U32(5020u, st.tgt_mv);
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
    // RUN (emulation) is not implemented, mode 7 is out of range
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
    // emulation codes are reserved: unknown
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, 0x40, NULL, 0, -1, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_UNKNOWN_CMD, cmd.err);
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, POD_CMD_SIG_CONFIG, NULL, 0, -1, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_LENGTH, cmd.err);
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

// ---- v0.2: idle behaviours, pins, pin short test, signatures ----

static void test_idle(void) {
    setup();
    pod_idle_cfg_t ic;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_idle(&cmd, &ic));
    TEST_ASSERT(!ic.wd_en);
    TEST_ASSERT(!ic.refresh_en);
    TEST_ASSERT_EQ_U32(0u, ic.wd_period_us);
    pod_idle_cfg_t set = {.wd_en = true,
                          .refresh_en = true,
                          .wd_space = POD_SPACE_IO,
                          .wd_value = 0xA5,
                          .wd_addr = 0x0040,
                          .refresh_addr = 0x0123,
                          .wd_period_us = 1000};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_idle(&cmd, &set));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_idle(&cmd, &ic));
    TEST_ASSERT(ic.wd_en && ic.refresh_en);
    TEST_ASSERT_EQ_U32(POD_SPACE_IO, ic.wd_space);
    TEST_ASSERT_EQ_U32(0xA5u, ic.wd_value);
    TEST_ASSERT_EQ_U32(0x0040u, ic.wd_addr);
    TEST_ASSERT_EQ_U32(0x0123u, ic.refresh_addr);
    TEST_ASSERT_EQ_U32(1000u, ic.wd_period_us);
    // kicks write the value to the port every period
    TEST_ASSERT_EQ_U32(0xFFu, pod.io[0x40]);
    uint32_t t0 = pod.now;
    while ((uint32_t)(pod.now - t0) < 3500u) pod.transport.now_us(pod.transport.ctx);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_idle(&cmd, &ic));
    TEST_ASSERT(ic.kicks >= 3u && ic.kicks <= 4u);
    TEST_ASSERT_EQ_U32(0xA5u, pod.io[0x40]);
    // SET_IDLE clears the count; watchdog space 2/3 is rejected
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_idle(&cmd, &set));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_idle(&cmd, &ic));
    TEST_ASSERT_EQ_U32(0u, ic.kicks);
    set.wd_space = 2;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_idle(&cmd, &set));  // POD_IDLE_W0 masks to 1 bit
    const uint32_t bad[3] = {1u << 9, 0, 0};
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, POD_CMD_SET_IDLE, bad, 3, 0, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_PARAM, cmd.err);
    TEST_ASSERT_EQ_U32(0u, cmd.err_detail);
}

static void test_get_pins(void) {
    setup();
    uint8_t buf[1];
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_read(&cmd, POD_BA(0x1234, POD_SPACE_MEM, 0), buf, 1, NULL));
    pod_pins_t pins;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_pins(&cmd, &pins));
    TEST_ASSERT_EQ_U32(0x1234u, POD_PINS_ADDR(pins.lines));
    TEST_ASSERT_EQ_U32(0xFFu, POD_PINS_DATA(pins.lines));
    TEST_ASSERT_EQ_U32(0xFFu, pins.lines >> 24);  // controls inactive
    TEST_ASSERT_EQ_U32(0x1Fu, pins.inputs);       // inputs high, CLK and probe low
    // activity: address bits that changed from 0000, the data bus, /MREQ and /RD
    TEST_ASSERT_EQ_U32(0x1234u | 0x00FF0000u | POD_PIN_MREQ | POD_PIN_RD, pins.lines_act);
    TEST_ASSERT_EQ_U32(0u, pins.inputs_act);
    pod.probe_src = FAKE_PROBE_HIGH;
    pod.stuck0 = 0x01;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_pins(&cmd, &pins));
    TEST_ASSERT(pins.inputs & POD_PINS_PROBE);
    TEST_ASSERT_EQ_U32(0u, pins.lines_act);  // cleared by the previous GET_PINS
    TEST_ASSERT_EQ_U32(0xFEu, POD_PINS_DATA(pins.lines));
}

static void test_pin_short_test(void) {
    setup();
    pod_pst_result_t r;
    // no target power (the dev kit)
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_pin_short_test(&cmd, &r));
    TEST_ASSERT_EQ_U32(POD_ERR_NO_POWER, cmd.err);
    TEST_ASSERT(strcmp(pod_err_str(POD_ERR_NO_POWER), "no target power") == 0);
    pod.tgt_power = true;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_pin_short_test(&cmd, &r));
    TEST_ASSERT_EQ_U32(0u, r.nfail);
    TEST_ASSERT_EQ_U32(0u, r.read_low | r.read_high);
    // A3 stuck low: fails in every pattern that drives it high
    pod.pin_stuck0 = POD_PIN_A(3);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_pin_short_test(&cmd, &r));
    TEST_ASSERT_EQ_U32(POD_PIN_A(3), r.read_low);
    TEST_ASSERT_EQ_U32(0u, r.read_high);
    TEST_ASSERT_EQ_U32(24u, r.nfail);  // walking 1 k=3, and walking 0 k=24..47 except 27
    TEST_ASSERT_EQ_U32(3u, r.first_k);
    TEST_ASSERT_EQ_U32(pod_pst_pattern(3) & ~POD_PIN_A(3), r.first_read);
    // /WR stuck high
    pod.pin_stuck0 = 0;
    pod.pin_stuck1 = POD_PIN_WR;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_pin_short_test(&cmd, &r));
    TEST_ASSERT_EQ_U32(POD_PIN_WR, r.read_high);
    TEST_ASSERT_EQ_U32(1u, r.nfail);
    TEST_ASSERT_EQ_U32(48u + 4u, r.first_k);
    // D1 shorted to D2: each one drags the other low when driven apart
    pod.pin_stuck1 = 0;
    pod.pin_short = true;
    pod.short_a = 17;
    pod.short_b = 18;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_pin_short_test(&cmd, &r));
    TEST_ASSERT_EQ_U32(POD_PIN_D(1) | POD_PIN_D(2), r.read_low);
    TEST_ASSERT_EQ_U32(4u, r.nfail);
    // TEST mode and no test running
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_rom_crc(&cmd, 0, 0xFFFF, 0));
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_pin_short_test(&cmd, &r));
    TEST_ASSERT_EQ_U32(POD_ERR_BUSY, cmd.err);
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_stop_test(&cmd, &st));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_set_mode(&cmd, POD_MODE_STOP, NULL));
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_pin_short_test(&cmd, &r));
    TEST_ASSERT_EQ_U32(POD_ERR_WRONG_MODE, cmd.err);
}

// Expected signature of one pass of a read over mem[start..end] with the probe on data bit b.
static uint16_t expected_sig(uint16_t start, uint16_t end, unsigned b) {
    uint16_t q = 0;
    for (uint32_t a = start; a <= end; a++) q = pod_sig_step(q, (pod.mem[a] >> b) & 1u);
    return q;
}

static void test_signature_per_pass(void) {
    setup();
    for (unsigned i = 0; i < 0x100; i++) pod.mem[i] = (uint8_t)(i * 37u + 11u);
    pod.probe_src = FAKE_PROBE_DATA;
    pod.probe_bit = 2;
    pod_sig_info_t si;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_signature(&cmd, &si));
    TEST_ASSERT(!si.enabled && !si.valid);
    const pod_sig_cfg_t cfg = {.enable = true};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_sig_config(&cmd, &cfg));
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_rom_crc(&cmd, 0, 0xFF, 3));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_signature(&cmd, &si));
    TEST_ASSERT(si.enabled && si.valid && si.stable && !si.changed && !si.open);
    TEST_ASSERT_EQ_U32(expected_sig(0, 0xFF, 2), si.sig);
    TEST_ASSERT_EQ_U32(si.sig, si.first);
    TEST_ASSERT_EQ_U32(256u, si.samples);
    TEST_ASSERT_EQ_U32(3u, si.windows);
    // an unstable node: the probe on a flaky address's bit changes the signature
    pod.flaky = true;
    pod.flaky_addr = 0x10;
    pod.probe_bit = 0;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_sig_config(&cmd, &cfg));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_rom_crc(&cmd, 0, 0xFF, 3));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_signature(&cmd, &si));
    TEST_ASSERT(si.changed);
    // a pass cut short is discarded
    pod.flaky = false;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_sig_config(&cmd, &cfg));
    TEST_ASSERT_EQ_INT(POD_RES_OK,
                       pod_cmd_read_loop(&cmd, POD_BA(0, POD_SPACE_MEM, 0), 0x10000, 0));
    pod_cmd_get_signature(&cmd, &si);
    TEST_ASSERT(si.open);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_stop_test(&cmd, &st));
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_signature(&cmd, &si));
    TEST_ASSERT(!si.open && !si.valid);
    TEST_ASSERT_EQ_U32(0u, si.windows);
}

static void test_signature_address_window(void) {
    setup();
    for (unsigned i = 0; i < 0x100; i++) pod.mem[i] = (uint8_t)(i ^ 0x5Au);
    pod.probe_src = FAKE_PROBE_DATA;
    pod.probe_bit = 6;
    const pod_sig_cfg_t cfg = {.enable = true, .addr_qual = true, .start = 0x20, .stop = 0x3F};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_sig_config(&cmd, &cfg));
    pod_test_status_t st;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_rom_crc(&cmd, 0, 0xFF, 2));
    TEST_ASSERT_EQ_INT(POD_RES_OK, finish(&st));
    pod_sig_info_t si;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_cmd_get_signature(&cmd, &si));
    TEST_ASSERT_EQ_U32(expected_sig(0x20, 0x3F, 6), si.sig);
    TEST_ASSERT_EQ_U32(0x20u, si.samples);
    TEST_ASSERT_EQ_U32(2u, si.windows);
    TEST_ASSERT(si.stable);
    // sample delay is 4 bits
    const uint32_t bad[3] = {1, 0, 0x10};
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_cmd_raw(&cmd, POD_CMD_SIG_CONFIG, bad, 3, 0, 0));
    TEST_ASSERT_EQ_U32(POD_ERR_BAD_PARAM, cmd.err);
    TEST_ASSERT_EQ_U32(2u, cmd.err_detail);
}

int main(void) {
    RUN_TEST(test_get_status);
    RUN_TEST(test_link_base);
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
    RUN_TEST(test_idle);
    RUN_TEST(test_get_pins);
    RUN_TEST(test_pin_short_test);
    RUN_TEST(test_signature_per_pass);
    RUN_TEST(test_signature_address_window);
    return TEST_REPORT();
}
